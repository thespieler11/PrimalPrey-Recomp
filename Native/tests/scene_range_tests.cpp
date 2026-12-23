#include "assets.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using pp::DrawBatch;
using pp::DrawState;
using pp::FogParams;
using pp::MaterialBinding;
using pp::Model;
using pp::ModelSceneOptions;
using pp::Point;
using pp::Reader;
using pp::TextureRef;
using pp::ZoneMap;
using pp::ZoneSceneOptions;
using pp::require;

template <class Action>
void expectRejected(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

std::uint32_t floatBits(float value) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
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

std::vector<char> makeMinimalModelBytes(std::size_t frameGroupBytes) {
    Bytes b;
    b.text("SSMO");
    b.u32(1u);
    // 3 vertices, 1 face, 1 material, 1 frame, 0 clips, 1 group, 0 tags.
    for (unsigned n : {3u, 1u, 1u, 1u, 0u, 1u, 0u}) b.u16(n);

    // 1 triangle in group 0.
    for (unsigned v : {0u, 1u, 2u}) b.u16(v);
    b.zero(2);
    for (float t : {0.f, 0.f, 1.f, 0.f, 0.f, 1.f}) b.real(t);
    b.u16(0u);
    b.zero(2);

    // 1 material.
    b.zero(4);
    b.str("file;mat0.stx");

    // 1 frame with 3 vertices and 1 group byte per group.
    b.zero(8);
    b.str("frame0");
    b.zero(frameGroupBytes);
    const std::array<Point, 3> pts{{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}}};
    for (Point p : pts) {
        b.real(p.x);
        b.real(p.y);
        b.real(p.z);
    }

    // 1 group with 1 skin referencing material 0.
    b.zero(8);
    b.str("body");
    b.u16(1u);
    b.u16(0u);
    b.str("default");
    b.u16(0u);

    return b.bytes;
}

Model makeMinimalModel() {
    Reader reader(makeMinimalModelBytes(1u));
    return Model(reader);
}

ZoneMap makeMinimalZone() {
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
    // Section 15: 1 texture.
    {
        auto s = beginSection(15u);
        b.u16(1u);
        b.str("tex0");
        endSection(s, 2u, 0u);
    }
    // Section 16: 3 vertices.
    {
        auto s = beginSection(16u);
        b.u32(3u);
        const std::array<Point, 3> pts{{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}}};
        for (Point p : pts) {
            b.real(p.x); b.real(p.y); b.real(p.z);
            b.zero(12);
        }
        endSection(s, 0u, 0u);
    }
    // Section 18: 4 cells with face 0 in cell (0, 0).
    {
        auto s = beginSection(18u);
        b.u32(4u);
        b.u16(1u);
        b.u32(0u);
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
    // Section 23: 1 face with 1 layer.
    {
        auto s = beginSection(23u);
        b.u32(1u);
        b.u8(0u);
        b.u8(7u);
        b.u32(3u);
        for (unsigned c = 0u; c < 3u; ++c) {
            b.u32(c);
            b.u8(255u); b.u8(255u); b.u8(255u);
        }
        b.u8(1u);
        b.u16(0u);
        const std::array<float, 3> us{0.f, 1.f, 0.f};
        const std::array<float, 3> vs{0.f, 0.f, 1.f};
        for (unsigned c = 0u; c < 3u; ++c) {
            b.real(us[c]);
            b.real(vs[c]);
            b.u8(255u);
        }
        endSection(s, 2u, 0u);
    }
    b.u8(2u);

    Reader reader(b.bytes);
    return ZoneMap(reader);
}

DrawBatch makeMinimalValidBatch() {
    DrawBatch batch{};
    batch.texture = TextureRef{1u, true, "tex0"};
    batch.vertices = {
        {{0.f, 0.f, 0.f}, 0.f, 0.f, {255u, 255u, 255u}, 255u},
        {{1.f, 0.f, 0.f}, 1.f, 0.f, {255u, 255u, 255u}, 255u},
        {{0.f, 1.f, 0.f}, 0.f, 1.f, {255u, 255u, 255u}, 255u},
    };
    batch.indices = {0u, 1u, 2u};
    return batch;
}

