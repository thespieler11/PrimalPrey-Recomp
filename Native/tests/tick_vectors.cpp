// Synthetic frame times and linked pp::elapsedTicks results for the offline comparator.
#include "core/geometry.hpp"
#include <array>
#include <cstdint>
#include <fstream>
#include <limits>

namespace {
constexpr std::uint32_t kVersion = 1u;
constexpr std::uint32_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t kMaxI32 =
    static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
constexpr std::uint32_t kHighBit = 0x80000000u;

constexpr std::array<std::uint32_t, 12> kPreviousBases{
    0u,
    1u,
    12345u,
    0x12345678u,
    0x7FFFFF00u,
    kMaxI32,
    kHighBit,
    0x89ABCDEFu,
    kMaxU32 - 1000u,
    kMaxU32 - 999u,
    kMaxU32 - 15u,
    kMaxU32,
};

constexpr std::array<std::uint32_t, 12> kDeltas{
    0u,
    1u,
    16u,
    99u,
    100u,
    999u,
    1000u,
    1001u,
    1002u,
    kMaxI32,
    kHighBit,
    kMaxU32,
};

void writeU32LE(std::ostream& out, std::uint32_t value) {
    const unsigned char bytes[4]{
        static_cast<unsigned char>(value & 0xFFu),
        static_cast<unsigned char>((value >> 8) & 0xFFu),
        static_cast<unsigned char>((value >> 16) & 0xFFu),
        static_cast<unsigned char>((value >> 24) & 0xFFu),
    };
    out.write(reinterpret_cast<const char*>(bytes), 4);
}
} // namespace

int main(int argc, char* argv[]) {
    if (argc > 2) return 1;
    const char* outputPath = (argc == 2) ? argv[1] : "tick-vectors.bin";
    std::ofstream out(outputPath, std::ios::binary);
    if (!out) return 1;

    constexpr std::uint32_t kCount =
        static_cast<std::uint32_t>(kPreviousBases.size() * kDeltas.size());
    out.write("PPT1", 4);
    writeU32LE(out, kVersion);
    writeU32LE(out, kCount);

    for (std::uint32_t previous : kPreviousBases) {
        for (std::uint32_t delta : kDeltas) {
            const std::uint32_t now = previous + delta;
            const std::uint32_t result = pp::elapsedTicks(now, previous);
            writeU32LE(out, now);
            writeU32LE(out, previous);
            writeU32LE(out, result);
        }
    }

    out.close();
    return out ? 0 : 1;
}
