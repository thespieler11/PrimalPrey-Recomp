// Synthetic motion operands and linked PreyCore results for offline parity checks.
#include "core/motion.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>

namespace {
static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4,
              "binary32 float required");

void writeU32(std::ostream& out, std::uint32_t value) {
    const char bytes[4]{
        static_cast<char>(value & 0xFFu),
        static_cast<char>((value >> 8) & 0xFFu),
        static_cast<char>((value >> 16) & 0xFFu),
        static_cast<char>((value >> 24) & 0xFFu),
    };
    out.write(bytes, 4);
}

void writeI32(std::ostream& out, std::int32_t value) {
    writeU32(out, static_cast<std::uint32_t>(value));
}

void writeF32(std::ostream& out, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    writeU32(out, bits);
}
} // namespace

int main(int argc, char**) {
    if (argc != 1) return 2;
    // Written solely to the CTest working directory. No binary image input here.
    std::ofstream out("motion-vectors.bin", std::ios::binary);
    if (!out) return 1;

    const std::array<pp::sss::MotionList, 3> lists{{
        pp::sss::MotionList{1, 5, 20, 12, 30, 42, 47, 67},
        pp::sss::MotionList{100, 25, 0, 0, 90, 15, 64, 64},
        pp::sss::MotionList{0, 13, 37, 11, 250, 75, 1024, 513},
    }};
    const std::array<std::int32_t, 3> selectors{-1, 18, 19};
    const std::array<std::int32_t, 3> fields{-1, 0, 1};
    const std::array<float, 8> factors{
        0.0f, 0.1f, 0.25f, 0.5f, 1.0f, 1.5f, -0.25f, 1.0f / 3.0f,
    };

    const std::uint32_t count = static_cast<std::uint32_t>(
        lists.size() * selectors.size() * fields.size() * factors.size());
    out.write("PPM1", 4);
    writeU32(out, count);

    for (const auto& values : lists) {
        for (const std::int32_t selector : selectors) {
            for (const std::int32_t field1C0 : fields) {
                for (const float factor1D4 : factors) {
                    const float result = pp::sss::interpolateMotion(
                        values, selector, field1C0, factor1D4);
                    for (const std::int32_t value : values) writeI32(out, value);
                    writeI32(out, selector);
                    writeI32(out, field1C0);
                    writeF32(out, factor1D4);
                    writeF32(out, result);
                }
            }
        }
    }

    out.close();
    return out ? 0 : 1;
}