void testDisabledFogIntact() {
    const float maxF = std::numeric_limits<float>::max();
    const float denormMin = std::numeric_limits<float>::denorm_min();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    pp::validateFog(FogParams{});
    pp::validateFog(FogParams{false, 10.f, 10.f, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{false, 20.f, 10.f, {0.5f, 0.5f, 0.5f}});
    pp::validateFog(FogParams{false, 0.f, denormMin, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{false, -maxF, maxF, {1.f, 1.f, 1.f}});

    expectRejected([&] { pp::validateFog(FogParams{false, nan, 1.f, {0.f, 0.f, 0.f}}); },
                   "disabled fog NaN start");
    expectRejected([&] { pp::validateFog(FogParams{false, 0.f, inf, {0.f, 0.f, 0.f}}); },
                   "disabled fog Inf end");
    expectRejected([&] { pp::validateFog(FogParams{false, 0.f, 1.f, {-0.1f, 0.f, 0.f}}); },
                   "disabled fog negative color");
}

void testUsableEnabledFogCases() {
    const float maxF = std::numeric_limits<float>::max();
    const float minNormal = std::numeric_limits<float>::min();
    const float tinyOverflowBoundary = std::ldexp(1.f, -128);
    const float minUsableRange = std::nextafter(tinyOverflowBoundary, 1.f);
    const float maxHalfEndpoint = std::nextafter(std::ldexp(1.f, 127), 0.f);

    require(std::isfinite(minUsableRange) && minUsableRange > 0.f, "minUsableRange finite");
    require(std::isfinite(1.f / minUsableRange) && (1.f / minUsableRange) > 0.f,
            "inverse of minUsableRange must be finite");
    require(std::isfinite(maxHalfEndpoint - (-maxHalfEndpoint)),
            "maxHalfEndpoint span must be finite");
    require(std::isfinite(1.f / (maxHalfEndpoint - (-maxHalfEndpoint))) &&
                (1.f / (maxHalfEndpoint - (-maxHalfEndpoint))) > 0.f,
            "inverse of maxHalfEndpoint span must be finite");

    pp::validateFog(FogParams{true, 0.f, 1.f, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{true, 5.f, 50.f, {0.2f, 0.3f, 0.4f}});
    pp::validateFog(FogParams{true, -100.f, 100.f, {1.f, 1.f, 1.f}});
    pp::validateFog(FogParams{true, 10.f, std::nextafter(10.f, 11.f), {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{true, 0.f, minNormal, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{true, 0.f, minUsableRange, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{true, -maxHalfEndpoint, maxHalfEndpoint, {0.f, 0.f, 0.f}});
    pp::validateFog(FogParams{true, 0.f, maxF, {0.f, 0.f, 0.f}});
}

void testRejectedUnusableFogRanges() {
    const float maxF = std::numeric_limits<float>::max();
    const float denormMin = std::numeric_limits<float>::denorm_min();
    const float tinyOverflowBoundary = std::ldexp(1.f, -128);
    const float halfTinyOverflow = std::ldexp(1.f, -129);
    const float largeOverflowEndpoint = std::ldexp(1.f, 127);

    require(std::isfinite(tinyOverflowBoundary) && tinyOverflowBoundary > 0.f &&
                !std::isfinite(1.f / tinyOverflowBoundary),
            "2^-128 must overflow float inverse");
    require(std::isfinite(largeOverflowEndpoint) &&
                !std::isfinite(largeOverflowEndpoint - (-largeOverflowEndpoint)),
            "[-2^127, 2^127] must overflow float subtraction");

    // Tiny positive finite ranges whose float inverse becomes infinite.
    expectRejected([&] { pp::validateFog(FogParams{true, 0.f, denormMin, {0.f, 0.f, 0.f}}); },
                   "denorm_min fog range");
    expectRejected([&] { pp::validateFog(FogParams{true, 0.f, 1.0e-40f, {0.f, 0.f, 0.f}}); },
                   "1e-40 fog range");
    expectRejected([&] { pp::validateFog(FogParams{true, -1.0e-40f, 1.0e-40f, {0.f, 0.f, 0.f}}); },
                   "symmetric 2e-40 fog range");
    expectRejected([&] { pp::validateFog(FogParams{true, 0.f, tinyOverflowBoundary, {0.f, 0.f, 0.f}}); },
                   "2^-128 fog inverse overflow boundary");
    expectRejected([&] { pp::validateFog(FogParams{true, -halfTinyOverflow, halfTinyOverflow, {0.f, 0.f, 0.f}}); },
                   "symmetric 2^-128 fog inverse overflow");

    // Large finite endpoints whose subtraction overflows to infinity.
    expectRejected([&] { pp::validateFog(FogParams{true, -maxF, maxF, {0.f, 0.f, 0.f}}); },
                   "[-FLT_MAX, FLT_MAX] fog range overflow");
    expectRejected([&] { pp::validateFog(FogParams{true, -2.0e38f, 2.0e38f, {0.f, 0.f, 0.f}}); },
                   "[-2e38, 2e38] fog range overflow");
    expectRejected([&] { pp::validateFog(FogParams{true, -largeOverflowEndpoint, largeOverflowEndpoint, {0.f, 0.f, 0.f}}); },
                   "[-2^127, 2^127] fog subtraction overflow boundary");
    expectRejected([&] { pp::validateFog(FogParams{true, -maxF * 0.75f, maxF * 0.75f, {0.f, 0.f, 0.f}}); },
                   "1.5 * FLT_MAX fog range overflow");

    // Equal and reversed enabled fog remain rejected.
    expectRejected([&] { pp::validateFog(FogParams{true, 10.f, 10.f, {0.f, 0.f, 0.f}}); },
                   "zero fog range");
    expectRejected([&] { pp::validateFog(FogParams{true, 20.f, 10.f, {0.f, 0.f, 0.f}}); },
                   "negative fog range");
}

void testBatchAndBuilderRejection() {
    const float maxF = std::numeric_limits<float>::max();
    const float denormMin = std::numeric_limits<float>::denorm_min();
    const FogParams tinyBad{true, 0.f, denormMin, {0.f, 0.f, 0.f}};
    const FogParams hugeBad{true, -maxF, maxF, {0.f, 0.f, 0.f}};
    const FogParams goodFog{true, 5.f, 50.f, {0.2f, 0.3f, 0.4f}};
    const FogParams disabledExtreme{false, -maxF, maxF, {0.f, 0.f, 0.f}};

    DrawBatch batch = makeMinimalValidBatch();
    batch.fog = goodFog;
    pp::validateDrawBatch(batch, true);
    batch.fog = disabledExtreme;
    pp::validateDrawBatch(batch, true);
    batch.fog = tinyBad;
    expectRejected([&] { pp::validateDrawBatch(batch, true); }, "DrawBatch tiny fog inverse");
    batch.fog = hugeBad;
    expectRejected([&] { pp::validateDrawBatch(batch, true); }, "DrawBatch overflowing fog span");

    expectRejected(
        [] {
            Reader reader(makeMinimalModelBytes(3u));
            (void)Model(reader);
        },
        "malformed SSM frame groupBytes (3 bytes for 1 group)");

    const Model model = makeMinimalModel();
    ModelSceneOptions modelOpts{};
    modelOpts.materialBindings = {MaterialBinding{TextureRef{1u, true, {}}, DrawState{}}};
    modelOpts.fog = goodFog;
    require(pp::buildModelScene(model, modelOpts).batches.size() == 1u, "model valid fog");
    modelOpts.fog = disabledExtreme;
    require(pp::buildModelScene(model, modelOpts).batches.size() == 1u, "model disabled fog");
    modelOpts.fog = tinyBad;
    expectRejected([&] { (void)pp::buildModelScene(model, modelOpts); },
                   "buildModelScene tiny fog inverse");
    modelOpts.fog = hugeBad;
    expectRejected([&] { (void)pp::buildModelScene(model, modelOpts); },
                   "buildModelScene overflowing fog span");

    const ZoneMap zone = makeMinimalZone();
    ZoneSceneOptions zoneOpts{};
    zoneOpts.textureBindings = {MaterialBinding{TextureRef{1u, true, {}}, DrawState{}}};
    zoneOpts.fog = goodFog;
    require(pp::buildZoneScene(zone, zoneOpts).batches.size() == 1u, "zone valid fog");
    zoneOpts.fog = disabledExtreme;
    require(pp::buildZoneScene(zone, zoneOpts).batches.size() == 1u, "zone disabled fog");
    zoneOpts.fog = tinyBad;
    expectRejected([&] { (void)pp::buildZoneScene(zone, zoneOpts); },
                   "buildZoneScene tiny fog inverse");
    zoneOpts.fog = hugeBad;
    expectRejected([&] { (void)pp::buildZoneScene(zone, zoneOpts); },
                   "buildZoneScene overflowing fog span");
}
} // namespace

int main() {
    try {
        testDisabledFogIntact();
        testUsableEnabledFogCases();
        testRejectedUnusableFogRanges();
        testBatchAndBuilderRejection();
        std::cout << "scene_range_synthetic ok\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
