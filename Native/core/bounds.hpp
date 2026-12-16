#pragma once
#include "geometry.hpp"
#include <vector>

namespace pp {

// Model-space axis-aligned geometric envelope over all stored vertices
// regardless of group state. Collision behavior is a separate question.
struct Bounds {
    Point min{};
    Point max{};

    bool contains(Point p) const noexcept;
};

struct ModelBounds {
    std::vector<Bounds> frames;
    Bounds overall{};
};

ModelBounds computeModelBounds(const std::vector<std::vector<Point>>& frames);

} // namespace pp
