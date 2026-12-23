#include "bounds.hpp"
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace pp {
namespace {

void requireBounds(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

bool isFinitePoint(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

void expand(Bounds& box, Point p) noexcept {
    if (p.x < box.min.x) box.min.x = p.x;
    if (p.y < box.min.y) box.min.y = p.y;
    if (p.z < box.min.z) box.min.z = p.z;
    if (p.x > box.max.x) box.max.x = p.x;
    if (p.y > box.max.y) box.max.y = p.y;
    if (p.z > box.max.z) box.max.z = p.z;
}

} // namespace

bool Bounds::contains(Point p) const noexcept {
    return isFinitePoint(p) && isFinitePoint(min) && isFinitePoint(max) &&
           p.x >= min.x && p.x <= max.x &&
           p.y >= min.y && p.y <= max.y &&
           p.z >= min.z && p.z <= max.z;
}

ModelBounds computeModelBounds(const std::vector<std::vector<Point>>& frames) {
    requireBounds(!frames.empty(), "empty model frames");
    const std::size_t vertexCount = frames[0].size();
    requireBounds(vertexCount > 0, "empty frame");

    ModelBounds result;
    result.frames.reserve(frames.size());

    for (const auto& frame : frames) {
        requireBounds(frame.size() == vertexCount, "mismatched frame vertex count");

        const Point first = frame[0];
        requireBounds(isFinitePoint(first), "non-finite vertex");
        Bounds frameBounds{first, first};

        for (std::size_t vertexIndex = 1; vertexIndex < vertexCount; ++vertexIndex) {
            const Point p = frame[vertexIndex];
            requireBounds(isFinitePoint(p), "non-finite vertex");
            expand(frameBounds, p);
        }

        if (result.frames.empty()) {
            result.overall = frameBounds;
        } else {
            expand(result.overall, frameBounds.min);
            expand(result.overall, frameBounds.max);
        }
        result.frames.push_back(frameBounds);
    }

    return result;
}

} // namespace pp
