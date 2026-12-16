#include "core/zone.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Buf {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    }
    void f32(float v) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(const std::string& s) {
        u16(static_cast<std::uint16_t>(s.size()));
        raw(s.data(), s.size());
    }
    void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
        u16(type);
        u32(declared);
        raw(payload);
    }
};

std::vector<char> encodeRecord20(
    std::uint8_t byte00,
    std::uint16_t word01,
    const std::array<std::uint32_t, 3>& dwords03,
    const std::array<std::uint8_t, 3>& bytes0F,
    const std::vector<std::string>& strings,
    const std::array<std::uint32_t, 3>& tailDwords00,
    const std::array<std::uint8_t, 3>& tailBytes0C,
    std::uint32_t tailDword0F) {
    Buf b;
    b.u8(byte00);
    b.u16(word01);
    for (auto v : dwords03) b.u32(v);
    for (auto v : bytes0F) b.u8(v);
    b.u8(static_cast<std::uint8_t>(strings.size()));
    for (const auto& s : strings) b.str(s);
    for (auto v : tailDwords00) b.u32(v);
    for (auto v : tailBytes0C) b.u8(v);
    b.u32(tailDword0F);
    return b.data;
}

std::vector<char> encodeRecord21(
    std::uint32_t dword00,
    const std::string& text,
    const std::array<std::uint32_t, 3>& tailDwords00) {
    Buf b;
    b.u32(dword00);
    b.str(text);
    for (auto v : tailDwords00) b.u32(v);
    return b.data;
}

std::vector<char> buildZone(
    std::uint32_t declared20,
    const std::vector<char>& payload20,
    std::uint32_t declared21,
    const std::vector<char>& payload21) {
    Buf b;
    // Header: SMAP 02 02, 1x1 grid, scale 16.0, zero origin, 14 opaque bytes, 0 tags.
    b.raw("SMAP", 4);
    b.u8(2);
    b.u8(2);
    b.u32(1);
    b.u32(1);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14);
    b.u32(0);

    // Section 5: one PlayerStart actor (declared excludes u32 count).
    Buf s5;
    s5.u32(1);
    s5.str("PlayerStart");
    s5.f32(1.0f);
    s5.f32(1.0f);
    s5.f32(5.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.f32(0.0f);
    s5.zeros(29);
    b.section(5, static_cast<std::uint32_t>(s5.data.size() - 4), s5.data);

    Buf zero4;
    zero4.u32(0);
    Buf zero8;
    zero8.u32(0);
    zero8.u32(0);
    Buf zero2;
    zero2.u16(0);
    Buf s18;
    s18.u32(1);
    s18.u16(0);

    b.section(7, 4, zero4.data);
    b.section(10, 4, zero4.data);
    b.section(12, 8, zero8.data);
    b.section(13, 4, zero4.data);
    b.section(15, 4, zero2.data); // declared exceeds payload by 2
    b.section(16, 4, zero4.data);
    b.section(18, 6, s18.data);
    b.section(20, declared20, payload20);
    b.section(21, declared21, payload21);
    b.section(22, 0, zero4.data); // declares 0, consumes u32(0)
    b.section(23, 4, zero4.data);
    b.u8(2); // trailer
    return b.data;
}

void expectFailure(const std::vector<char>& bytes, const char* label) {
    bool threw = false;
    try {
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        (void)map;
    } catch (const std::runtime_error&) {
        threw = true;
    }
    pp::require(threw, label);
}

