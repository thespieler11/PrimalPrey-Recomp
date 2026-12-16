#include "assets.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {
using pp::AddressMode;
using pp::AlphaMode;
using pp::BatchGrouping;
using pp::ColorChannelOrder;
using pp::CullMode;
using pp::DepthMode;
using pp::DrawBatch;
using pp::DrawState;
using pp::FilterMode;
using pp::FogParams;
using pp::MaterialBinding;
using pp::Matrix;
using pp::MissingMaterialPolicy;
using pp::Model;
using pp::ModelSceneOptions;
using pp::Point;
using pp::Reader;
using pp::SceneVertex;
using pp::TextureRef;
using pp::VertexColorMode;
using pp::Viewport;
using pp::ZoneMap;
using pp::ZoneSceneOptions;
using pp::require;

std::uint32_t floatBits(float value) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

bool sameFloatBits(float a, float b) noexcept {
    return floatBits(a) == floatBits(b);
}

bool samePointBits(Point a, Point b) noexcept {
    return sameFloatBits(a.x, b.x) && sameFloatBits(a.y, b.y) && sameFloatBits(a.z, b.z);
}

template <class Action>
void expectRejected(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

struct Bytes {
    std::vector<char> bytes;

    void u8(unsigned v) { bytes.push_back(static_cast<char>(v & 255u)); }
    void u16(unsigned v) {
        u8(v);
        u8(v >> 8);
    }
    void u32(unsigned v) {
        u16(v);
        u16(v >> 16);
    }
    void patchU32(std::size_t at, unsigned v) {
        bytes.at(at + 0) = static_cast<char>(v & 255u);
        bytes.at(at + 1) = static_cast<char>((v >> 8) & 255u);
        bytes.at(at + 2) = static_cast<char>((v >> 16) & 255u);
        bytes.at(at + 3) = static_cast<char>((v >> 24) & 255u);
    }
    void real(float v) { u32(floatBits(v)); }
    void zero(std::size_t n) { bytes.insert(bytes.end(), n, 0); }
    void text(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
    void str(const std::string& s) {
        u16(static_cast<unsigned>(s.size()));
        text(s);
    }
};

Model makeSyntheticModel() {
    Bytes b;
    b.text("SSMO");
    b.u32(1u);
    // 6 vertices, 4 triangles, 3 materials, 2 frames, 0 clips, 3 groups, 0 model tags.
    for (unsigned n : {6u, 4u, 3u, 2u, 0u, 3u, 0u}) b.u16(n);

    auto addFace = [&](std::array<unsigned, 3> idx, std::array<float, 6> uv, unsigned group) {
        for (unsigned v : idx) b.u16(v);
        b.zero(2);
        for (float t : uv) b.real(t);
        b.u16(group);
        b.zero(2);
    };
    // Group 0: two faces sharing v1 (identical UV -> reuse) and v2 (different UV -> seam).
    addFace({0u, 1u, 2u}, {-1.25f, 0.5f, 0.5f, 0.25f, 2.5f, 1.0f}, 0u);
    addFace({1u, 3u, 2u}, {0.5f, 0.25f, 1.0f, 1.0f, -0.5f, 1.0f}, 0u);
    // Group 1: hard geometry boundary using v4/v5 at same XYZ as v0/v1.
    addFace({4u, 5u, 2u}, {0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 1.0f}, 1u);
    // Group 2: absent material (no skins in group 2).
    addFace({0u, 2u, 3u}, {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f}, 2u);

    // 3 materials.
    for (const char* tex : {"file;mat0.stx", "file;mat1.stx", "file;mat2.stx"}) {
        b.zero(4);
        b.str(tex);
    }

    // Frame 0.
    b.zero(8);
    b.str("frame0");
    b.zero(3);
    const std::array<Point, 6> f0{{
        {0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f},
        {1.f, 1.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 0.f, 0.f},
    }};
    for (Point p : f0) {
        b.real(p.x);
        b.real(p.y);
        b.real(p.z);
    }

    // Frame 1 (shifted by +10 on Y).
    b.zero(8);
    b.str("frame1");
    b.zero(3);
    for (Point p : f0) {
        b.real(p.x);
        b.real(p.y + 10.f);
        b.real(p.z);
    }

    // Group 0: two skins (material 0 and material 1).
    b.zero(8);
    b.str("body");
    b.u16(2u);
    b.u16(0u); b.str("default");
    b.u16(1u); b.str("alt");
    b.u16(0u);
    // Group 1: one skin (material 2).
    b.zero(8);
    b.str("head");
    b.u16(1u);
    b.u16(2u); b.str("default");
    b.u16(0u);
    // Group 2: zero skins (absent material).
    b.zero(8);
    b.str("untextured");
    b.u16(0u);
    b.u16(0u);

    Reader reader(b.bytes);
    return Model(reader);
}

struct SyntheticLayer {
    unsigned textureId;
    std::array<float, 3> u;
    std::array<float, 3> v;
    std::array<std::uint8_t, 3> alpha;
};

struct SyntheticFace {
    unsigned code;
    std::array<unsigned, 3> vertices;
    std::array<std::array<std::uint8_t, 3>, 3> colors;
    std::vector<SyntheticLayer> layers;
};

ZoneMap makeSyntheticZone() {
    Bytes b;
    b.text("SMAP");
    b.u16(0x202u);
    b.u32(2u);
    b.u32(2u);
    b.real(1.f);
    b.zero(26);
    b.u32(0u);

    auto beginSection = [&](unsigned tag) -> std::pair<std::size_t, std::size_t> {
        b.u16(tag);
        const std::size_t lenPos = b.bytes.size();
        b.u32(0u);
        return {lenPos, b.bytes.size()};
    };
    auto endSection = [&](std::pair<std::size_t, std::size_t> s, unsigned declaredExtra,
                          unsigned measuredExtra) {
        const std::size_t body = b.bytes.size() - s.second;
        b.patchU32(s.first, static_cast<unsigned>(body + declaredExtra - measuredExtra));
    };

    // Section 5: PlayerStart.
    {
        auto s = beginSection(5u);
        b.u32(1u);
        b.str("PlayerStart");
        b.real(0.5f); b.real(0.5f); b.real(2.f);
        b.real(0.f); b.real(0.f); b.real(0.f);
        b.zero(29);
        endSection(s, 0u, 4u);
    }
    // Sections 7, 10, 12, 13 (empty).
    {
        auto s = beginSection(7u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(10u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(12u);
        b.u32(0u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(13u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    // Section 15: 3 textures (texA, texB, texUnbound).
    {
        auto s = beginSection(15u);
        b.u16(3u);
        b.str("texA");
        b.str("texB");
        b.str("texUnbound");
        endSection(s, 2u, 0u);
    }
    // Section 16: 6 vertices, with v4/v5 duplicating XYZ of v0/v1 (hard geometry boundary).
    const std::array<Point, 6> verts{{
        {0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f},
        {1.f, 1.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 0.f, 0.f},
    }};
    {
        auto s = beginSection(16u);
        b.u32(static_cast<unsigned>(verts.size()));
        for (Point p : verts) {
            b.real(p.x); b.real(p.y); b.real(p.z);
            b.zero(12);
        }
        endSection(s, 0u, 0u);
    }

    const std::vector<SyntheticFace> faces{
        // Face 0: 3 layers (texA, texB, texA), out-of-unit UVs, nonbinary alpha, distinct RGB.
        {
            7u,
            {0u, 1u, 2u},
            {{{10u, 20u, 30u}, {40u, 50u, 60u}, {70u, 80u, 90u}}},
            {
                {0u, {-0.5f, 1.5f, 0.5f}, {0.25f, 0.25f, 2.0f}, {255u, 255u, 255u}},
                {1u, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0u, 128u, 255u}},
                {0u, {0.25f, 0.75f, 0.25f}, {0.25f, 0.25f, 0.75f}, {64u, 192u, 255u}},
            },
        },
        // Face 1: shares v1 (identical -> reuse) and v2 (UV seam on layer 0, alpha seam on layer 1).
        {
            7u,
            {1u, 3u, 2u},
            {{{40u, 50u, 60u}, {100u, 110u, 120u}, {70u, 80u, 90u}}},
            {
                {0u, {1.5f, 2.25f, 9.0f}, {0.25f, 1.25f, 2.0f}, {255u, 255u, 255u}},
                {1u, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f}, {128u, 200u, 17u}},
            },
        },
        // Face 2: zero layers.
        {
            3u,
            {0u, 2u, 3u},
            {{{1u, 2u, 3u}, {4u, 5u, 6u}, {7u, 8u, 9u}}},
            {},
        },
        // Face 3: hard geometry boundary on v4/v5 (same XYZ/UV/RGB/alpha as Face 0 v0/v1),
        // plus RGB seam on shared v2 ({71,80,90} vs {70,80,90}).
        {
            7u,
            {4u, 5u, 2u},
            {{{10u, 20u, 30u}, {40u, 50u, 60u}, {71u, 80u, 90u}}},
            {
                {0u, {-0.5f, 1.5f, 0.5f}, {0.25f, 0.25f, 2.0f}, {255u, 255u, 255u}},
            },
        },
        // Face 4: uses texUnbound (texture ID 2) for absent-material tests.
        {
            9u,
            {0u, 1u, 3u},
            {{{11u, 22u, 33u}, {44u, 55u, 66u}, {77u, 88u, 99u}}},
            {
                {2u, {0.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {255u, 255u, 255u}},
            },
        },
        // Face 5: layer 0 = texB, layer 1 = texA (for blended layer ordering tests).
        {
            7u,
            {0u, 3u, 2u},
            {{{15u, 25u, 35u}, {45u, 55u, 65u}, {75u, 85u, 95u}}},
            {
                {1u, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f}, {255u, 255u, 255u}},
                {0u, {0.1f, 0.9f, 0.1f}, {0.1f, 0.9f, 0.9f}, {90u, 90u, 90u}},
            },
        },
        // Face 6: layer 0 = texA, layer 1 = texA (for blended layer ordering tests).
        {
            7u,
            {1u, 3u, 0u},
            {{{20u, 30u, 40u}, {50u, 60u, 70u}, {80u, 90u, 100u}}},
            {
                {0u, {0.2f, 0.8f, 0.2f}, {0.2f, 0.8f, 0.8f}, {255u, 255u, 255u}},
                {0u, {0.3f, 0.7f, 0.3f}, {0.3f, 0.7f, 0.7f}, {150u, 150u, 150u}},
            },
        },
    };

    // Section 18: 4 cells; put all faces in cell (0, 0).
    {
        auto s = beginSection(18u);
        b.u32(4u);
        b.u16(static_cast<unsigned>(faces.size()));
        for (unsigned i = 0; i < faces.size(); ++i) b.u32(i);
        b.u16(0u);
        b.u16(0u);
        b.u16(0u);
        endSection(s, 0u, 0u);
    }
    // Sections 20, 21, 22.
    {
        auto s = beginSection(20u);
        b.u8(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(21u);
        b.u8(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(22u);
        b.u32(0u);
        endSection(s, 0u, 4u);
    }
    // Section 23: faces and per-layer attributes.
    {
        auto s = beginSection(23u);
        b.u32(static_cast<unsigned>(faces.size()));
        unsigned totalLayers = 0u;
        for (const auto& face : faces) {
            b.u8(0u);
            b.u8(face.code);
            b.u32(3u);
            for (unsigned c = 0; c < 3u; ++c) {
                b.u32(face.vertices[c]);
                for (std::uint8_t ch : face.colors[c]) b.u8(ch);
            }
            b.u8(static_cast<unsigned>(face.layers.size()));
            for (const auto& layer : face.layers) {
                ++totalLayers;
                b.u16(layer.textureId);
                for (unsigned c = 0; c < 3u; ++c) {
                    b.real(layer.u[c]);
                    b.real(layer.v[c]);
                    b.u8(layer.alpha[c]);
                }
            }
        }
        endSection(s, 2u * totalLayers, 0u);
    }
    b.u8(2u);

    Reader reader(b.bytes);
    return ZoneMap(reader);
}

void verifyZoneBatchesAgainstReader(const ZoneMap& map, const pp::SceneBatchList& scene,
                                    bool expectAllBound) {
    std::uint32_t prevLayer = 0u;
    for (std::size_t bIdx = 0; bIdx < scene.batches.size(); ++bIdx) {
        const auto& batch = scene.batches[bIdx];
        pp::validateDrawBatch(batch, expectAllBound);
        require(batch.source == pp::BatchSourceKind::ZoneTerrain, "zone batch source kind");
        require(batch.sourceMaterialId.has_value() &&
                *batch.sourceMaterialId == batch.materialGroup,
                "zone batch texture ID match");
        if (bIdx > 0u) {
            require(batch.layerOrdinal >= prevLayer, "zone batch layer ordinal must be non-decreasing");
        }
        prevLayer = batch.layerOrdinal;

        const std::size_t triCount = batch.indices.size() / 3u;
        require(batch.sourceFaceIndices.size() == triCount, "zone sourceFaceIndices count");
        require(batch.sourceVertexIndices.size() == batch.vertices.size(), "zone sourceVertexIndices count");

        for (std::size_t t = 0; t < triCount; ++t) {
            const std::uint32_t faceIdx = batch.sourceFaceIndices[t];
            for (std::size_t c = 0; c < 3u; ++c) {
                const std::uint32_t vIdx = batch.indices[3u * t + c];
                const SceneVertex& actual = batch.vertices[vIdx];
                const std::uint32_t srcV = batch.sourceVertexIndices[vIdx];
                const ZoneMap::LayerCorner expected = map.layerCorner(faceIdx, batch.layerOrdinal, c);
                require(srcV == expected.vertex, "zone emitted source vertex mismatch");
                require(batch.materialGroup == expected.texture, "zone emitted texture mismatch");
                require(samePointBits(actual.position, expected.position), "zone position mismatch");
                require(sameFloatBits(actual.u, expected.u) && sameFloatBits(actual.v, expected.v),
                        "zone raw UV mismatch");
                require(actual.color == expected.color, "zone RGB bytes mismatch");
                require(actual.alpha == expected.alpha, "zone alpha byte mismatch");
            }
        }
    }
}

void testModelScene() {
    const Model model = makeSyntheticModel();

    DrawState s0{};
    s0.addressU = AddressMode::Wrap;
    s0.addressV = AddressMode::Clamp;
    s0.alpha = AlphaMode::Opaque;
    DrawState s1{};
    s1.addressU = AddressMode::Clamp;
    s1.addressV = AddressMode::Clamp;
    s1.alpha = AlphaMode::AlphaTest;
    s1.alphaReference = 0.25f;
    DrawState s2{};
    s2.cull = CullMode::Back;
    s2.frontCounterClockwise = true;

    ModelSceneOptions opts{};
    opts.frameIndex = 0u;
    opts.groupVisible = {true, true, false}; // hide skinless group 2
    opts.groupSkinIndex = {0u, 0u, 0u};
    opts.materialBindings = {
        MaterialBinding{TextureRef{100u, true, {}}, s0},
        MaterialBinding{TextureRef{101u, true, "override_alt"}, s1},
        MaterialBinding{TextureRef{102u, true, {}}, s2},
    };
    opts.fog = FogParams{true, 5.f, 50.f, {0.2f, 0.3f, 0.4f}};

    const auto built = pp::buildModelScene(model, opts);
    require(built.stats.inputFaces == 4u && built.stats.skippedInvisibleFaces == 1u &&
            built.stats.emittedTriangles == 3u && built.batches.size() == 2u,
            "model batch and face counts");
    require(built.stats.outOfUnitUvCorners == 3u, "model out-of-unit UV corner count");

    // Batch 0 (group 0): 2 faces, v1 shared identically -> 1 reuse, v2 UV seam -> split = 5 vertices.
    const auto& b0 = built.batches[0];
    pp::validateDrawBatch(b0, true);
    require(b0.materialGroup == 0u && b0.layerOrdinal == 0u &&
            b0.sourceMaterialId == 0u && b0.texture.id == 100u &&
            b0.texture.name == "file;mat0.stx", "model group 0 binding");
    require(b0.vertices.size() == 5u && b0.indices.size() == 6u, "model group 0 seam preservation");
    // Face 0 corners: (0, 1, 2) with exact raw UVs.
    require(b0.sourceVertexIndices[b0.indices[0]] == 0u &&
            sameFloatBits(b0.vertices[b0.indices[0]].u, -1.25f) &&
            sameFloatBits(b0.vertices[b0.indices[0]].v, 0.5f), "model corner 0 UV");
    require(b0.indices[1] == b0.indices[3], "model shared identical vertex reused");
    require(b0.indices[2] != b0.indices[5] &&
            b0.sourceVertexIndices[b0.indices[2]] == 2u &&
            b0.sourceVertexIndices[b0.indices[5]] == 2u &&
            sameFloatBits(b0.vertices[b0.indices[2]].u, 2.5f) &&
            sameFloatBits(b0.vertices[b0.indices[5]].u, -0.5f),
            "model UV seam split");

    // Batch 1 (group 1): material 2, distinct state.
    const auto& b1 = built.batches[1];
    pp::validateDrawBatch(b1, true);
    require(b1.materialGroup == 1u && b1.sourceMaterialId == 2u &&
            b1.texture.id == 102u && b1.state.cull == CullMode::Back &&
            b1.state.frontCounterClockwise, "model group 1 state");

    // Skin choice + frame 1 selection.
    opts.frameIndex = 1u;
    opts.groupVisible = {true, false, false};
    opts.groupSkinIndex = {1u, 0u, 0u};
    const auto altFrame = pp::buildModelScene(model, opts);
    require(altFrame.batches.size() == 1u && altFrame.batches[0].sourceMaterialId == 1u &&
            altFrame.batches[0].texture.id == 101u &&
            altFrame.batches[0].texture.name == "override_alt" &&
            altFrame.batches[0].state.alpha == AlphaMode::AlphaTest,
            "model alternate skin selection");
    require(samePointBits(altFrame.batches[0].vertices[altFrame.batches[0].indices[0]].position,
                          {0.f, 10.f, 0.f}), "model frame 1 vertex position");

    // Absent material (group 2 visible) under Reject, Skip, and AllowUnbound.
    opts.groupVisible = {false, false, true};
    opts.missingMaterial = MissingMaterialPolicy::Reject;
    expectRejected([&] { (void)pp::buildModelScene(model, opts); }, "absent model material reject");

    opts.missingMaterial = MissingMaterialPolicy::Skip;
    const auto skipped = pp::buildModelScene(model, opts);
    require(skipped.batches.empty() && skipped.stats.skippedUnboundPrimitives == 1u,
            "absent model material skip");

    opts.missingMaterial = MissingMaterialPolicy::AllowUnbound;
    const auto unbound = pp::buildModelScene(model, opts);
    require(unbound.batches.size() == 1u && !unbound.batches[0].texture.bound &&
            !unbound.batches[0].sourceMaterialId.has_value(),
            "absent model material unbound");
    pp::validateDrawBatch(unbound.batches[0], false);
    expectRejected([&] { pp::validateDrawBatch(unbound.batches[0], true); },
                   "unbound model batch rejected for upload");
}

void testZoneScene() {
    const ZoneMap map = makeSyntheticZone();

    DrawState texAState{};
    texAState.addressU = AddressMode::Wrap;
    texAState.addressV = AddressMode::Wrap;
    texAState.alpha = AlphaMode::Opaque;
    texAState.colorOrder = ColorChannelOrder::Rgb;
    texAState.vertexColor = VertexColorMode::ModulateRgb;

    DrawState texBState{};
    texBState.addressU = AddressMode::Clamp;
    texBState.addressV = AddressMode::Wrap;
    texBState.alpha = AlphaMode::Opaque;
    texBState.colorOrder = ColorChannelOrder::Bgr;
    texBState.vertexColor = VertexColorMode::ModulateRgba;

    // Test faces 0, 1, 2 (zero-layer), 3 (hard boundary + RGB seam) with texA and texB bound.
    ZoneSceneOptions opts{};
    opts.visibleFaces = std::vector<std::uint32_t>{0u, 1u, 2u, 3u};
    opts.textureBindings = {
        MaterialBinding{TextureRef{10u, true, {}}, texAState},
        MaterialBinding{TextureRef{20u, true, {}}, texBState},
        std::nullopt, // texUnbound intentionally unmapped
    };
    opts.missingMaterial = MissingMaterialPolicy::Reject;

    const auto built = pp::buildZoneScene(map, opts);
    require(built.stats.inputFaces == 4u && built.stats.zeroLayerFaces == 1u &&
            built.stats.emittedTriangles == 6u && built.batches.size() == 3u,
            "zone layer counts and zero-layer skip");
    // Exact corner counts: Face 0 L0 (3 out), Face 1 L0 (3 out), Face 3 L0 (3 out) = 9 out-of-unit UVs.
    // Nonbinary alpha: Face 0 L1 (128), Face 0 L2 (64, 192), Face 1 L1 (128, 200, 17) = 6 corners.
    require(built.stats.outOfUnitUvCorners == 9u, "zone out-of-unit UV count");
    require(built.stats.nonBinaryAlphaCorners == 6u, "zone nonbinary alpha count");
    verifyZoneBatchesAgainstReader(map, built, true);

    // Batch 0: Layer 0, texA (Face 0, Face 1, Face 3) -> 3 tris.
    // Vertices: Face 0 (v0, v1, v2) + Face 1 (reuse v1, v3, UV-seam v2) + Face 3 (hard v4, hard v5, RGB-seam v2) = 8!
    const auto& l0 = built.batches[0];
    require(l0.layerOrdinal == 0u && l0.materialGroup == 0u && l0.texture.id == 10u &&
            l0.vertices.size() == 8u && l0.indices.size() == 9u,
            "zone layer 0 seams and hard geometry boundaries");
    require(l0.indices[1] == l0.indices[3], "zone layer 0 identical shared vertex reused");
    require(l0.indices[2] != l0.indices[5], "zone layer 0 UV seam split");
    require(l0.indices[2] != l0.indices[8] && l0.indices[5] != l0.indices[8],
            "zone layer 0 RGB seam split");
    require(l0.indices[0] != l0.indices[6] && l0.indices[1] != l0.indices[7],
            "zone hard geometry boundary kept distinct");
    require(l0.state.colorOrder == ColorChannelOrder::Rgb &&
            l0.state.vertexColor == VertexColorMode::ModulateRgb,
            "zone layer 0 channel interpretation");

    // Batch 1: Layer 1, texB (Face 0, Face 1) -> 2 tris.
    // Vertices: Face 0 (v0, v1, v2) + Face 1 (reuse v1, v3, alpha-seam v2) = 5!
    const auto& l1 = built.batches[1];
    require(l1.layerOrdinal == 1u && l1.materialGroup == 1u && l1.texture.id == 20u &&
            l1.vertices.size() == 5u && l1.indices.size() == 6u,
            "zone layer 1 alpha seam split");
    require(l1.indices[1] == l1.indices[3], "zone layer 1 identical shared vertex reused");
    require(l1.indices[2] != l1.indices[5], "zone layer 1 alpha seam split");
    require(l1.state.colorOrder == ColorChannelOrder::Bgr &&
            l1.state.addressU == AddressMode::Clamp,
            "zone layer 1 explicit state");

    // Batch 2: Layer 2, texA (Face 0 only) -> kept strictly separate from Layer 0 texA!
    const auto& l2 = built.batches[2];
    require(l2.layerOrdinal == 2u && l2.materialGroup == 0u && l2.texture.id == 10u &&
            l2.vertices.size() == 3u && l2.indices.size() == 3u,
            "zone layer 2 kept distinct from layer 0 with same texture");

    // Blended layers MUST NOT reorder across faces: faces {5, 0, 6} have layer 1 textures {texA, texB, texA}.
    DrawState blendLayer1 = texAState;
    blendLayer1.alpha = AlphaMode::AlphaBlend;
    blendLayer1.depth = DepthMode::ReadOnly;
    ZoneSceneOptions blendOpts = opts;
    blendOpts.visibleFaces = std::vector<std::uint32_t>{5u, 0u, 6u};
    blendOpts.layerStateOverrides = {std::nullopt, blendLayer1};
    blendOpts.grouping = BatchGrouping::ByLayerAndMaterial;
    const auto blended = pp::buildZoneScene(map, blendOpts);
    verifyZoneBatchesAgainstReader(map, blended, true);
    // Layer 0 (Opaque, ByLayerAndMaterial): texA (faces 0, 6), texB (face 5) -> 2 batches.
    // Layer 1 (AlphaBlend): MUST preserve face order -> texA (face 5), texB (face 0), texA (face 6) -> 3 batches!
    // Layer 2 (Opaque): texA (face 0) -> 1 batch. Total = 6 batches.
    require(blended.batches.size() == 6u, "blended layer batch count");
    require(blended.batches[0].layerOrdinal == 0u && blended.batches[0].materialGroup == 0u, "L0 texA");
    require(blended.batches[1].layerOrdinal == 0u && blended.batches[1].materialGroup == 1u, "L0 texB");
    require(blended.batches[2].layerOrdinal == 1u && blended.batches[2].materialGroup == 0u &&
            blended.batches[2].sourceFaceIndices.at(0) == 5u &&
            blended.batches[2].state.alpha == AlphaMode::AlphaBlend &&
            blended.batches[2].state.depth == DepthMode::ReadOnly,
            "L1 blended batch 0 preserves face 5 order");
    require(blended.batches[3].layerOrdinal == 1u && blended.batches[3].materialGroup == 1u &&
            blended.batches[3].sourceFaceIndices.at(0) == 0u,
            "L1 blended batch 1 preserves face 0 order");
    require(blended.batches[4].layerOrdinal == 1u && blended.batches[4].materialGroup == 0u &&
            blended.batches[4].sourceFaceIndices.at(0) == 6u,
            "L1 blended batch 2 preserves face 6 order");
    require(blended.batches[5].layerOrdinal == 2u && blended.batches[5].materialGroup == 0u, "L2 texA");

    // PreserveFaceOrder also preserves Layer 0 order: face 5 (texB), then faces 0 & 6 coalesced (texA).
    blendOpts.grouping = BatchGrouping::PreserveFaceOrder;
    const auto preserved = pp::buildZoneScene(map, blendOpts);
    verifyZoneBatchesAgainstReader(map, preserved, true);
    require(preserved.batches.size() == 6u &&
            preserved.batches[0].layerOrdinal == 0u && preserved.batches[0].materialGroup == 1u &&
            preserved.batches[1].layerOrdinal == 0u && preserved.batches[1].materialGroup == 0u &&
            preserved.batches[1].sourceFaceIndices == (std::vector<std::uint32_t>{0u, 6u}),
            "PreserveFaceOrder layer 0 order");

    // Absent material (Face 4 uses texUnbound = texture ID 2).
    ZoneSceneOptions absentOpts = opts;
    absentOpts.visibleFaces = std::vector<std::uint32_t>{4u};
    absentOpts.missingMaterial = MissingMaterialPolicy::Reject;
    expectRejected([&] { (void)pp::buildZoneScene(map, absentOpts); }, "absent zone material reject");

    absentOpts.missingMaterial = MissingMaterialPolicy::Skip;
    const auto skipped = pp::buildZoneScene(map, absentOpts);
    require(skipped.batches.empty() && skipped.stats.skippedUnboundPrimitives == 1u,
            "absent zone material skip");

    absentOpts.missingMaterial = MissingMaterialPolicy::AllowUnbound;
    const auto unbound = pp::buildZoneScene(map, absentOpts);
    require(unbound.batches.size() == 1u && !unbound.batches[0].texture.bound &&
            unbound.batches[0].texture.name == "texUnbound",
            "absent zone material unbound");
    verifyZoneBatchesAgainstReader(map, unbound, false);
    expectRejected([&] { pp::validateDrawBatch(unbound.batches[0], true); },
                   "unbound zone batch rejected for upload");

    // Explicit empty visibility list yields zero batches.
    ZoneSceneOptions emptyVis = opts;
    emptyVis.visibleFaces = std::vector<std::uint32_t>{};
    const auto emptyScene = pp::buildZoneScene(map, emptyVis);
    require(emptyScene.batches.empty() && emptyScene.stats.inputFaces == 0u, "empty visibleFaces");
}

void testInvalidInputs() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Matrix, viewport, fog, state rejections.
    Matrix badMat = pp::identityMatrix();
    badMat[2][3] = nan;
    expectRejected([&] { pp::validateMatrix(badMat, "bad"); }, "NaN matrix");
    badMat[2][3] = inf;
    expectRejected([&] { pp::validateMatrix(badMat, "bad"); }, "Inf matrix");

    expectRejected([&] { pp::validateViewport({0.f, 0.f, 0.f, 10.f, 0.f, 1.f}); }, "zero width viewport");
    expectRejected([&] { pp::validateViewport({0.f, 0.f, 10.f, -1.f, 0.f, 1.f}); }, "negative height viewport");
    expectRejected([&] { pp::validateViewport({nan, 0.f, 10.f, 10.f, 0.f, 1.f}); }, "NaN viewport");
    expectRejected([&] { pp::validateViewport({0.f, 0.f, 10.f, 10.f, 0.8f, 0.2f}); }, "inverted viewport depth");
    expectRejected([&] { pp::validateViewport({0.f, 0.f, 10.f, 10.f, -0.1f, 1.f}); }, "negative minDepth");
    expectRejected([&] { pp::validateViewport({0.f, 0.f, 10.f, 10.f, 0.f, 1.1f}); }, "maxDepth > 1");

    expectRejected([&] { pp::validateFog({true, 10.f, 10.f, {0.f, 0.f, 0.f}}); }, "fog end == start");
    expectRejected([&] { pp::validateFog({true, 20.f, 10.f, {0.f, 0.f, 0.f}}); }, "fog end < start");
    expectRejected([&] { pp::validateFog({false, nan, 10.f, {0.f, 0.f, 0.f}}); }, "NaN fog start");
    expectRejected([&] { pp::validateFog({false, 0.f, 10.f, {1.5f, 0.f, 0.f}}); }, "fog color > 1");

    DrawState badState{};
    badState.alphaReference = -0.01f;
    expectRejected([&] { pp::validateDrawState(badState); }, "negative alphaReference");
    badState.alphaReference = nan;
    expectRejected([&] { pp::validateDrawState(badState); }, "NaN alphaReference");
    badState = DrawState{};
    badState.addressU = static_cast<AddressMode>(99);
    expectRejected([&] { pp::validateDrawState(badState); }, "invalid AddressMode");
    badState = DrawState{};
    badState.alpha = static_cast<AlphaMode>(99);
    expectRejected([&] { pp::validateDrawState(badState); }, "invalid AlphaMode");

    // DrawBatch validation.
    DrawBatch batch{};
    batch.texture = TextureRef{1u, true, "t"};
    batch.vertices = {
        {{0.f, 0.f, 0.f}, 0.f, 0.f, {255u, 255u, 255u}, 255u},
        {{1.f, 0.f, 0.f}, 1.f, 0.f, {255u, 255u, 255u}, 255u},
        {{0.f, 1.f, 0.f}, 0.f, 1.f, {255u, 255u, 255u}, 255u},
    };
    batch.indices = {0u, 1u, 2u};
    pp::validateDrawBatch(batch, true);

    {
        DrawBatch b = batch;
        b.indices = {0u, 1u};
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "non-triangle index count");
    }
    {
        DrawBatch b = batch;
        b.indices = {0u, 1u, 3u};
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "out-of-range batch index");
    }
    {
        DrawBatch b = batch;
        b.vertices[1].position.y = inf;
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "Inf vertex position");
    }
    {
        DrawBatch b = batch;
        b.vertices[2].u = nan;
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "NaN vertex UV");
    }
    {
        DrawBatch b = batch;
        b.sourceVertexIndices = {0u, 1u};
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "mismatched sourceVertexIndices");
    }
    {
        DrawBatch b = batch;
        b.sourceFaceIndices = {0u, 1u};
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "mismatched sourceFaceIndices");
    }
    {
        DrawBatch b = batch;
        b.vertices.clear();
        expectRejected([&] { pp::validateDrawBatch(b, true); }, "empty batch vertices");
    }

    // Invalid caller buffers and corrupted model/zone data.
    const Model baseModel = makeSyntheticModel();
    {
        ModelSceneOptions o{};
        o.frameIndex = 2u;
        expectRejected([&] { (void)pp::buildModelScene(baseModel, o); }, "model frame out of range");
    }
    {
        ModelSceneOptions o{};
        o.groupVisible = {true};
        expectRejected([&] { (void)pp::buildModelScene(baseModel, o); }, "model groupVisible length");
    }
    {
        ModelSceneOptions o{};
        o.groupSkinIndex = {0u};
        expectRejected([&] { (void)pp::buildModelScene(baseModel, o); }, "model groupSkinIndex length");
    }
    {
        ModelSceneOptions o{};
        o.groupVisible = {true, false, false};
        o.groupSkinIndex = {9u, 0u, 0u};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildModelScene(baseModel, o); }, "model skin index out of range");
    }
    {
        ModelSceneOptions o{};
        o.materialBindings = {std::nullopt};
        expectRejected([&] { (void)pp::buildModelScene(baseModel, o); }, "model materialBindings length");
    }
    {
        Model badModel = baseModel;
        badModel.faces[0].idx[1] = 99u;
        ModelSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildModelScene(badModel, o); }, "corrupted model vertex index");
    }
    {
        Model badModel = baseModel;
        badModel.faces[0].uv[3] = nan;
        ModelSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildModelScene(badModel, o); }, "corrupted model UV");
    }

    const ZoneMap baseZone = makeSyntheticZone();
    {
        ZoneSceneOptions o{};
        o.textureBindings = {std::nullopt};
        expectRejected([&] { (void)pp::buildZoneScene(baseZone, o); }, "zone textureBindings length");
    }
    {
        ZoneSceneOptions o{};
        o.visibleFaces = std::vector<std::uint32_t>{999u};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildZoneScene(baseZone, o); }, "zone visibleFaces out of range");
    }
    {
        ZoneMap badZone = baseZone;
        badZone.vertices[0].position.x = nan;
        ZoneSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildZoneScene(badZone, o); }, "corrupted zone vertex position");
    }
    {
        ZoneMap badZone = baseZone;
        badZone.layerAttributes[0].corners[1].v = inf;
        ZoneSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildZoneScene(badZone, o); }, "corrupted zone layer UV");
    }
    {
        ZoneMap badZone = baseZone;
        badZone.triangles[0].vertices[1] = badZone.triangles[0].vertices[0];
        ZoneSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildZoneScene(badZone, o); }, "repeated zone face vertex");
    }
    {
        ZoneMap badZone = baseZone;
        badZone.triangles[0].firstLayer = badZone.layerAttributes.size();
        ZoneSceneOptions o{};
        o.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        expectRejected([&] { (void)pp::buildZoneScene(badZone, o); }, "zone firstLayer out of range");
    }
}

