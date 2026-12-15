#include "assets.hpp"
#include "core/geometry.hpp"
#include <iostream>
#include <limits>

namespace {
using pp::Point;
using pp::Reader;
using pp::require;

void expectPoint(Point actual, Point expected) {
    require(actual.x == expected.x && actual.y == expected.y && actual.z == expected.z,
            "unexpected vector result");
}

template <class Action>
void expectInvalid(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("malformed input accepted");
}

// Fixture builder for the little-endian formats, with no installed file dependencies.
struct Bytes {
    std::vector<char> bytes;
    void u16(unsigned v) {
        bytes.push_back(static_cast<char>(v & 255u));
        bytes.push_back(static_cast<char>((v >> 8) & 255u));
    }
    void u32(unsigned v) { u16(v); u16(v >> 16); }
    void real(float v) {
        std::uint32_t bits;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void zero(unsigned n) { bytes.insert(bytes.end(), n, 0); }
    void text(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
};

void testReader() {
    Reader empty(std::vector<char>{});
    require(empty.take(0) != nullptr, "zero length read");
    expectInvalid([&] { empty.word(); });
    empty.pos = 1;
    expectInvalid([&] { empty.take(0); });
    Bytes b;
    b.real(std::numeric_limits<float>::infinity());
    Reader bad(b.bytes);
    expectInvalid([&] { bad.real(); });
    Reader truncated(std::vector<char>{3, 0, 'a'});
    expectInvalid([&] { truncated.str(); });
}

void testMesh() {
    Bytes b;
    b.text("SSMO");
    b.u32(1);
    // Three vertices, one triangle, no materials, one frame, no clips, one group.
    for (unsigned n : {3u, 1u, 0u, 1u, 0u, 1u, 0u}) b.u16(n);
    const auto face = b.bytes.size();
    b.u16(0); b.u16(1); b.u16(2); b.zero(30);
    b.zero(8); b.u16(1); b.text("x"); b.zero(1);
    for (float n : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, -2.f}) b.real(n);
    b.zero(8); b.u16(0); b.u16(0); b.u16(0);

    Reader good(b.bytes);
    const pp::Model model(good);
    require(good.pos == b.bytes.size() && model.faces.size() == 1, "mesh consumption");
    require(model.faces[0].idx[2] == 2 && model.frames.size() == 1, "mesh indices");
    expectPoint(model.frames.at(0).at(2), {0.f, 1.f, -2.f});

    Reader invalid(b.bytes);
    invalid.bytes.at(face) = 3;
    expectInvalid([&] { pp::Model rejected(invalid); });
    Reader extra(b.bytes);
    extra.bytes.push_back('x');
    expectInvalid([&] { pp::Model rejected(extra); });
    // Every strict prefix must fail without reading outside the input.
    for (std::size_t size = 0; size < b.bytes.size(); ++size) {
        Reader prefix(std::vector<char>(b.bytes.begin(), b.bytes.begin() + size));
        expectInvalid([&] { pp::Model rejected(prefix); });
    }
}

void testZoneHeader() {
    Bytes b;
    b.text("SMAP"); b.u16(0x202); b.u32(24); b.u32(8); b.real(0.25f);
    b.zero(26); b.u32(1); b.u16(3); b.u16(2); b.text("keyOK");
    b.zero(10); b.u16(11); b.text("PlayerStart");
    b.real(-1.f); b.real(2.f); b.real(3.5f);
    const auto headerEnd = b.bytes.size();
    b.u32(42);
    Reader input(b.bytes);
    const pp::Zone zone(input);
    require(zone.width == 24 && zone.height == 8 && zone.scale == 0.25f, "zone dimensions");
    require(zone.tags.at(0).first == "key" && zone.tags.at(0).second == "OK", "zone tags");
    expectPoint(zone.start, {-1.f, 2.f, 3.5f});
    require(input.pos == headerEnd && input.dword() == 42, "zone header boundary");
}

void testMath() {
    expectPoint(pp::subtract({2, -5, 8}, {5, 4, 0}), {-3, -9, 8});
    expectPoint(pp::scale({1, -2, 3}, -0.5f), {-0.5f, 1, -1.5f});
    pp::Matrix rows{{{0, 1, 0, 0}, {-2, 0, 0, 0}, {0, 0, 3, 0}, {4, 5, 6, 1}}};
    expectPoint(pp::transformPoint({1, 2, 3}, rows), {0, 6, 15});
    // A left fold gives -1. Pairwise binary32 sums give 0.
    rows[0][0] = 16777216.f;
    rows[1][0] = 1.f;
    rows[2][0] = -16777216.f;
    rows[3][0] = -1.f;
    require(pp::transformPoint({1, 1, 1}, rows).x == 0.f, "transform addition order");
    require(pp::elapsedTicks(7, 7) == 0 && pp::elapsedTicks(1007, 7) == 1000, "elapsed boundary");
    require(pp::elapsedTicks(1008, 7) == 100, "elapsed clamp");
    require(pp::elapsedTicks(2, 0xFFFFFFFEu) == 4, "tick rollover");
}
} // namespace

int main() {
    try {
        testReader();
        testMesh();
        testZoneHeader();
        testMath();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