void runSynthetic() {
    unsigned layouts = 0;
    unsigned rejects = 0;

    // Layout 1: zero records in both section 20 and section 21.
    {
        const std::vector<char> emptyCount{0};
        const auto bytes = buildZone(1, emptyCount, 1, emptyCount);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.sections.size() == 12, "layout1 section count");
        pp::require(map.sections[8].type == 20 && map.sections[8].declared == 1 &&
                        map.sections[8].end - map.sections[8].offset == 7,
                    "layout1 section 20 span");
        pp::require(map.sections[9].type == 21 && map.sections[9].declared == 1 &&
                        map.sections[9].end - map.sections[9].offset == 7,
                    "layout1 section 21 span");
        pp::require(map.records20.empty() && map.records21.empty(), "layout1 empty records");
        ++layouts;
    }

    // Layout 2: multi-record, multi-string section 20 and multi-record section 21,
    // including empty strings and non-finite 32-bit bit patterns.
    {
        Buf p20;
        p20.u8(2);
        const std::array<std::uint32_t, 3> r20aD03{0xFFFFFFFFu, 0x7FC00001u, 0x00000000u};
        const std::array<std::uint8_t, 3> r20aB0F{0x01u, 0x02u, 0x03u};
        const std::array<std::uint32_t, 3> r20aT00{0x12345678u, 0x80000000u, 0x3F800000u};
        const std::array<std::uint8_t, 3> r20aTB0C{0x0Au, 0x0Bu, 0x0Cu};
        p20.raw(encodeRecord20(0x11u, 0x2233u, r20aD03, r20aB0F, {}, r20aT00, r20aTB0C, 0xCAFEBABEu));

        const std::array<std::uint32_t, 3> r20bD03{1u, 2u, 3u};
        const std::array<std::uint8_t, 3> r20bB0F{0x10u, 0x20u, 0x30u};
        const std::vector<std::string> r20bStrings{"alpha", "", "beta_3"};
        const std::array<std::uint32_t, 3> r20bT00{4u, 5u, 6u};
        const std::array<std::uint8_t, 3> r20bTB0C{0x40u, 0x50u, 0x60u};
        p20.raw(encodeRecord20(0xFEu, 0xABCDu, r20bD03, r20bB0F, r20bStrings, r20bT00, r20bTB0C, 7u));

        Buf p21;
        p21.u8(2);
        const std::array<std::uint32_t, 3> r21aT00{0x7FC00001u, 0x00000001u, 0x80000000u};
        p21.raw(encodeRecord21(0xFFFFFFFFu, "", r21aT00));
        const std::array<std::uint32_t, 3> r21bT00{10u, 20u, 30u};
        p21.raw(encodeRecord21(0x01020304u, "entry_one", r21bT00));

        const auto bytes = buildZone(
            static_cast<std::uint32_t>(p20.data.size()), p20.data,
            static_cast<std::uint32_t>(p21.data.size()), p21.data);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);

        const auto& s20 = map.sections[8];
        const auto& s21 = map.sections[9];
        pp::require(map.records20.size() == 2 && map.records21.size() == 2, "layout2 counts");

        const auto& a20 = map.records20[0];
        const auto& b20 = map.records20[1];
        pp::require(a20.offset == s20.offset + 7 && a20.tailOffset == a20.offset + 19, "layout2 a20 offsets");
        pp::require(a20.byte00 == 0x11u && a20.word01 == 0x2233u && a20.dwords03 == r20aD03 &&
                        a20.bytes0F == r20aB0F && a20.strings.empty() && a20.tailDwords00 == r20aT00 &&
                        a20.tailBytes0C == r20aTB0C && a20.tailDword0F == 0xCAFEBABEu,
                    "layout2 a20 values");
        pp::require(b20.offset == a20.tailOffset + 19 && b20.tailOffset == b20.offset + 19 + 17 &&
                        b20.tailOffset + 19 == s20.end,
                    "layout2 b20 offsets");
        pp::require(b20.byte00 == 0xFEu && b20.word01 == 0xABCDu && b20.dwords03 == r20bD03 &&
                        b20.bytes0F == r20bB0F && b20.strings == r20bStrings && b20.tailDwords00 == r20bT00 &&
                        b20.tailBytes0C == r20bTB0C && b20.tailDword0F == 7u,
                    "layout2 b20 values");

        const auto& a21 = map.records21[0];
        const auto& b21 = map.records21[1];
        pp::require(a21.offset == s21.offset + 7 && a21.tailOffset == a21.offset + 6, "layout2 a21 offsets");
        pp::require(a21.dword00 == 0xFFFFFFFFu && a21.text.empty() && a21.tailDwords00 == r21aT00,
                    "layout2 a21 values");
        pp::require(b21.offset == a21.tailOffset + 12 && b21.tailOffset == b21.offset + 15 &&
                        b21.tailOffset + 12 == s21.end,
                    "layout2 b21 offsets");
        pp::require(b21.dword00 == 0x01020304u && b21.text == "entry_one" && b21.tailDwords00 == r21bT00,
                    "layout2 b21 values");
        ++layouts;
    }

    // Layout 3: 1 record in section 20 with 1 string, 0 records in section 21.
    {
        Buf p20;
        p20.u8(1);
        p20.raw(encodeRecord20(1u, 2u, {3u, 4u, 5u}, {6u, 7u, 8u}, {"item"}, {9u, 10u, 11u}, {12u, 13u, 14u}, 15u));
        const std::vector<char> p21{0};
        const auto bytes = buildZone(static_cast<std::uint32_t>(p20.data.size()), p20.data, 1, p21);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.records20.size() == 1 && map.records20[0].strings.size() == 1 &&
                        map.records20[0].strings[0] == "item" && map.records21.empty(),
                    "layout3 decode");
        ++layouts;
    }

    // Layout 4: 0 records in section 20, 1 record in section 21.
    {
        const std::vector<char> p20{0};
        Buf p21;
        p21.u8(1);
        p21.raw(encodeRecord21(42u, "solo", {100u, 200u, 300u}));
        const auto bytes = buildZone(1, p20, static_cast<std::uint32_t>(p21.data.size()), p21.data);
        pp::Reader reader(bytes);
        const pp::ZoneMap map(reader);
        pp::require(map.records20.empty() && map.records21.size() == 1 &&
                        map.records21[0].dword00 == 42u && map.records21[0].text == "solo",
                    "layout4 decode");
        ++layouts;
    }

    const std::vector<char> validEmpty{0};
    Buf validOne20;
    validOne20.u8(1);
    validOne20.raw(encodeRecord20(1u, 2u, {3u, 4u, 5u}, {6u, 7u, 8u}, {"ab"}, {9u, 10u, 11u}, {12u, 13u, 14u}, 15u));
    Buf validOne21;
    validOne21.u8(1);
    validOne21.raw(encodeRecord21(1u, "xy", {2u, 3u, 4u}));

    // Section 20 negative cases.
    // 1. Declared 0 (missing mandatory u8 count).
    expectFailure(buildZone(0, {}, 1, validEmpty), "s20 declared 0");
    ++rejects;

    // 2. Declared exceeds remaining file bytes.
    {
        auto bytes = buildZone(500, validOne20.data, 1, validEmpty);
        expectFailure(bytes, "s20 declared past EOF");
        ++rejects;
    }

    // 3. Declared shorter than record while subsequent sections remain in file.
    {
        auto bytes = buildZone(20, validOne20.data, 1, validEmpty);
        expectFailure(bytes, "s20 bounded by declared length");
        ++rejects;
    }

    // 4. Truncated inside 19-byte prefix.
    {
        std::vector<char> trunc(validOne20.data.begin(), validOne20.data.begin() + 11);
        expectFailure(buildZone(static_cast<std::uint32_t>(trunc.size()), trunc, 1, validEmpty),
                      "s20 truncated prefix");
        ++rejects;
    }

    // 5. Truncated before string length when stringCount == 1.
    {
        std::vector<char> trunc(validOne20.data.begin(), validOne20.data.begin() + 20);
        expectFailure(buildZone(static_cast<std::uint32_t>(trunc.size()), trunc, 1, validEmpty),
                      "s20 truncated before string length");
        ++rejects;
    }

    // 6. String length exceeds remaining declared bytes before mandatory 19-byte tail.
    {
        auto bad = validOne20.data;
        // Offset 0 = count, 1..19 = prefix (19 bytes), 20..21 = u16 string len.
        bad[20] = 20;
        bad[21] = 0;
        expectFailure(buildZone(static_cast<std::uint32_t>(bad.size()), bad, 1, validEmpty),
                      "s20 string length overrun");
        ++rejects;
    }

    // 7. Truncated inside 19-byte tail (missing final byte).
    {
        std::vector<char> trunc(validOne20.data.begin(), validOne20.data.end() - 1);
        expectFailure(buildZone(static_cast<std::uint32_t>(trunc.size()), trunc, 1, validEmpty),
                      "s20 truncated tail");
        ++rejects;
    }

    // 8. Trailing unconsumed byte when count == 0.
    {
        const std::vector<char> extra{0, 0};
        expectFailure(buildZone(2, extra, 1, validEmpty), "s20 trailing byte with count 0");
        ++rejects;
    }

    // 9. Trailing unconsumed byte after valid record.
    {
        auto extra = validOne20.data;
        extra.push_back(0);
        expectFailure(buildZone(static_cast<std::uint32_t>(extra.size()), extra, 1, validEmpty),
                      "s20 trailing byte after record");
        ++rejects;
    }

    // 10. Malformed embedded NUL byte inside string.
    {
        Buf bad;
        bad.u8(1);
        std::string withNul("a\0b", 3);
        bad.raw(encodeRecord20(0u, 0u, {0u, 0u, 0u}, {0u, 0u, 0u}, {withNul}, {0u, 0u, 0u}, {0u, 0u, 0u}, 0u));
        expectFailure(buildZone(static_cast<std::uint32_t>(bad.data.size()), bad.data, 1, validEmpty),
                      "s20 embedded NUL string");
        ++rejects;
    }

    // 11. Record count exceeds available bytes inside declared length.
    {
        auto bad = validOne20.data;
        bad[0] = 2;
        expectFailure(buildZone(static_cast<std::uint32_t>(bad.size()), bad, 1, validEmpty),
                      "s20 count exceeds declared length");
        ++rejects;
    }

    // Section 21 negative cases.
    // 1. Declared 0 (missing mandatory u8 count).
    expectFailure(buildZone(1, validEmpty, 0, {}), "s21 declared 0");
    ++rejects;

    // 2. Declared exceeds remaining file bytes.
    expectFailure(buildZone(1, validEmpty, 500, validOne21.data), "s21 declared past EOF");
    ++rejects;

    // 3. Declared shorter than record while subsequent sections remain in file.
    expectFailure(buildZone(1, validEmpty, 10, validOne21.data), "s21 bounded by declared length");
    ++rejects;

    // 4. Truncated inside 4-byte prefix.
    {
        std::vector<char> trunc(validOne21.data.begin(), validOne21.data.begin() + 3);
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(trunc.size()), trunc),
                      "s21 truncated prefix");
        ++rejects;
    }

    // 5. String length exceeds remaining declared bytes before 12-byte tail.
    {
        auto bad = validOne21.data;
        // Offset 0 = count, 1..4 = dword00, 5..6 = u16 len.
        bad[5] = 20;
        bad[6] = 0;
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(bad.size()), bad),
                      "s21 string length overrun");
        ++rejects;
    }

    // 6. Truncated inside 12-byte tail.
    {
        std::vector<char> trunc(validOne21.data.begin(), validOne21.data.end() - 1);
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(trunc.size()), trunc),
                      "s21 truncated tail");
        ++rejects;
    }

    // 7. Trailing unconsumed byte when count == 0.
    {
        const std::vector<char> extra{0, 0};
        expectFailure(buildZone(1, validEmpty, 2, extra), "s21 trailing byte with count 0");
        ++rejects;
    }

    // 8. Trailing unconsumed byte after valid record.
    {
        auto extra = validOne21.data;
        extra.push_back(0);
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(extra.size()), extra),
                      "s21 trailing byte after record");
        ++rejects;
    }

    // 9. Malformed embedded NUL byte inside text.
    {
        Buf bad;
        bad.u8(1);
        std::string withNul("x\0y", 3);
        bad.raw(encodeRecord21(0u, withNul, {0u, 0u, 0u}));
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(bad.data.size()), bad.data),
                      "s21 embedded NUL string");
        ++rejects;
    }

    // 10. Record count exceeds available bytes inside declared length.
    {
        auto bad = validOne21.data;
        bad[0] = 2;
        expectFailure(buildZone(1, validEmpty, static_cast<std::uint32_t>(bad.size()), bad),
                      "s21 count exceeds declared length");
        ++rejects;
    }

    std::cout << "zone_extra_synthetic layouts=" << layouts << " rejects=" << rejects << '\n';
}