bool hasSsmExtension(const pp::fs::path& path) {
    std::string ext = path.extension().string();
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".ssm";
}

void runModelCorpus(const pp::fs::path& root) {
    std::vector<pp::fs::path> files;
    for (const auto& entry : pp::fs::directory_iterator(root)) {
        if (entry.is_regular_file() && hasSsmExtension(entry.path())) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    require(files.size() == 113u, "expected 113 SSM files in PREY_MODEL_ROOT");

    std::size_t totalFaces = 0u;
    std::size_t totalBatches = 0u;
    for (const auto& file : files) {
        Reader reader(file);
        const Model model(reader);

        ModelSceneOptions opts{};
        opts.frameIndex = 0u;
        opts.missingMaterial = MissingMaterialPolicy::AllowUnbound;
        opts.materialBindings.resize(model.textures.size());
        for (std::size_t m = 0; m < model.textures.size(); ++m) {
            opts.materialBindings[m] = MaterialBinding{
                TextureRef{static_cast<std::uint32_t>(m), true, model.textures[m]},
                DrawState{},
            };
        }

        const auto built = pp::buildModelScene(model, opts);
        require(built.stats.inputFaces == model.faces.size() &&
                built.stats.emittedTriangles == model.faces.size(),
                "model corpus triangle count mismatch");
        std::size_t batchTris = 0u;
        for (const auto& batch : built.batches) {
            pp::validateDrawBatch(batch, batch.texture.bound);
            const std::size_t tris = batch.indices.size() / 3u;
            batchTris += tris;
            for (std::size_t t = 0; t < tris; ++t) {
                const auto& face = model.faces.at(batch.sourceFaceIndices.at(t));
                require(face.group == batch.materialGroup, "model corpus face group mismatch");
                for (unsigned c = 0; c < 3u; ++c) {
                    const std::uint32_t vIdx = batch.indices[3u * t + c];
                    const SceneVertex& v = batch.vertices[vIdx];
                    require(batch.sourceVertexIndices[vIdx] == face.idx[c], "model corpus vertex ID");
                    require(samePointBits(v.position, model.frames[0][face.idx[c]]),
                            "model corpus vertex position");
                    require(sameFloatBits(v.u, face.uv[2u * c]) &&
                            sameFloatBits(v.v, face.uv[2u * c + 1u]),
                            "model corpus UV mismatch");
                }
            }
        }
        require(batchTris == model.faces.size(), "model corpus sum of batch triangles");
        totalFaces += model.faces.size();
        totalBatches += built.batches.size();
    }
    std::cout << "models " << files.size() << " faces " << totalFaces
              << " batches " << totalBatches << '\n';
}

void runZoneCorpus(const pp::fs::path& root) {
    struct Spec {
        const char* file;
        std::size_t expectedFaces;
        std::size_t expectedLayers;
    };
    const std::array<Spec, 3> specs{{
        {"cretaceous13.zon", 43806u, 105657u},
        {"cretaceous24.zon", 43806u, 105657u},
        {"trophy_gallery.ZON", 7789u, 7789u},
    }};

    std::size_t totalCorners = 0u;
    for (const auto& spec : specs) {
        Reader reader(root / spec.file);
        const ZoneMap map(reader);
        require(map.triangles.size() == spec.expectedFaces, "zone corpus face count");

        std::size_t readerLayers = 0u;
        std::size_t readerOutOfUnit = 0u;
        std::size_t readerNonBinaryAlpha = 0u;
        for (std::size_t f = 0; f < map.triangles.size(); ++f) {
            const auto& face = map.triangles[f];
            readerLayers += face.layers.size();
            for (std::size_t l = 0; l < face.layers.size(); ++l) {
                for (std::size_t c = 0; c < 3u; ++c) {
                    const auto lc = map.layerCorner(f, l, c);
                    if (lc.u < 0.f || lc.u > 1.f || lc.v < 0.f || lc.v > 1.f) {
                        ++readerOutOfUnit;
                    }
                    if (lc.alpha != 0u && lc.alpha != 255u) {
                        ++readerNonBinaryAlpha;
                    }
                }
            }
        }
        require(readerLayers == spec.expectedLayers, "zone corpus reader layer count");

        ZoneSceneOptions opts{};
        opts.missingMaterial = MissingMaterialPolicy::Reject;
        opts.textureBindings.resize(map.textures.size());
        for (std::size_t t = 0; t < map.textures.size(); ++t) {
            opts.textureBindings[t] = MaterialBinding{
                TextureRef{static_cast<std::uint32_t>(t), true, map.textures[t]},
                DrawState{},
            };
        }

        const auto built = pp::buildZoneScene(map, opts);
        require(built.stats.inputFaces == spec.expectedFaces, "zone corpus input face count");
        require(built.stats.emittedTriangles == spec.expectedLayers, "zone corpus emitted layer count");
        require(built.stats.outOfUnitUvCorners == readerOutOfUnit, "zone corpus out-of-unit UV count");
        require(built.stats.nonBinaryAlphaCorners == readerNonBinaryAlpha,
                "zone corpus nonbinary alpha count");
        verifyZoneBatchesAgainstReader(map, built, true);

        std::vector<std::size_t> emittedPerFace(map.triangles.size(), 0u);
        for (const auto& batch : built.batches) {
            for (std::uint32_t faceIdx : batch.sourceFaceIndices) {
                ++emittedPerFace[faceIdx];
            }
        }
        for (std::size_t f = 0; f < map.triangles.size(); ++f) {
            require(emittedPerFace[f] == map.triangles[f].layers.size(),
                    "zone corpus per-face layer preservation");
        }
        totalCorners += built.stats.emittedTriangles * 3u;
        std::cout << spec.file << " faces " << built.stats.inputFaces
                  << " layers " << built.stats.emittedTriangles
                  << " batches " << built.batches.size() << '\n';
    }
    require(totalCorners == 657309u, "zone corpus total corner count across 3 maps");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            testModelScene();
            testZoneScene();
            testInvalidInputs();
            return 0;
        }
        require(argc == 3, "expected either no arguments or --models/--zones <dir>");
        const std::string mode = argv[1];
        const pp::fs::path dir(argv[2]);
        if (mode == "--models") {
            runModelCorpus(dir);
            return 0;
        }
        if (mode == "--zones") {
            runZoneCorpus(dir);
            return 0;
        }
        require(false, "unknown scene_tests mode");
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
