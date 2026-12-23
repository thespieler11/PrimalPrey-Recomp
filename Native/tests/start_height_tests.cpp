// Synthetic tests and optional fixture generator for pp::applyStartHeight.
#include "core/zone.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
static_assert(sizeof(float) == 4 && sizeof(double) == 8, "expected IEEE-754 float/double sizes");

std::uint32_t f32Bits(float v) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

std::uint64_t f64Bits(double v) noexcept {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

void writeU8(std::ostream& out, std::uint8_t v) {
    out.put(static_cast<char>(v));
}

void writeU32(std::ostream& out, std::uint32_t v) {
    const unsigned char b[4]{
        static_cast<unsigned char>(v & 0xFFu),
        static_cast<unsigned char>((v >> 8) & 0xFFu),
        static_cast<unsigned char>((v >> 16) & 0xFFu),
        static_cast<unsigned char>((v >> 24) & 0xFFu),
    };
    out.write(reinterpret_cast<const char*>(b), 4);
}

void writeU64(std::ostream& out, std::uint64_t v) {
    const unsigned char b[8]{
        static_cast<unsigned char>(v & 0xFFu),
        static_cast<unsigned char>((v >> 8) & 0xFFu),
        static_cast<unsigned char>((v >> 16) & 0xFFu),
        static_cast<unsigned char>((v >> 24) & 0xFFu),
        static_cast<unsigned char>((v >> 32) & 0xFFu),
        static_cast<unsigned char>((v >> 40) & 0xFFu),
        static_cast<unsigned char>((v >> 48) & 0xFFu),
        static_cast<unsigned char>((v >> 56) & 0xFFu),
    };
    out.write(reinterpret_cast<const char*>(b), 8);
}

struct InitCase {
    pp::Point pos;
    std::uint32_t xBits, yBits, zBits;
};

struct PairCase {
    double first, second;
    std::uint32_t firstF32, secondF32;
};

struct FixtureRecord {
    pp::Point init;
    double first, second;
    std::uint32_t flags;
    pp::Point out;
    bool assigned;
};
} // namespace

int main(int argc, char** argv) {
    bool writeVectors = false;
    if (argc == 2 && std::string_view(argv[1]) == "--write-vectors") {
        writeVectors = true;
    } else if (argc != 1) {
        std::cerr << "usage: PreyStartHeightTests [--write-vectors]\n";
        return 1;
    }

    constexpr std::array<std::uint32_t, 2> highMasks{0x00000000u, 0x80010010u};
    constexpr std::array<InitCase, 2> initials{{
        {{123.5f, -0.0f, -0.0f}, 0x42F70000u, 0x80000000u, 0x80000000u},
        {{-0.0f, -37.25f, 456.75f}, 0x80000000u, 0xC2150000u, 0x43E46000u},
    }};
    // Distinct unequal pairs covering signed zero, negatives and half-ULP ties to even.
    constexpr std::array<PairCase, 4> pairs{{
        {-0.0, -12.75, 0x80000000u, 0xC14C0000u},
        {18.125, 0.0, 0x41910000u, 0x00000000u},
        {0x1.000001p0, 0x1.000003p0, 0x3F800000u, 0x3F800002u},
        {-0x1.000001p1, -0x1.000003p1, 0xC0000000u, 0xC0000002u},
    }};

    std::vector<FixtureRecord> records;
    records.reserve(256);
    int failures = 0;
    std::size_t index = 0;

    for (std::uint32_t high : highMasks) {
        for (const auto& init : initials) {
            if (f32Bits(init.pos.x) != init.xBits ||
                f32Bits(init.pos.y) != init.yBits ||
                f32Bits(init.pos.z) != init.zBits) {
                std::cerr << "initial float bit pattern mismatch\n";
                return 1;
            }
            for (const auto& pair : pairs) {
                for (std::uint32_t low = 0; low < 16u; ++low) {
                    const std::uint32_t flags = high | low;
                    const std::uint32_t low2 = low & 3u;
                    const bool expectAssigned = (low2 == 1u || low2 == 2u || low2 == 3u);
                    const std::uint32_t expectYBits =
                        (low2 == 1u || low2 == 3u) ? pair.firstF32 :
                        (low2 == 2u) ? pair.secondF32 : init.yBits;

                    pp::Point actual = init.pos;
                    const bool assigned = pp::applyStartHeight(
                        actual, pp::StartHeightQuery{pair.first, pair.second, flags});

                    if (assigned != expectAssigned ||
                        f32Bits(actual.x) != init.xBits ||
                        f32Bits(actual.y) != expectYBits ||
                        f32Bits(actual.z) != init.zBits) {
                        std::cerr << "case " << index << " flags=0x" << std::hex << flags
                                  << " assigned=" << assigned << " expect=" << expectAssigned
                                  << " y=0x" << f32Bits(actual.y) << " expectY=0x" << expectYBits
                                  << std::dec << "\n";
                        ++failures;
                    }
                    records.push_back({init.pos, pair.first, pair.second, flags, actual, assigned});
                    ++index;
                }
            }
        }
    }

    if (records.size() != 256u || failures != 0) {
        std::cerr << "start_height_synthetic failed: cases=" << records.size()
                  << " failures=" << failures << "\n";
        return 1;
    }

    if (writeVectors) {
        std::ofstream out("start-height-vectors.bin", std::ios::binary);
        if (!out) {
            std::cerr << "failed to open start-height-vectors.bin\n";
            return 1;
        }
        out.write("PPS1", 4);
        for (const auto& rec : records) {
            writeU32(out, f32Bits(rec.init.x));
            writeU32(out, f32Bits(rec.init.y));
            writeU32(out, f32Bits(rec.init.z));
            writeU64(out, f64Bits(rec.first));
            writeU64(out, f64Bits(rec.second));
            writeU32(out, rec.flags);
            writeU32(out, f32Bits(rec.out.x));
            writeU32(out, f32Bits(rec.out.y));
            writeU32(out, f32Bits(rec.out.z));
            writeU8(out, rec.assigned ? 1u : 0u);
        }
        out.close();
        if (!out) {
            std::cerr << "failed writing start-height-vectors.bin\n";
            return 1;
        }
    }
    return 0;
}
