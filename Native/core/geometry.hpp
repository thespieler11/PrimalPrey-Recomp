#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace pp {
struct Point { float x, y, z; };
using Matrix = std::array<std::array<float, 4>, 4>;

Point subtract(Point a, Point b) noexcept;
Point scale(Point v, float factor) noexcept;
Point transformPoint(Point v, const Matrix& rows) noexcept;

// Only the elapsed-time path. Initializing the previous reading belongs to the caller.
constexpr std::uint32_t elapsedTicks(std::uint32_t now, std::uint32_t previous) noexcept {
    const std::uint32_t delta = now - previous;
    return delta > 1000u ? 100u : delta;
}
} // namespace pp
