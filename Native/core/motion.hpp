#pragma once
#include "sss.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

namespace pp::sss {
enum class MotionKey {
    walkSpeed, runSpeed, walkTurnRate, runTurnRate, flightHeight, treeColDistance,
    size, weight, footPrintScale, herdRadius
};
using MotionList = std::array<std::int32_t, 8>;
using MotionValue = std::variant<double, MotionList>;

struct MotionRecord {
    MotionKey key;
    MotionValue value;
    std::size_t line;
};
using MotionView = std::vector<MotionRecord>;

// Nonmutating typed view of recognized motion fields on one SSS object.
// Preserves order and duplicates. Malformed recognized values raise an error.
MotionView readMotion(const Object& object);

// Inputs are named by their source in the 1.0.0.1 data path. Their gameplay
// meaning and the valid runtime range of the factor are still open.
float interpolateMotion(const MotionList& values, std::int32_t selector,
                        std::int32_t field1C0, float factor1D4) noexcept;
} // namespace pp::sss