void checkCorpusFile(const pp::fs::path& path, unsigned expectedS20Bytes, unsigned expectedS21Bytes) {
    pp::Reader reader(path);
    const pp::ZoneMap map(reader);
    pp::require(map.sections.size() == 12, "corpus section count");
    const auto& s20 = map.sections[8];
    const auto& s21 = map.sections[9];
    pp::require(s20.type == 20 && s20.declared == expectedS20Bytes &&
                    s20.end - s20.offset == 6u + expectedS20Bytes,
                "corpus section 20 span");
    pp::require(s21.type == 21 && s21.declared == expectedS21Bytes &&
                    s21.end - s21.offset == 6u + expectedS21Bytes,
                "corpus section 21 span");

    pp::require(!map.records20.empty() && map.records20.size() <= 255, "corpus section 20 count");
    std::size_t consumed20 = 1;
    std::size_t totalStrings20 = 0;
    std::size_t totalStringBytes20 = 0;
    for (const auto& rec : map.records20) {
        pp::require(rec.offset == s20.offset + 6 + consumed20, "corpus section 20 record offset");
        std::size_t strSectionBytes = 0;
        for (const auto& s : rec.strings) {
            pp::require(s.find('\0') == std::string::npos, "corpus section 20 string NUL");
            strSectionBytes += 2 + s.size();
            totalStringBytes20 += s.size();
        }
        totalStrings20 += rec.strings.size();
        pp::require(rec.tailOffset == rec.offset + 19 + strSectionBytes, "corpus section 20 tail offset");
        consumed20 += 19 + strSectionBytes + 19;
    }
    pp::require(consumed20 == expectedS20Bytes, "corpus section 20 exact consumption");

    if (expectedS21Bytes == 1u) {
        pp::require(map.records21.empty(), "corpus section 21 expected empty");
    } else {
        pp::require(!map.records21.empty() && map.records21.size() <= 255, "corpus section 21 count");
    }
    std::size_t consumed21 = 1;
    std::size_t totalStringBytes21 = 0;
    for (const auto& rec : map.records21) {
        pp::require(rec.offset == s21.offset + 6 + consumed21, "corpus section 21 record offset");
        pp::require(rec.text.find('\0') == std::string::npos, "corpus section 21 string NUL");
        pp::require(rec.tailOffset == rec.offset + 4 + 2 + rec.text.size(), "corpus section 21 tail offset");
        totalStringBytes21 += rec.text.size();
        consumed21 += 4 + 2 + rec.text.size() + 12;
    }
    pp::require(consumed21 == expectedS21Bytes, "corpus section 21 exact consumption");

    std::cout << path.filename().string()
              << " s20_bytes=" << s20.declared
              << " s20_records=" << map.records20.size()
              << " s20_strings=" << totalStrings20
              << " s20_string_bytes=" << totalStringBytes20
              << " s21_bytes=" << s21.declared
              << " s21_records=" << map.records21.size()
              << " s21_string_bytes=" << totalStringBytes21
              << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            runSynthetic();
            return 0;
        }
        pp::require(argc == 2, "expected no arguments for synthetic or a private ZON directory");
        const pp::fs::path dir(argv[1]);
        checkCorpusFile(dir / "cretaceous13.zon", 573u, 98u);
        checkCorpusFile(dir / "cretaceous24.zon", 573u, 1u);
        checkCorpusFile(dir / "trophy_gallery.ZON", 573u, 1u);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
