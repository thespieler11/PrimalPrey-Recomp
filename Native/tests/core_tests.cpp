#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/geometry.hpp"
#include "core/zone.hpp"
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

void testZoneMesh() {
    Bytes b;
    b.text("SMAP"); b.u16(0x202); b.u32(2); b.u32(2); b.real(1);
    b.zero(26); b.u32(0);
    const auto section = [&](unsigned tag, unsigned length) { b.u16(tag); b.u32(length); };
    section(5, 66); b.u32(1); b.u16(11); b.text("PlayerStart");
    b.real(1.25f); b.real(0.25f); b.real(4);
    b.real(-5.f); b.real(1.57079632679f); b.real(2.f); b.zero(29);
    section(7, 40); b.u32(1); b.zero(4); b.u16(1); b.text("a"); b.zero(40);
    section(10, 4); b.u32(0);
    section(12, 8); b.u32(0); b.u32(0);
    section(13, 4); b.u32(0);
    section(15, 7); b.u16(1); b.u16(1); b.text("b");
    section(16, 76); b.u32(3);
    for (Point v : {Point{1,2,0}, Point{2,4,0}, Point{1,6,1}}) {
        b.real(v.x); b.real(v.y); b.real(v.z); b.zero(12);
    }
    section(18, 16); b.u32(4);
    b.u16(0); b.u16(0); b.u16(1); // file order (0,0), (0,1), (1,0)
    const auto cellIndex = b.bytes.size();
    b.u32(0); b.u16(0);
    section(20, 1); b.zero(1);
    section(21, 1); b.zero(1);
    section(22, 0); b.u32(0);
    const auto faceLength = b.bytes.size() + 2;
    section(23, 63); b.u32(1); b.u16(7 << 8); b.u32(3);
    const auto vertexIndex = b.bytes.size();
    for (unsigned i = 0; i < 3; ++i) { b.u32(i); b.zero(3); }
    b.bytes.push_back(1);
    const auto layerIndex = b.bytes.size();
    b.u16(0); b.zero(27); b.bytes.push_back(2);
    Reader reader(b.bytes);
    const pp::ZoneMap map(reader);
    const auto start = map.header.terrainStart();
    expectPoint(start, {1.25f, 4.f, 0.25f});
    expectPoint(map.actors.at(0).position, start);
    const auto starts = map.playerStarts();
    require(starts.size() == 1 && starts[0].actorIndex == 0, "zone start list");
    expectPoint(starts[0].position, {1.25f, 0.f, 0.25f});
    expectPoint(starts[0].angles, {0.f, 90.f, 0.f});
    auto additional = map;
    additional.actors.push_back({"playerstart", {}, 0, {}});
    additional.actors.push_back({"TestPlayerStart2", {2.f, 9.f, 5.f}, 0, {1.f, 0.f, -3.f}});
    const auto selected = additional.playerStarts();
    require(selected.size() == 2 && selected[1].actorIndex == 2, "case-sensitive start substring");
    expectPoint(selected[1].position, {2.f, 0.f, 5.f});
    expectPoint(selected[1].angles, {0.f, 0.f, 0.f});
    require(map.sections.size() == 12 && map.cells.at(1).size() == 1 &&
            map.cells.at(2).empty(), "zone file order");
    const auto hits = map.surfaces(start.x, start.z);
    require(hits.size() == 1 && hits[0].code == 7 && hits[0].y == 3.5, "zone surface");
    require(map.surfaces(-1, 0).empty() && map.surfaces(2, 0).empty() &&
            map.surfaces(1.9, 0.9).empty(), "zone bounds or outside triangle");
    for (auto index : {cellIndex, faceLength, vertexIndex, layerIndex, b.bytes.size() - 1}) {
        Reader bad(b.bytes);
        bad.bytes.at(index) ^= 1;
        expectInvalid([&] { pp::ZoneMap rejected(bad); });
    }
    for (const auto& part : map.sections) {
        Reader prefix(std::vector<char>(b.bytes.begin(), b.bytes.begin() + part.end - 1));
        expectInvalid([&] { pp::ZoneMap rejected(prefix); });
    }
}

void testCatalog() {
    Bytes b;
    b.zero(4); b.u32(2); b.zero(1); b.zero(3); b.u16(0); b.u16(2);
    const auto type = [&](unsigned schema, const std::string& name) {
        b.u16(0xffff); b.u16(schema); b.u16(static_cast<unsigned>(name.size())); b.text(name);
    };
    const auto item = [&](unsigned kind) {
        b.u32(0); b.u32(kind); b.zero(3); b.zero(14);
    };
    type(3, "SCatalogItem"); // class 1, object 2
    item(24); b.u32(1); b.u16(1);
    type(1, "STextureData"); // class 3, object 4
    b.zero(1); b.zero(16); b.u32(1); b.zero(22);
    b.u16(1); b.u16(0x8001); // new dependency of class 1, object 5
    item(2); b.u16(0); b.u16(0);
    b.u16(5); // the second root points to the same object
    Reader input(b.bytes);
    const pp::Catalog catalog(input);
    require(catalog.roots.size() == 2 && catalog.records.size() == 3, "catalogue count");
    require(catalog.roots.at(1) == 5 && catalog.records.at(2).dependencies.at(0) == 5,
            "catalogue dependency identity");
    require(catalog.records.at(2).children.at(0) == 4 &&
            catalog.records.at(4).className == "STextureData", "catalogue child");
    const auto last = b.bytes.size() - 2;
    for (char bad : {0, 1, 4, 6}) {
        Reader invalid(b.bytes);
        invalid.bytes[last] = bad; // null, class, wrong instance class, forward reference
        expectInvalid([&] { pp::Catalog rejected(invalid); });
    }
    for (std::size_t n = 0; n < b.bytes.size(); ++n) {
        Reader shortInput(std::vector<char>(b.bytes.begin(), b.bytes.begin() + n));
        expectInvalid([&] { pp::Catalog rejected(shortInput); });
    }
    b.zero(1);
    Reader extra(b.bytes);
    expectInvalid([&] { pp::Catalog rejected(extra); });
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
        testZoneMesh();
        testCatalog();
        testMath();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
