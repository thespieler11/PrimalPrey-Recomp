#include "geometry.hpp"
#include <limits>

namespace pp {
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559,
              "The original vector helpers require IEEE binary32");

Point subtract(Point a, Point b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Point scale(Point v, float factor) noexcept {
    return {factor * v.x, factor * v.y, factor * v.z};
}

Point transformPoint(Point v, const Matrix& rows) noexcept {
    // Match the pairwise sums at 005BB876, 005BB879 and 005BB87C.
    // In particular, translation is added to Z before the two pairs meet.
    const auto component = [&](std::size_t i) {
        const float xy = rows[0][i] * v.x + rows[1][i] * v.y;
        const float zt = rows[2][i] * v.z + rows[3][i];
        return xy + zt;
    };
    return {component(0), component(1), component(2)};
}
} // namespace pp
