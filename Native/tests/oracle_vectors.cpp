// Synthetic operands and the results of the linked PreyCore, for the offline comparator.
#include "core/geometry.hpp"
#include <array>
#include <fstream>
#include <random>

namespace {
using pp::Matrix;
using pp::Point;

void record(std::ostream& out, Point a, Point b, float factor, const Matrix& rows) {
    const auto write = [&](float n) {
        out.write(reinterpret_cast<const char*>(&n), sizeof n);
    };
    const auto point = [&](Point v) { write(v.x); write(v.y); write(v.z); };
    point(a);
    point(b);
    write(factor);
    for (const auto& row : rows) {
        for (float n : row) write(n);
    }
    point(pp::subtract(a, b));
    point(pp::scale(a, factor));
    point(pp::transformPoint(a, rows));
}
} // namespace

int main() {
    // The CTest setup runs in a private build directory. No executable image input here.
    std::ofstream out("oracle-vectors.bin", std::ios::binary);
    if (!out) return 1;
    out.write("PPV1", 4);
    const Matrix identity{{{1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}}};
    const Matrix affine{{{0,1,0,0}, {-2,0,0,0}, {0,0,3,0}, {4,5,6,1}}};
    const Matrix cancellation{{{16777216,0,0,0}, {1,1,0,0}, {-16777216,0,1,0}, {-1,2,3,1}}};
    record(out, {}, {}, 0, identity);
    record(out, {-0.f, 0.f, -0.f}, {0.f, -0.f, 1.f}, -1.f, identity);
    record(out, {1, 2, 3}, {-2, 4, -0.5f}, 0.125f, affine);
    record(out, {1, 1, 1}, {0.25f, -1.f, 1.f}, -3.5f, cancellation);
    std::mt19937 generator(0x1A2B3C4Du);
    const auto number = [&]() {
        return (static_cast<int>(generator() & 0xffffu) - 32768) * (1.f / 256.f);
    };
    for (int i = 0; i < 64; ++i) {
        const Point a{number(), number(), number()};
        const Point b{number(), number(), number()};
        Matrix rows{};
        for (auto& row : rows) {
            for (auto& v : row) v = number();
        }
        record(out, a, b, number(), rows);
    }
    out.close();
    return out ? 0 : 1;
}
