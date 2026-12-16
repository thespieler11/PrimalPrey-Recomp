#include "core/zone.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using pp::Point;
using pp::Reader;
using pp::ZoneMap;
using pp::require;

template <class Action>
void expectInvalid(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("malformed input accepted: ") + label);
}

std::uint32_t floatBits(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

std::uint8_t rawU8(const std::vector<char>& bytes, std::size_t offset) {
    require(offset < bytes.size(), "raw walk u8 out of bounds");
    return static_cast<std::uint8_t>(bytes[offset]);
}

std::uint16_t rawU16(const std::vector<char>& bytes, std::size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 2u, "raw walk u16 out of bounds");
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes[offset])) |
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes[offset + 1u])) << 8u));
}

std::uint32_t rawU32(const std::vector<char>& bytes, std::size_t offset) {
    require(offset <= bytes.size() && bytes.size() - offset >= 4u, "raw walk u32 out of bounds");
    return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[offset])) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[offset + 1u])) << 8u) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[offset + 2u])) << 16u) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[offset + 3u])) << 24u);
}

struct Bytes {
    std::vector<char> bytes;

    void u8(std::uint8_t v) { bytes.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void real(float v) { u32(floatBits(v)); }
    void zero(std::size_t n) { bytes.insert(bytes.end(), n, '\0'); }
    void text(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
};

struct SyntheticCornerUv {
    std::uint32_t uBits = 0;
    std::uint32_t vBits = 0;
    std::uint8_t alpha = 255;
};

struct SyntheticLayer {
    std::uint16_t texture = 0;
    std::array<SyntheticCornerUv, 3> corners{};
};

struct SyntheticFace {
    std::uint8_t leadByte = 0;
    std::uint8_t code = 7;
    std::uint32_t cornerCount = 3;
    std::array<unsigned, 3> vertices{};
    std::array<std::array<std::uint8_t, 3>, 3> colors{};
    std::vector<SyntheticLayer> layers;
};

struct SyntheticVertex {
    Point position{};
    std::array<float, 3> extra{};
};

struct BuiltZone {
    std::vector<char> bytes;
    std::size_t section23Header = 0;
    std::vector<std::size_t> faceOffsets;
};

BuiltZone buildSyntheticZone(const std::vector<std::string>& textures,
                             const std::vector<SyntheticVertex>& vertices,
                             const std::vector<SyntheticFace>& faces,
                             std::uint32_t declaredDelta = 0) {
    Bytes b;
    b.text("SMAP");
    b.u16(0x202u);
    b.u32(2u);
    b.u32(2u);
    b.real(1.f);
    b.zero(26u);
    b.u32(0u);

    const auto section = [&](std::uint16_t tag, std::uint32_t length) {
        b.u16(tag);
        b.u32(length);
    };

    // Section 5: single PlayerStart actor.
    section(5u, 66u);
    b.u32(1u);
    b.u16(11u);
    b.text("PlayerStart");
    b.real(0.5f);
    b.real(0.5f);
    b.real(3.f);
    b.real(0.f);
    b.real(0.f);
    b.real(0.f);
    b.zero(29u);

    section(7u, 4u);
    b.u32(0u);
    section(10u, 4u);
    b.u32(0u);
    section(12u, 8u);
    b.u32(0u);
    b.u32(0u);
    section(13u, 4u);
    b.u32(0u);

    // Section 15: textures (declared exceeds payload by 2).
    std::size_t texPayload = 2u;
    for (const auto& name : textures) texPayload += 2u + name.size();
    section(15u, static_cast<std::uint32_t>(texPayload + 2u));
    b.u16(static_cast<std::uint16_t>(textures.size()));
    for (const auto& name : textures) {
        b.u16(static_cast<std::uint16_t>(name.size()));
        b.text(name);
    }

    // Section 16: vertices.
    section(16u, static_cast<std::uint32_t>(4u + 24u * vertices.size()));
    b.u32(static_cast<std::uint32_t>(vertices.size()));
    for (const auto& v : vertices) {
        b.real(v.position.x);
        b.real(v.position.y);
        b.real(v.position.z);
        for (float extra : v.extra) b.real(extra);
    }

    // Section 18: 2x2 grid with all faces referenced in cell (0,0).
    const std::uint32_t cellPayload = static_cast<std::uint32_t>(4u + 8u + 4u * faces.size());
    section(18u, cellPayload);
    b.u32(4u);
    b.u16(static_cast<std::uint16_t>(faces.size()));
    for (std::size_t i = 0; i < faces.size(); ++i) b.u32(static_cast<std::uint32_t>(i));
    b.u16(0u);
    b.u16(0u);
    b.u16(0u);

    section(20u, 1u);
    b.u8(0u);
    section(21u, 1u);
    b.u8(0u);
    section(22u, 0u);
    b.u32(0u);

    // Section 23: faces and layers (declared exceeds payload by 2 * totalLayers).
    BuiltZone out;
    out.section23Header = b.bytes.size();
    std::size_t totalLayers = 0;
    for (const auto& f : faces) totalLayers += f.layers.size();
    const std::uint32_t sec23Payload =
        static_cast<std::uint32_t>(4u + 28u * faces.size() + 29u * totalLayers);
    const std::uint32_t sec23Declared =
        static_cast<std::uint32_t>(sec23Payload + 2u * totalLayers + declaredDelta);
    section(23u, sec23Declared);
    b.u32(static_cast<std::uint32_t>(faces.size()));
    for (const auto& f : faces) {
        out.faceOffsets.push_back(b.bytes.size());
        b.u8(f.leadByte);
        b.u8(f.code);
        b.u32(f.cornerCount);
        for (std::size_t c = 0; c < 3u; ++c) {
            b.u32(static_cast<std::uint32_t>(f.vertices[c]));
            for (std::uint8_t ch : f.colors[c]) b.u8(ch);
        }
        b.u8(static_cast<std::uint8_t>(f.layers.size()));
        for (const auto& layer : f.layers) {
            b.u16(layer.texture);
            for (std::size_t c = 0; c < 3u; ++c) {
                b.u32(layer.corners[c].uBits);
                b.u32(layer.corners[c].vBits);
                b.u8(layer.corners[c].alpha);
            }
        }
    }
    b.u8(2u); // trailer
    out.bytes = std::move(b.bytes);
    return out;
}

void testSynthetic() {
    const std::vector<std::string> textures{"tex_a", "tex_b", "tex_c"};
    const std::vector<SyntheticVertex> vertices{
        {{0.f, 1.f, 0.f}, {0.1f, 0.2f, 0.3f}},
        {{1.f, 2.f, 0.f}, {0.4f, 0.5f, 0.6f}},
        {{0.f, 3.f, 1.f}, {0.7f, 0.8f, 0.9f}},
        {{1.f, 4.f, 1.f}, {-0.25f, 1.5f, -3.75f}},
    };

    const std::uint32_t negZero = 0x80000000u;
    const std::uint32_t posZero = 0x00000000u;

    std::vector<SyntheticFace> faces(3);
    // Face 0: two layers, distinct per-corner RGB, signed/out-of-unit UVs, -0.0f, alpha gradations.
    faces[0].code = 7u;
    faces[0].vertices = {0u, 1u, 2u};
    faces[0].colors = {{{10u, 20u, 30u}, {40u, 50u, 60u}, {70u, 80u, 90u}}};
    faces[0].layers = {
        {2u, {{{floatBits(-0.25f), floatBits(1.5f), 0u},
               {negZero, floatBits(0.5f), 127u},
               {floatBits(2.75f), floatBits(-3.125f), 255u}}}},
        {0u, {{{floatBits(0.125f), floatBits(0.875f), 64u},
               {floatBits(1.25f), floatBits(-0.75f), 192u},
               {posZero, floatBits(4.0f), 1u}}}},
    };

    // Face 1: adjacent to Face 0 along edge (v1, v2) with attribute seams on shared vertices.
    faces[1].code = 7u;
    faces[1].vertices = {2u, 1u, 3u};
    faces[1].colors = {{{201u, 202u, 203u}, {40u, 50u, 60u}, {250u, 128u, 1u}}};
    faces[1].layers = {
        {2u, {{{floatBits(0.25f), floatBits(0.75f), 200u},
               {floatBits(1.0f), floatBits(0.5f), 128u},
               {floatBits(-1.5f), floatBits(2.25f), 33u}}}},
    };

    // Face 2: zero-layer triangle retaining per-corner RGB and index order.
    faces[2].code = 3u;
    faces[2].vertices = {0u, 2u, 3u};
    faces[2].colors = {{{11u, 22u, 33u}, {44u, 55u, 66u}, {77u, 88u, 99u}}};
    faces[2].layers = {};

    const BuiltZone built = buildSyntheticZone(textures, vertices, faces);
    Reader reader(built.bytes);
    const ZoneMap map(reader);

    require(map.triangles.size() == 3u, "triangle count");
    require(map.layerAttributes.size() == 3u, "total layer attributes count");
    for (std::size_t f = 0; f < faces.size(); ++f) {
        const auto& gotFace = map.triangles[f];
        require(gotFace.offset == built.faceOffsets[f], "face offset preserved");
        require(gotFace.code == faces[f].code, "face code preserved");
        require(gotFace.vertices == faces[f].vertices, "face vertex order preserved");
        require(gotFace.colors == faces[f].colors, "face corner RGB bytes preserved");
        require(gotFace.layers.size() == faces[f].layers.size(), "face layer count preserved");
        for (std::size_t l = 0; l < faces[f].layers.size(); ++l) {
            require(gotFace.layers[l] == faces[f].layers[l].texture, "triangle.layers texture preserved");
            for (std::size_t c = 0; c < 3u; ++c) {
                const auto corner = map.layerCorner(f, l, c);
                require(corner.face == f && corner.layer == l && corner.corner == c,
                        "layerCorner indices");
                require(corner.faceCode == faces[f].code, "layerCorner faceCode");
                require(corner.vertex == faces[f].vertices[c], "layerCorner vertex");
                require(corner.texture == faces[f].layers[l].texture, "layerCorner texture");
                require(corner.color == faces[f].colors[c], "layerCorner color");
                const auto& expectedUv = faces[f].layers[l].corners[c];
                require(floatBits(corner.u) == expectedUv.uBits, "layerCorner U bit pattern");
                require(floatBits(corner.v) == expectedUv.vBits, "layerCorner V bit pattern");
                require(corner.alpha == expectedUv.alpha, "layerCorner alpha");
                const auto& expectedV = vertices[faces[f].vertices[c]];
                require(floatBits(corner.position.x) == floatBits(expectedV.position.x) &&
                        floatBits(corner.position.y) == floatBits(expectedV.position.y) &&
                        floatBits(corner.position.z) == floatBits(expectedV.position.z),
                        "layerCorner position");
                for (std::size_t k = 0; k < 3u; ++k) {
                    require(floatBits(corner.vertexExtra[k]) == floatBits(expectedV.extra[k]),
                            "layerCorner vertexExtra");
                }
            }
        }
    }

    // Verify adjacent seam preservation on shared vertices v2 and v1.
    const auto seamA_v2 = map.layerCorner(0u, 0u, 2u);
    const auto seamB_v2 = map.layerCorner(1u, 0u, 0u);
    require(seamA_v2.vertex == seamB_v2.vertex && seamA_v2.texture == seamB_v2.texture &&
            seamA_v2.color != seamB_v2.color &&
            floatBits(seamA_v2.u) != floatBits(seamB_v2.u) &&
            seamA_v2.alpha != seamB_v2.alpha,
            "adjacent RGB and UV seam on shared vertex 2");
    const auto seamA_v1 = map.layerCorner(0u, 0u, 1u);
    const auto seamB_v1 = map.layerCorner(1u, 0u, 1u);
    require(seamA_v1.vertex == seamB_v1.vertex && seamA_v1.texture == seamB_v1.texture &&
            seamA_v1.color == seamB_v1.color &&
            floatBits(seamA_v1.u) != floatBits(seamB_v1.u) &&
            seamA_v1.alpha != seamB_v1.alpha,
            "adjacent UV and alpha seam on shared vertex 1");

    // Verify checked indices on layerCorner, including zero-layer face 2 and size_t max.
    const std::size_t huge = std::numeric_limits<std::size_t>::max();
    expectInvalid([&] { (void)map.layerCorner(3u, 0u, 0u); }, "face out of range");
    expectInvalid([&] { (void)map.layerCorner(huge, 0u, 0u); }, "face max out of range");
    expectInvalid([&] { (void)map.layerCorner(0u, 2u, 0u); }, "layer out of range");
    expectInvalid([&] { (void)map.layerCorner(0u, huge, 0u); }, "layer max out of range");
    expectInvalid([&] { (void)map.layerCorner(2u, 0u, 0u); }, "zero-layer face access");
    expectInvalid([&] { (void)map.layerCorner(0u, 0u, 3u); }, "corner out of range");
    expectInvalid([&] { (void)map.layerCorner(0u, 0u, huge); }, "corner max out of range");

    // Verify defensive checks inside layerCorner if internal indices are out of bounds.
    {
        ZoneMap badFirst = map;
        badFirst.triangles[0].firstLayer = badFirst.layerAttributes.size();
        expectInvalid([&] { (void)badFirst.layerCorner(0u, 0u, 0u); }, "firstLayer out of range");
        ZoneMap badVert = map;
        badVert.triangles[0].vertices[0] = static_cast<unsigned>(badVert.vertices.size());
        expectInvalid([&] { (void)badVert.layerCorner(0u, 0u, 0u); }, "vertex out of range");
        ZoneMap badTex = map;
        badTex.triangles[0].layers[0] = static_cast<unsigned>(badTex.textures.size());
        expectInvalid([&] { (void)badTex.layerCorner(0u, 0u, 0u); }, "texture out of range");
    }

    // Non-finite UV rejection: quiet NaN, negative NaN, signaling NaN, +inf, -inf across U and V.
    const std::array<std::uint32_t, 5> badFloats{
        0x7FC00000u, 0xFFC00000u, 0x7F800001u, 0x7F800000u, 0xFF800000u};
    for (std::uint32_t bits : badFloats) {
        auto badU = faces;
        badU[0].layers[1].corners[2].uBits = bits;
        const auto builtU = buildSyntheticZone(textures, vertices, badU);
        Reader rU(builtU.bytes);
        expectInvalid([&] { ZoneMap rejected(rU); }, "non-finite U");

        auto badV = faces;
        badV[1].layers[0].corners[1].vBits = bits;
        const auto builtV = buildSyntheticZone(textures, vertices, badV);
        Reader rV(builtV.bytes);
        expectInvalid([&] { ZoneMap rejected(rV); }, "non-finite V");
    }

    // Truncation at every byte offset across section 23 up to the trailer.
    for (std::size_t cut = built.section23Header; cut < built.bytes.size(); ++cut) {
        const auto cutOffset = static_cast<std::ptrdiff_t>(cut);
        Reader shortReader(std::vector<char>(built.bytes.begin(), built.bytes.begin() + cutOffset));
        expectInvalid([&] { ZoneMap rejected(shortReader); }, "section 23 truncation");
    }

    // Inflated layer count with truncated payload must be rejected before reading layers.
    {
        std::vector<char> inflated = built.bytes;
        const std::size_t countByte = built.faceOffsets[1] + 27u;
        inflated[countByte] = static_cast<char>(255u);
        Reader rInflated(inflated);
        expectInvalid([&] { ZoneMap rejected(rInflated); }, "inflated layer count");
    }

    // Invalid bounds inside section 23: texture ID, vertex ID, repeated vertex, corner count, declared size.
    {
        auto badTex = faces;
        badTex[0].layers[0].texture = static_cast<std::uint16_t>(textures.size());
        const auto builtTex = buildSyntheticZone(textures, vertices, badTex);
        Reader rTex(builtTex.bytes);
        expectInvalid([&] { ZoneMap rejected(rTex); }, "invalid texture ID");

        auto badVert = faces;
        badVert[1].vertices[2] = static_cast<unsigned>(vertices.size());
        const auto builtVert = buildSyntheticZone(textures, vertices, badVert);
        Reader rVert(builtVert.bytes);
        expectInvalid([&] { ZoneMap rejected(rVert); }, "invalid vertex ID");

        auto dupVert = faces;
        dupVert[0].vertices[2] = dupVert[0].vertices[0];
        const auto builtDup = buildSyntheticZone(textures, vertices, dupVert);
        Reader rDup(builtDup.bytes);
        expectInvalid([&] { ZoneMap rejected(rDup); }, "repeated vertex ID");

        auto badCount = faces;
        badCount[0].cornerCount = 4u;
        const auto builtCount = buildSyntheticZone(textures, vertices, badCount);
        Reader rCount(builtCount.bytes);
        expectInvalid([&] { ZoneMap rejected(rCount); }, "invalid corner count");

        const auto builtPlus = buildSyntheticZone(textures, vertices, faces, 1u);
        Reader rPlus(builtPlus.bytes);
        expectInvalid([&] { ZoneMap rejected(rPlus); }, "declared size too large");

        const auto builtMinus = buildSyntheticZone(textures, vertices, faces, 0xFFFFFFFFu);
        Reader rMinus(builtMinus.bytes);
        expectInvalid([&] { ZoneMap rejected(rMinus); }, "declared size too small");
    }

    std::cout << "zone_corners_synthetic ok\n";
}

struct SeenColor {
    bool seen = false;
    bool seam = false;
    std::array<std::uint8_t, 3> color{};
};

struct SeenLayerAttr {
    bool seen = false;
    bool seam = false;
    std::array<std::uint8_t, 3> color{};
    std::uint32_t uBits = 0;
    std::uint32_t vBits = 0;
    std::uint8_t alpha = 0;
};

void checkCorpusZone(const pp::fs::path& path, std::size_t expectedFaces,
                     std::size_t expectedLayers) {
    Reader rawReader(path);
    const std::vector<char>& raw = rawReader.bytes;
    Reader reader(raw);
    const ZoneMap map(reader);

    require(!map.sections.empty() && map.sections.back().type == 23u, "section 23 missing");
    const auto& sec23 = map.sections.back();
    require(sec23.end + 1u == raw.size(), "section 23 end mismatch");
    require(rawU16(raw, sec23.offset) == 23u, "section 23 raw tag mismatch");
    require(rawU32(raw, sec23.offset + 6u) == expectedFaces, "section 23 raw face count mismatch");
    require(map.triangles.size() == expectedFaces, "unexpected triangle count");

    std::size_t rawPos = sec23.offset + 10u;
    std::size_t totalLayers = 0;
    std::size_t totalCorners = 0;
    std::size_t zeroLayerFaces = 0;
    std::size_t alphaLt255 = 0;
    std::size_t alphaMid = 0;
    std::size_t uvOutsideUnit = 0;
    std::size_t uvNegative = 0;
    std::size_t colorSeamVerts = 0;
    std::size_t attrSeamVerts = 0;
    std::size_t firstLayeredFace = map.triangles.size();

    std::vector<SeenColor> seenColors(map.vertices.size());
    std::vector<SeenLayerAttr> seenLayerAttrs(map.vertices.size());

    for (std::size_t f = 0; f < map.triangles.size(); ++f) {
        const auto& face = map.triangles[f];
        require(face.offset == rawPos, "face.offset mismatch with raw walk");
        require(face.offset <= sec23.end && sec23.end - face.offset >= 28u, "raw face bounds");

        const unsigned rawCode = rawU8(raw, face.offset + 1u);
        const unsigned rawCornerCount = rawU32(raw, face.offset + 2u);
        require(rawCode == face.code, "face code mismatch");
        require(rawCornerCount == 3u, "raw corner count mismatch");

        std::array<unsigned, 3> rawVertices{};
        std::array<std::array<std::uint8_t, 3>, 3> rawRgb{};
        for (std::size_t c = 0; c < 3u; ++c) {
            const std::size_t cornerOff = face.offset + 6u + 7u * c;
            rawVertices[c] = rawU32(raw, cornerOff);
            rawRgb[c] = {rawU8(raw, cornerOff + 4u), rawU8(raw, cornerOff + 5u),
                         rawU8(raw, cornerOff + 6u)};
            require(rawVertices[c] == face.vertices[c], "face vertex mismatch");
            require(rawVertices[c] < map.vertices.size(), "raw vertex out of range");
            require(rawRgb[c] == face.colors[c], "face RGB mismatch");

            auto& sc = seenColors[rawVertices[c]];
            if (!sc.seen) {
                sc.seen = true;
                sc.color = rawRgb[c];
            } else if (!sc.seam && sc.color != rawRgb[c]) {
                sc.seam = true;
                ++colorSeamVerts;
            }
        }

        const unsigned rawLayerCount = rawU8(raw, face.offset + 6u + 3u * 7u);
        require(rawLayerCount == face.layers.size(), "face layer count mismatch");
        require(sec23.end - (face.offset + 28u) >= std::size_t(rawLayerCount) * 29u,
                "raw layers bounds");
        if (rawLayerCount == 0u) {
            ++zeroLayerFaces;
            expectInvalid([&] { (void)map.layerCorner(f, 0u, 0u); }, "corpus zero-layer access");
        } else if (firstLayeredFace == map.triangles.size()) {
            firstLayeredFace = f;
        }

        for (std::size_t l = 0; l < rawLayerCount; ++l) {
            const std::size_t layerOff = face.offset + 28u + 29u * l;
            const unsigned rawTex = rawU16(raw, layerOff);
            require(rawTex == face.layers[l], "layer texture mismatch");
            require(rawTex < map.textures.size(), "raw texture out of range");

            for (std::size_t c = 0; c < 3u; ++c) {
                const std::size_t attrOff = layerOff + 2u + 9u * c;
                const std::uint32_t rawUBits = rawU32(raw, attrOff);
                const std::uint32_t rawVBits = rawU32(raw, attrOff + 4u);
                const std::uint8_t rawAlpha = rawU8(raw, attrOff + 8u);
                require((rawUBits & 0x7F800000u) != 0x7F800000u &&
                        (rawVBits & 0x7F800000u) != 0x7F800000u,
                        "raw UV non-finite");

                const auto corner = map.layerCorner(f, l, c);
                require(corner.face == f && corner.layer == l && corner.corner == c,
                        "corpus layerCorner indices");
                require(corner.faceCode == rawCode, "corpus layerCorner faceCode");
                require(corner.vertex == rawVertices[c], "corpus layerCorner vertex");
                require(corner.texture == rawTex, "corpus layerCorner texture");
                require(corner.color == rawRgb[c], "corpus layerCorner RGB");
                require(floatBits(corner.u) == rawUBits, "corpus layerCorner U bit pattern");
                require(floatBits(corner.v) == rawVBits, "corpus layerCorner V bit pattern");
                require(corner.alpha == rawAlpha, "corpus layerCorner alpha");

                const auto& expectedVertex = map.vertices[rawVertices[c]];
                require(floatBits(corner.position.x) == floatBits(expectedVertex.position.x) &&
                        floatBits(corner.position.y) == floatBits(expectedVertex.position.y) &&
                        floatBits(corner.position.z) == floatBits(expectedVertex.position.z),
                        "corpus layerCorner position");
                for (std::size_t k = 0; k < 3u; ++k) {
                    require(floatBits(corner.vertexExtra[k]) == floatBits(expectedVertex.extra[k]),
                            "corpus layerCorner vertexExtra");
                }

                ++totalCorners;
                if (rawAlpha < 255u) ++alphaLt255;
                if (rawAlpha > 0u && rawAlpha < 255u) ++alphaMid;
                if (corner.u < 0.f || corner.u > 1.f || corner.v < 0.f || corner.v > 1.f) {
                    ++uvOutsideUnit;
                }
                if (corner.u < 0.f || corner.v < 0.f) ++uvNegative;

                auto& sa = seenLayerAttrs[rawVertices[c]];
                if (!sa.seen) {
                    sa.seen = true;
                    sa.color = rawRgb[c];
                    sa.uBits = rawUBits;
                    sa.vBits = rawVBits;
                    sa.alpha = rawAlpha;
                } else if (!sa.seam && (sa.color != rawRgb[c] || sa.uBits != rawUBits ||
                                        sa.vBits != rawVBits || sa.alpha != rawAlpha)) {
                    sa.seam = true;
                    ++attrSeamVerts;
                }
            }
            ++totalLayers;
        }
        rawPos = face.offset + 28u + std::size_t(rawLayerCount) * 29u;
    }

    require(rawPos == sec23.end, "raw walk did not end at section 23 boundary");
    require(totalLayers == expectedLayers, "unexpected total layer count");
    require(map.layerAttributes.size() == expectedLayers, "layerAttributes count mismatch");
    require(totalCorners == expectedLayers * 3u, "unexpected total corner count");

    // Representative bounds checks on the loaded corpus map.
    require(firstLayeredFace < map.triangles.size(), "expected at least one layered face");
    expectInvalid([&] { (void)map.layerCorner(map.triangles.size(), 0u, 0u); }, "corpus face bound");
    expectInvalid([&] { (void)map.layerCorner(firstLayeredFace,
                                              map.triangles[firstLayeredFace].layers.size(), 0u); },
                  "corpus layer bound");
    expectInvalid([&] { (void)map.layerCorner(firstLayeredFace, 0u, 3u); }, "corpus corner bound");

    std::cout << path.filename().string()
              << " faces=" << map.triangles.size()
              << " zero_layer_faces=" << zeroLayerFaces
              << " layers=" << totalLayers
              << " corners=" << totalCorners
              << " alpha_lt_255=" << alphaLt255
              << " alpha_mid=" << alphaMid
              << " uv_outside_0_1=" << uvOutsideUnit
              << " uv_negative=" << uvNegative
              << " color_seam_verts=" << colorSeamVerts
              << " attr_seam_verts=" << attrSeamVerts
              << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 1 || argc == 2, "expected no args for synthetic or PREY_ZONE_ROOT for corpus");
        if (argc == 1) {
            testSynthetic();
            return 0;
        }
        const pp::fs::path dir(argv[1]);
        checkCorpusZone(dir / "cretaceous13.zon", 43806u, 105657u);
        checkCorpusZone(dir / "cretaceous24.zon", 43806u, 105657u);
        checkCorpusZone(dir / "trophy_gallery.ZON", 7789u, 7789u);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
