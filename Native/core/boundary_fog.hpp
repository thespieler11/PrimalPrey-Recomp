#pragma once

#include "core/scene.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pp {

// 2D horizontal ground-plane coordinate. Callers map their world horizontal axes consistently.
struct BoundaryPoint2D {
    float x = 0.f;
    float y = 0.f;
};

enum class BoundaryRegion : std::uint8_t {
    Exterior = 0,
    Boundary = 1,
    Interior = 2,
};

struct BoundaryFogRange {
    float fogStart = 0.f;
    float fogEnd = 0.f;
    float farClip = 0.f;
};

enum class BoundaryFarClipConstraint : std::uint8_t {
    AtLeastFogEnd = 0,         // Default: requires farClip >= fogEnd (preserves existing invariants)
    AllowStockBelowFogEnd = 1, // Explicit stock 1.0.0.1 case (e.g. UI HIGH far 79.1875 < day fogEnd 125.0): requires finite farClip > 0 without clamping up to fogEnd
};

struct BoundaryViewFogConfig {
    BoundaryFogRange original{};
    BoundaryFogRange custom{};
    std::array<float, 3> color{0.f, 0.f, 0.f};
    float blendWidth = 0.f;
    BoundaryFarClipConstraint farClipConstraint = BoundaryFarClipConstraint::AtLeastFogEnd;
};

struct BoundaryDistanceSample {
    BoundaryRegion region = BoundaryRegion::Exterior;
    float signedDistance = 0.f;
    float boundaryDistance = 0.f;
};

struct BoundaryViewFogResult {
    BoundaryRegion region = BoundaryRegion::Exterior;
    float signedDistance = 0.f;
    float boundaryDistance = 0.f;
    // Informational float32 blend weight; near blendWidth this may round to 1.f while fog
    // components and farClip still retain a complementary contribution from original.
    // Callers should use the resolved fog and farClip ranges directly.
    float blendFactor = 0.f;
    FogParams fog{};
    float farClip = 0.f;
};

struct BoundaryWallSample {
    BoundaryRegion region = BoundaryRegion::Exterior;
    float signedDistance = 0.f;
    float boundaryDistance = 0.f;
    float opacity = 1.f;
};

struct BoundaryWallCamera {
    BoundaryPoint2D eye{};
    BoundaryPoint2D outward{};
};

namespace detail {
namespace boundary_fog {

template <typename T>
constexpr T minVal(T a, T b) noexcept {
    return (b < a) ? b : a;
}

template <typename T>
constexpr T maxVal(T a, T b) noexcept {
    return (a < b) ? b : a;
}

template <typename T>
constexpr T clampVal(T value, T lo, T hi) noexcept {
    return (value < lo) ? lo : ((hi < value) ? hi : value);
}

// Knuth's exact error-free two-sum: x + y == a + b mathematically with |y| <= 0.5 * ULP(x).
inline void twoSum(double a, double b, double& x, double& y) noexcept {
    x = a + b;
    const double bVirt = x - a;
    const double aVirt = x - bVirt;
    const double bRound = b - bVirt;
    const double aRound = a - aVirt;
    y = aRound + bRound;
}

// Veltkamp splitting for IEEE-754 binary64 (53-bit significand -> 26-bit hi + 26-bit lo).
inline void splitDouble(double a, double& hi, double& lo) noexcept {
    constexpr double kSplitter = 134217729.0; // 2^27 + 1
    const double c = kSplitter * a;
    const double abig = c - a;
    hi = c - abig;
    lo = a - hi;
}

// Dekker's exact error-free two-product: x + y == a * b mathematically.
// Overflow- and underflow-free for all finite float32 differences promoted to double.
inline void twoProd(double a, double b, double& x, double& y) noexcept {
    x = a * b;
    double ahi = 0.0;
    double alo = 0.0;
    double bhi = 0.0;
    double blo = 0.0;
    splitDouble(a, ahi, alo);
    splitDouble(b, bhi, blo);
    const double err1 = x - (ahi * bhi);
    const double err2 = err1 - (alo * bhi);
    const double err3 = err2 - (ahi * blo);
    y = (alo * blo) - err3;
}

// Shewchuk Grow-Expansion: adds scalar b to non-overlapping expansion e[0..elen-1],
// dropping exact zeros. Output remains non-overlapping in increasing magnitude order.
inline int growExpansion(double* e, int elen, double b) noexcept {
    if (b == 0.0) {
        return elen;
    }
    double q = b;
    int out = 0;
    for (int i = 0; i < elen; ++i) {
        double qNew = 0.0;
        double h = 0.0;
        twoSum(q, e[i], qNew, h);
        q = qNew;
        if (h != 0.0) {
            e[out++] = h;
        }
    }
    if (q != 0.0) {
        e[out++] = q;
    }
    return out;
}

inline void growExpansionVec(std::vector<double>& e, double b) {
    if (b == 0.0) {
        return;
    }
    double q = b;
    std::size_t out = 0;
    for (std::size_t i = 0; i < e.size(); ++i) {
        double qNew = 0.0;
        double h = 0.0;
        twoSum(q, e[i], qNew, h);
        q = qNew;
        if (h != 0.0) {
            e[out++] = h;
        }
    }
    e.resize(out);
    if (q != 0.0) {
        e.push_back(q);
    }
}

// Two-pass Shewchuk compression into a strongly non-overlapping expansion with zero elimination.
inline int compressExpansion(double* e, int elen) noexcept {
    if (elen <= 1) {
        return (elen == 1 && e[0] != 0.0) ? 1 : 0;
    }
    int bottom = elen - 1;
    double q = e[bottom];
    for (int i = elen - 2; i >= 0; --i) {
        double qNew = 0.0;
        double qSmall = 0.0;
        twoSum(q, e[i], qNew, qSmall);
        if (qSmall != 0.0) {
            e[bottom--] = qNew;
            q = qSmall;
        } else {
            q = qNew;
        }
    }
    e[bottom] = q;

    int top = 0;
    for (int i = bottom + 1; i < elen; ++i) {
        double qNew = 0.0;
        double qSmall = 0.0;
        twoSum(e[i], q, qNew, qSmall);
        if (qSmall != 0.0) {
            e[top++] = qSmall;
        }
        q = qNew;
    }
    if (q != 0.0) {
        e[top++] = q;
    }
    return top;
}

inline void compressExpansionVec(std::vector<double>& e) noexcept {
    if (e.empty()) {
        return;
    }
    const int compressedLen = compressExpansion(e.data(), static_cast<int>(e.size()));
    e.resize(static_cast<std::size_t>(compressedLen));
}

inline double estimateCompressedExpansion(const double* e, int elen) noexcept {
    if (elen <= 0) {
        return 0.0;
    }
    double sum = 0.0;
    for (int i = 0; i < elen; ++i) {
        sum += e[i];
    }
    const double lead = e[elen - 1];
    if (sum == 0.0 || (sum > 0.0) != (lead > 0.0)) {
        return lead;
    }
    return sum;
}

// Adds exact product (a0 - a1) * (b0 - b1) into expansion e (up to 8 components added).
inline int addDiffProductToExpansion(double a0, double a1,
                                     double b0, double b1,
                                     double* e, int elen) noexcept {
    double uHi = 0.0;
    double uLo = 0.0;
    double vHi = 0.0;
    double vLo = 0.0;
    twoSum(a0, -a1, uHi, uLo);
    twoSum(b0, -b1, vHi, vLo);

    double pHi = 0.0;
    double pLo = 0.0;
    twoProd(uHi, vHi, pHi, pLo);
    elen = growExpansion(e, elen, pLo);
    elen = growExpansion(e, elen, pHi);

    if (vLo != 0.0) {
        twoProd(uHi, vLo, pHi, pLo);
        elen = growExpansion(e, elen, pLo);
        elen = growExpansion(e, elen, pHi);
    }
    if (uLo != 0.0) {
        twoProd(uLo, vHi, pHi, pLo);
        elen = growExpansion(e, elen, pLo);
        elen = growExpansion(e, elen, pHi);
    }
    if (uLo != 0.0 && vLo != 0.0) {
        twoProd(uLo, vLo, pHi, pLo);
        elen = growExpansion(e, elen, pLo);
        elen = growExpansion(e, elen, pHi);
    }
    return elen;
}

// Exact expansion for orient2d(a, b, c) = (bx - ax)*(cy - ay) - (by - ay)*(cx - ax).
// Requires buffer e of length at least 16.
inline int orient2dExpansion(double ax, double ay,
                             double bx, double by,
                             double cx, double cy,
                             double* e) noexcept {
    int elen = 0;
    elen = addDiffProductToExpansion(bx, ax, cy, ay, e, elen);
    elen = addDiffProductToExpansion(ay, by, cx, ax, e, elen);
    return elen;
}

// Exact sign in {-1, 0, +1} of orient2d(a, b, c) for all finite float coordinates.
inline int orient2dSign(double ax, double ay,
                        double bx, double by,
                        double cx, double cy) noexcept {
    double e[16];
    const int elen = orient2dExpansion(ax, ay, bx, by, cx, cy, e);
    if (elen == 0) {
        return 0;
    }
    return (e[elen - 1] > 0.0) ? 1 : -1;
}

// Exact-sign, compressed binary64 value of orient2d(a, b, c).
inline double orient2d(double ax, double ay,
                       double bx, double by,
                       double cx, double cy) noexcept {
    double e[16];
    int elen = orient2dExpansion(ax, ay, bx, by, cx, cy, e);
    if (elen == 0) {
        return 0.0;
    }
    elen = compressExpansion(e, elen);
    return estimateCompressedExpansion(e, elen);
}

// Exact sign in {-1, 0, +1} of dot(b - a, d - c) for all finite float coordinates.
inline int dot2dSign(double ax, double ay,
                     double bx, double by,
                     double cx, double cy,
                     double dx, double dy) noexcept {
    double e[16];
    int elen = 0;
    elen = addDiffProductToExpansion(bx, ax, dx, cx, e, elen);
    elen = addDiffProductToExpansion(by, ay, dy, cy, e, elen);
    if (elen == 0) {
        return 0;
    }
    return (e[elen - 1] > 0.0) ? 1 : -1;
}

inline bool pointInSegmentBox(double ax, double ay,
                              double bx, double by,
                              double px, double py) noexcept {
    return px >= minVal(ax, bx) && px <= maxVal(ax, bx) &&
           py >= minVal(ay, by) && py <= maxVal(ay, by);
}

inline bool pointOnSegmentExact(double ax, double ay,
                                double bx, double by,
                                double px, double py) noexcept {
    return pointInSegmentBox(ax, ay, bx, by, px, py) &&
           orient2dSign(ax, ay, bx, by, px, py) == 0;
}

inline bool segmentsIntersect(const BoundaryPoint2D& a, const BoundaryPoint2D& b,
                              const BoundaryPoint2D& c, const BoundaryPoint2D& d) noexcept {
    const double ax = static_cast<double>(a.x);
    const double ay = static_cast<double>(a.y);
    const double bx = static_cast<double>(b.x);
    const double by = static_cast<double>(b.y);
    const double cx = static_cast<double>(c.x);
    const double cy = static_cast<double>(c.y);
    const double dx = static_cast<double>(d.x);
    const double dy = static_cast<double>(d.y);

    if (maxVal(ax, bx) < minVal(cx, dx) || maxVal(cx, dx) < minVal(ax, bx) ||
        maxVal(ay, by) < minVal(cy, dy) || maxVal(cy, dy) < minVal(ay, by)) {
        return false;
    }

    const int s1 = orient2dSign(ax, ay, bx, by, cx, cy);
    const int s2 = orient2dSign(ax, ay, bx, by, dx, dy);
    const int s3 = orient2dSign(cx, cy, dx, dy, ax, ay);
    const int s4 = orient2dSign(cx, cy, dx, dy, bx, by);

    const bool straddleAB = (s1 > 0 && s2 < 0) || (s1 < 0 && s2 > 0);
    const bool straddleCD = (s3 > 0 && s4 < 0) || (s3 < 0 && s4 > 0);
    if (straddleAB && straddleCD) {
        return true;
    }

    if (s1 == 0 && pointInSegmentBox(ax, ay, bx, by, cx, cy)) {
        return true;
    }
    if (s2 == 0 && pointInSegmentBox(ax, ay, bx, by, dx, dy)) {
        return true;
    }
    if (s3 == 0 && pointInSegmentBox(cx, cy, dx, dy, ax, ay)) {
        return true;
    }
    if (s4 == 0 && pointInSegmentBox(cx, cy, dx, dy, bx, by)) {
        return true;
    }
    return false;
}

// Accurate, cancellation-free Euclidean distance from point P to closed segment AB.
// Requires finite float32 coordinates promoted to double.
inline double pointToSegmentDistance(double px, double py,
                                     double ax, double ay,
                                     double bx, double by) noexcept {
    // Canonicalize endpoint order so distance is bit-for-bit invariant under edge reversal.
    if (bx < ax || (bx == ax && by < ay)) {
        std::swap(ax, bx);
        std::swap(ay, by);
    }

    if (dot2dSign(ax, ay, bx, by, ax, ay, px, py) <= 0) {
        return std::hypot(px - ax, py - ay);
    }
    if (dot2dSign(ax, ay, bx, by, bx, by, px, py) >= 0) {
        return std::hypot(px - bx, py - by);
    }

    const double area2 = std::abs(orient2d(ax, ay, bx, by, px, py));
    if (area2 == 0.0) {
        return 0.0;
    }
    const double edgeLen = std::hypot(bx - ax, by - ay);
    if (!(edgeLen > 0.0)) {
        return std::hypot(px - ax, py - ay);
    }
    return area2 / edgeLen;
}

// C2 quintic smootherstep on [0, 1] with exact endpoints and zero 1st/2nd derivatives at seams.
inline double smootherstep01(double t) noexcept {
    if (!(t > 0.0)) {
        return 0.0;
    }
    if (t >= 1.0) {
        return 1.0;
    }
    // Use exact symmetry S(t) = 1 - S(1 - t) on (0.5, 1) to avoid polynomial cancellation near t == 1.
    if (t > 0.5) {
        const double u = 1.0 - t;
        const double c = u * u * u * (u * (6.0 * u - 15.0) + 10.0);
        return clampVal(1.0 - c, 0.5, 1.0);
    }
    const double s = t * t * t * (t * (6.0 * t - 15.0) + 10.0);
    return clampVal(s, 0.0, 0.5);
}

inline float blendRangeComponentFromComplement(float atBoundary, float inside, double complement) noexcept {
    if (!(complement > 0.0) || atBoundary == inside) {
        return inside;
    }
    if (complement >= 1.0) {
        return atBoundary;
    }
    const double a = static_cast<double>(atBoundary);
    const double b = static_cast<double>(inside);
    const double blended = (complement <= 0.5)
        ? (b - complement * (b - a))
        : (a + (1.0 - complement) * (b - a));
    const float value = static_cast<float>(blended);
    const float lo = minVal(atBoundary, inside);
    const float hi = maxVal(atBoundary, inside);
    return clampVal(value, lo, hi);
}

inline float blendRangeComponent(float atBoundary, float inside, double weight) noexcept {
    if (!(weight > 0.0) || atBoundary == inside) {
        return atBoundary;
    }
    if (weight >= 1.0) {
        return inside;
    }
    if (weight > 0.5) {
        return blendRangeComponentFromComplement(atBoundary, inside, 1.0 - weight);
    }
    const double a = static_cast<double>(atBoundary);
    const double b = static_cast<double>(inside);
    const double blended = a + weight * (b - a);
    const float value = static_cast<float>(blended);
    const float lo = minVal(atBoundary, inside);
    const float hi = maxVal(atBoundary, inside);
    return clampVal(value, lo, hi);
}

inline bool isValidFogRangePair(float start, float end) noexcept {
    if (!std::isfinite(start) || !std::isfinite(end) || start < 0.f || !(end > start)) {
        return false;
    }
    const float range = end - start;
    if (!std::isfinite(range) || !(range > 0.f)) {
        return false;
    }
    const float invRange = 1.f / range;
    return std::isfinite(invRange) && invRange > 0.f;
}

inline float clampPositiveDistanceToFloat(double distance) noexcept {
    if (!(distance > 0.0)) {
        return 0.f;
    }
    const float asFloat = static_cast<float>(distance);
    if (!std::isfinite(asFloat)) {
        return (std::numeric_limits<float>::max)();
    }
    if (asFloat == 0.f) {
        return (std::numeric_limits<float>::denorm_min)();
    }
    return asFloat;
}

inline float normalizeZeroFloat(float value) noexcept {
    return (value == 0.f) ? 0.f : value;
}

inline void floatBracket(double value, float& lo, float& hi) noexcept {
    const float rounded = static_cast<float>(value);
    lo = rounded;
    hi = rounded;
    if (static_cast<double>(rounded) < value) {
        hi = std::nextafter(rounded, std::numeric_limits<float>::infinity());
    } else if (static_cast<double>(rounded) > value) {
        lo = std::nextafter(rounded, -std::numeric_limits<float>::infinity());
    }
}

// Exact-sign signed area via Shewchuk expansion accumulation of triangulated fan terms.
inline double exactPolygonSignedArea(const std::vector<BoundaryPoint2D>& vertices) {
    const std::size_t n = vertices.size();
    if (n < 3) {
        return 0.0;
    }
    const double ox = static_cast<double>(vertices[0].x);
    const double oy = static_cast<double>(vertices[0].y);
    std::vector<double> twiceArea;
    twiceArea.reserve(16);
    for (std::size_t i = 1; i + 1 < n; ++i) {
        double tri[16];
        const int triLen = orient2dExpansion(
            ox, oy,
            static_cast<double>(vertices[i].x), static_cast<double>(vertices[i].y),
            static_cast<double>(vertices[i + 1].x), static_cast<double>(vertices[i + 1].y),
            tri);
        for (int k = 0; k < triLen; ++k) {
            growExpansionVec(twiceArea, tri[k]);
        }
        if (twiceArea.size() > 32) {
            compressExpansionVec(twiceArea);
        }
    }
    compressExpansionVec(twiceArea);
    if (twiceArea.empty()) {
        return 0.0;
    }
    return 0.5 * estimateCompressedExpansion(twiceArea.data(), static_cast<int>(twiceArea.size()));
}

} // namespace boundary_fog
} // namespace detail

inline void validateBoundaryPoint(BoundaryPoint2D point, const char* label = "boundary point") {
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        throw std::invalid_argument(std::string(label ? label : "boundary point") +
                                    " coordinates must be finite");
    }
}

inline void validateBoundaryFarClipConstraint(BoundaryFarClipConstraint constraint) {
    if (constraint != BoundaryFarClipConstraint::AtLeastFogEnd &&
        constraint != BoundaryFarClipConstraint::AllowStockBelowFogEnd) {
        throw std::invalid_argument("invalid boundary farClip constraint");
    }
}

inline void validateBoundaryFogRange(
    const BoundaryFogRange& range,
    const char* label = "fog range",
    BoundaryFarClipConstraint farClipConstraint = BoundaryFarClipConstraint::AtLeastFogEnd) {
    validateBoundaryFarClipConstraint(farClipConstraint);
    const std::string prefix = label ? std::string(label) : std::string("fog range");
    if (!std::isfinite(range.fogStart) || !std::isfinite(range.fogEnd) || !std::isfinite(range.farClip)) {
        throw std::invalid_argument(prefix + " values must be finite");
    }
    if (range.fogStart < 0.f) {
        throw std::invalid_argument(prefix + " fogStart must be non-negative");
    }
    if (!(range.fogEnd > range.fogStart)) {
        throw std::invalid_argument(prefix + " fogEnd must be greater than fogStart");
    }
    if (!detail::boundary_fog::isValidFogRangePair(range.fogStart, range.fogEnd)) {
        throw std::invalid_argument(prefix + " fog distance range and inverse range must be finite and positive");
    }
    if (farClipConstraint == BoundaryFarClipConstraint::AtLeastFogEnd) {
        if (range.farClip < range.fogEnd) {
            throw std::invalid_argument(prefix + " farClip must be greater than or equal to fogEnd");
        }
    } else if (!(range.farClip > 0.f)) {
        throw std::invalid_argument(prefix + " farClip must be strictly positive");
    }
}

// Mandatory playable wall fog clamp for production configs: preserves farClip verbatim,
// clamps fogEnd to <= farClip so linear fog always reaches 100% opacity by farClip, and
// clamps fogStart below fogEnd only when needed to maintain a valid positive fog span.
// Raw stock ranges remain validated separately via BoundaryFarClipConstraint::AllowStockBelowFogEnd.
inline BoundaryFogRange clampBoundaryFogRange(BoundaryFogRange range) {
    validateBoundaryFogRange(
        range,
        "boundary fog range",
        BoundaryFarClipConstraint::AllowStockBelowFogEnd);

    BoundaryFogRange clamped{};
    clamped.fogStart = detail::boundary_fog::normalizeZeroFloat(range.fogStart);
    clamped.fogEnd = range.fogEnd;
    clamped.farClip = range.farClip;

    if (clamped.fogEnd > clamped.farClip) {
        clamped.fogEnd = clamped.farClip;
        if (!detail::boundary_fog::isValidFogRangePair(clamped.fogStart, clamped.fogEnd)) {
            if (!detail::boundary_fog::isValidFogRangePair(0.f, clamped.fogEnd)) {
                throw std::invalid_argument(
                    "boundary fog range farClip is too small to form a valid fog distance range");
            }
            const double ratio = static_cast<double>(clamped.fogStart) /
                                 static_cast<double>(range.fogEnd);
            float scaledStart = detail::boundary_fog::normalizeZeroFloat(
                static_cast<float>(static_cast<double>(clamped.fogEnd) * ratio));
            if (!std::isfinite(scaledStart) || scaledStart < 0.f || scaledStart >= clamped.fogEnd) {
                scaledStart = std::nextafter(clamped.fogEnd, 0.f);
            }
            if (!detail::boundary_fog::isValidFogRangePair(scaledStart, clamped.fogEnd)) {
                const float minValidSpan = std::nextafter(
                    1.f / (std::numeric_limits<float>::max)(),
                    std::numeric_limits<float>::infinity());
                float candidate = detail::boundary_fog::minVal(
                    std::nextafter(clamped.fogEnd, 0.f),
                    (clamped.fogEnd > minValidSpan)
                        ? detail::boundary_fog::maxVal(0.f, clamped.fogEnd - minValidSpan)
                        : 0.f);
                while (candidate > 0.f &&
                       !detail::boundary_fog::isValidFogRangePair(candidate, clamped.fogEnd)) {
                    candidate = std::nextafter(candidate, 0.f);
                }
                scaledStart = detail::boundary_fog::normalizeZeroFloat(candidate);
            }
            clamped.fogStart = scaledStart;
        }
    }

    validateBoundaryFogRange(
        clamped,
        "clamped boundary fog range",
        BoundaryFarClipConstraint::AtLeastFogEnd);
    return clamped;
}

inline void validateBoundaryFogColor(const std::array<float, 3>& color) {
    for (float channel : color) {
        if (!std::isfinite(channel) || channel < 0.f || channel > 1.f) {
            throw std::invalid_argument("boundary fog color channels must be finite and within [0, 1]");
        }
    }
}

inline void validateBoundaryWidth(float width, const char* label = "width") {
    const std::string prefix = label ? std::string(label) : std::string("width");
    if (!std::isfinite(width) || !(width > 0.f)) {
        throw std::invalid_argument(prefix + " must be finite and strictly positive");
    }
}

inline void validateBoundaryViewFogConfig(const BoundaryViewFogConfig& config) {
    validateBoundaryFarClipConstraint(config.farClipConstraint);
    validateBoundaryFogRange(config.original, "original boundary fog range", config.farClipConstraint);
    validateBoundaryFogRange(config.custom, "custom boundary fog range", config.farClipConstraint);
    validateBoundaryFogColor(config.color);
    validateBoundaryWidth(config.blendWidth, "view blend width");
}

inline double validateBoundaryPolygon(const std::vector<BoundaryPoint2D>& vertices) {
    const std::size_t n = vertices.size();
    if (n < 3) {
        throw std::invalid_argument("zone boundary polygon requires at least 3 vertices");
    }

    for (std::size_t i = 0; i < n; ++i) {
        validateBoundaryPoint(vertices[i], "zone boundary polygon vertex");
    }

    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            if (vertices[i].x == vertices[j].x && vertices[i].y == vertices[j].y) {
                throw std::invalid_argument("zone boundary polygon contains duplicate vertices");
            }
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        const BoundaryPoint2D& a = vertices[i];
        const BoundaryPoint2D& b = vertices[(i + 1 == n) ? 0 : (i + 1)];
        const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
        const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
        const double edgeLen = std::hypot(dx, dy);
        if (!(edgeLen > 0.0) || !std::isfinite(edgeLen) || !std::isfinite(static_cast<float>(edgeLen))) {
            throw std::invalid_argument("zone boundary polygon edge length must be positive and finite");
        }
    }

    // Reject 180-degree collinear fold-backs while permitting forward collinear seam vertices.
    for (std::size_t i = 0; i < n; ++i) {
        const BoundaryPoint2D& a = vertices[i];
        const BoundaryPoint2D& b = vertices[(i + 1) % n];
        const BoundaryPoint2D& c = vertices[(i + 2) % n];
        const int orient = detail::boundary_fog::orient2dSign(
            static_cast<double>(a.x), static_cast<double>(a.y),
            static_cast<double>(b.x), static_cast<double>(b.y),
            static_cast<double>(c.x), static_cast<double>(c.y));
        if (orient == 0) {
            const bool forward = (a.x != b.x)
                ? ((b.x > a.x) == (c.x > b.x))
                : ((b.y > a.y) == (c.y > b.y));
            if (!forward) {
                throw std::invalid_argument("zone boundary polygon contains a folded collinear edge");
            }
        }
    }

    // Reject any self-intersection or touching between non-adjacent edges.
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t iNext = (i + 1 == n) ? 0 : (i + 1);
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j + 1 == n) {
                continue; // adjacent across the closing vertex
            }
            const std::size_t jNext = (j + 1 == n) ? 0 : (j + 1);
            if (detail::boundary_fog::segmentsIntersect(vertices[i], vertices[iNext],
                                                        vertices[j], vertices[jNext])) {
                throw std::invalid_argument("zone boundary polygon must be simple without self-intersections");
            }
        }
    }

    const double area = detail::boundary_fog::exactPolygonSignedArea(vertices);
    if (!std::isfinite(area) || !(std::abs(area) > 0.0)) {
        throw std::invalid_argument("zone boundary polygon must have non-zero finite area");
    }
    return area;
}

class BoundaryZonePolygon {
public:
    explicit BoundaryZonePolygon(std::vector<BoundaryPoint2D> vertices)
        : vertices_(std::move(vertices)) {
        signedArea_ = validateBoundaryPolygon(vertices_);
        minX_ = static_cast<double>(vertices_[0].x);
        maxX_ = minX_;
        minY_ = static_cast<double>(vertices_[0].y);
        maxY_ = minY_;
        for (std::size_t i = 1; i < vertices_.size(); ++i) {
            const double x = static_cast<double>(vertices_[i].x);
            const double y = static_cast<double>(vertices_[i].y);
            minX_ = detail::boundary_fog::minVal(minX_, x);
            maxX_ = detail::boundary_fog::maxVal(maxX_, x);
            minY_ = detail::boundary_fog::minVal(minY_, y);
            maxY_ = detail::boundary_fog::maxVal(maxY_, y);
        }
    }

    const std::vector<BoundaryPoint2D>& vertices() const noexcept {
        return vertices_;
    }

    double signedArea() const noexcept {
        return signedArea_;
    }

    BoundaryDistanceSample measureDistance(BoundaryPoint2D point) const {
        validateBoundaryPoint(point, "query point");

        const double px = static_cast<double>(point.x);
        const double py = static_cast<double>(point.y);
        const std::size_t n = vertices_.size();

        double minDist = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1 == n) ? 0 : (i + 1);
            const double ax = static_cast<double>(vertices_[i].x);
            const double ay = static_cast<double>(vertices_[i].y);
            const double bx = static_cast<double>(vertices_[j].x);
            const double by = static_cast<double>(vertices_[j].y);

            if (detail::boundary_fog::pointOnSegmentExact(ax, ay, bx, by, px, py)) {
                return BoundaryDistanceSample{BoundaryRegion::Boundary, 0.f, 0.f};
            }

            const double dist = detail::boundary_fog::pointToSegmentDistance(px, py, ax, ay, bx, by);
            if (dist < minDist) {
                minDist = dist;
            }
        }

        if (!(minDist > 0.0)) {
            return BoundaryDistanceSample{BoundaryRegion::Boundary, 0.f, 0.f};
        }

        bool inside = false;
        if (px >= minX_ && px <= maxX_ && py >= minY_ && py <= maxY_) {
            std::int64_t winding = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t j = (i + 1 == n) ? 0 : (i + 1);
                const double ax = static_cast<double>(vertices_[i].x);
                const double ay = static_cast<double>(vertices_[i].y);
                const double bx = static_cast<double>(vertices_[j].x);
                const double by = static_cast<double>(vertices_[j].y);
                if (ay <= py) {
                    if (by > py && detail::boundary_fog::orient2dSign(ax, ay, bx, by, px, py) > 0) {
                        ++winding;
                    }
                } else {
                    if (by <= py && detail::boundary_fog::orient2dSign(ax, ay, bx, by, px, py) < 0) {
                        --winding;
                    }
                }
            }
            inside = (winding != 0);
        }

        const float unsignedDist = detail::boundary_fog::clampPositiveDistanceToFloat(minDist);
        if (inside) {
            return BoundaryDistanceSample{BoundaryRegion::Interior, unsignedDist, unsignedDist};
        }
        return BoundaryDistanceSample{BoundaryRegion::Exterior, -unsignedDist, 0.f};
    }

private:
    std::vector<BoundaryPoint2D> vertices_;
    double signedArea_ = 0.0;
    double minX_ = 0.0;
    double maxX_ = 0.0;
    double minY_ = 0.0;
    double maxY_ = 0.0;
};

inline BoundaryDistanceSample evaluateBoundaryDistance(const BoundaryZonePolygon& polygon,
                                                       BoundaryPoint2D point) {
    return polygon.measureDistance(point);
}

inline BoundaryViewFogResult evaluateBoundaryViewFog(const BoundaryZonePolygon& polygon,
                                                     const BoundaryViewFogConfig& config,
                                                     BoundaryPoint2D cameraPoint) {
    validateBoundaryViewFogConfig(config);
    const BoundaryDistanceSample dist = polygon.measureDistance(cameraPoint);

    BoundaryViewFogResult result{};
    result.region = dist.region;
    result.signedDistance = dist.signedDistance;
    result.boundaryDistance = dist.boundaryDistance;
    result.fog.enabled = true;
    result.fog.color = config.color;

    if (dist.boundaryDistance <= 0.f) {
        result.blendFactor = 0.f;
        result.fog.start = config.original.fogStart;
        result.fog.end = config.original.fogEnd;
        result.farClip = config.original.farClip;
        return result;
    }

    if (dist.boundaryDistance >= config.blendWidth) {
        result.blendFactor = 1.f;
        result.fog.start = config.custom.fogStart;
        result.fog.end = config.custom.fogEnd;
        result.farClip = config.custom.farClip;
        return result;
    }

    const double distD = static_cast<double>(dist.boundaryDistance);
    const double widthD = static_cast<double>(config.blendWidth);
    const double remainingD = widthD - distD;
    float fogStart = 0.f;
    float fogEnd = 0.f;
    float farClip = 0.f;
    if (distD <= remainingD) {
        const double t = distD / widthD;
        const double weight = detail::boundary_fog::smootherstep01(t);
        result.blendFactor = detail::boundary_fog::clampVal(static_cast<float>(weight), 0.f, 1.f);
        fogStart = detail::boundary_fog::blendRangeComponent(
            config.original.fogStart, config.custom.fogStart, weight);
        fogEnd = detail::boundary_fog::blendRangeComponent(
            config.original.fogEnd, config.custom.fogEnd, weight);
        farClip = detail::boundary_fog::blendRangeComponent(
            config.original.farClip, config.custom.farClip, weight);
    } else {
        // Exact Sterbenz difference (width - d) and identity 1 - S(t) == S(1 - t) avoid cancellation near d == blendWidth.
        // blendFactor may round to 1.f while complement > 0 still contributes to fog/farClip;
        // callers should rely on the resolved fog and farClip ranges rather than blendFactor.
        const double remaining = remainingD / widthD;
        const double complement = detail::boundary_fog::smootherstep01(remaining);
        result.blendFactor = detail::boundary_fog::clampVal(static_cast<float>(1.0 - complement), 0.f, 1.f);
        fogStart = detail::boundary_fog::blendRangeComponentFromComplement(
            config.original.fogStart, config.custom.fogStart, complement);
        fogEnd = detail::boundary_fog::blendRangeComponentFromComplement(
            config.original.fogEnd, config.custom.fogEnd, complement);
        farClip = detail::boundary_fog::blendRangeComponentFromComplement(
            config.original.farClip, config.custom.farClip, complement);
    }

    if (!detail::boundary_fog::isValidFogRangePair(fogStart, fogEnd)) {
        const float minValidSpan = std::nextafter(
            1.f / (std::numeric_limits<float>::max)(),
            std::numeric_limits<float>::infinity());
        fogEnd = detail::boundary_fog::maxVal(
            std::nextafter(fogStart, std::numeric_limits<float>::infinity()),
            fogStart + minValidSpan);
        while (!detail::boundary_fog::isValidFogRangePair(fogStart, fogEnd) && std::isfinite(fogEnd)) {
            fogEnd = std::nextafter(fogEnd, std::numeric_limits<float>::infinity());
        }
    }
    if (config.farClipConstraint == BoundaryFarClipConstraint::AtLeastFogEnd) {
        if (farClip < fogEnd) {
            farClip = fogEnd;
        }
    } else if (!std::isfinite(farClip) || !(farClip > 0.f)) {
        farClip = detail::boundary_fog::minVal(config.original.farClip, config.custom.farClip);
    }

    result.fog.start = fogStart;
    result.fog.end = fogEnd;
    result.farClip = farClip;
    return result;
}

// Separate mandatory per-world-point wall opacity, structurally independent of custom view settings.
inline BoundaryWallSample evaluateBoundaryWallOpacity(const BoundaryZonePolygon& polygon,
                                                      float wallFadeWidth,
                                                      BoundaryPoint2D worldPoint) {
    validateBoundaryWidth(wallFadeWidth, "wall fade width");
    const BoundaryDistanceSample dist = polygon.measureDistance(worldPoint);

    BoundaryWallSample sample{};
    sample.region = dist.region;
    sample.signedDistance = dist.signedDistance;
    sample.boundaryDistance = dist.boundaryDistance;

    if (dist.boundaryDistance <= 0.f) {
        sample.opacity = 1.f;
        return sample;
    }
    if (dist.boundaryDistance >= wallFadeWidth) {
        sample.opacity = 0.f;
        return sample;
    }

    // Split at midpoint so S is always evaluated on [0, 0.5], avoiding cancellation at both endpoints.
    const double distD = static_cast<double>(dist.boundaryDistance);
    const double widthD = static_cast<double>(wallFadeWidth);
    const double remainingD = widthD - distD;
    const double opacity = (distD <= remainingD)
        ? (1.0 - detail::boundary_fog::smootherstep01(distD / widthD))
        : detail::boundary_fog::smootherstep01(remainingD / widthD);
    sample.opacity = detail::boundary_fog::clampVal(static_cast<float>(opacity), 0.f, 1.f);
    return sample;
}

inline BoundaryWallCamera boundaryWallCamera(const std::vector<BoundaryPoint2D>& polygon,
                                             std::size_t edgeIndex) {
    const BoundaryZonePolygon zone(polygon);
    const std::vector<BoundaryPoint2D>& vertices = zone.vertices();
    const std::size_t n = vertices.size();
    if (edgeIndex >= n) {
        throw std::invalid_argument("boundary edge index is out of range");
    }

    const BoundaryPoint2D& a = vertices[edgeIndex];
    const BoundaryPoint2D& b = vertices[(edgeIndex + 1 == n) ? 0 : (edgeIndex + 1)];
    const double ax = static_cast<double>(a.x);
    const double ay = static_cast<double>(a.y);
    const double bx = static_cast<double>(b.x);
    const double by = static_cast<double>(b.y);
    const double dx = bx - ax;
    const double dy = by - ay;
    const double edgeLen = std::hypot(dx, dy);
    if (!(edgeLen > 0.0) || !std::isfinite(edgeLen)) {
        throw std::invalid_argument("selected boundary edge must be non-degenerate and finite");
    }

    const double midX = 0.5 * (ax + bx);
    const double midY = 0.5 * (ay + by);
    BoundaryPoint2D eye{
        detail::boundary_fog::normalizeZeroFloat(static_cast<float>(midX)),
        detail::boundary_fog::normalizeZeroFloat(static_cast<float>(midY))
    };

    if (!detail::boundary_fog::pointOnSegmentExact(
            ax, ay, bx, by, static_cast<double>(eye.x), static_cast<double>(eye.y))) {
        float loX = 0.f;
        float hiX = 0.f;
        float loY = 0.f;
        float hiY = 0.f;
        detail::boundary_fog::floatBracket(midX, loX, hiX);
        detail::boundary_fog::floatBracket(midY, loY, hiY);
        const float xs[2] = {loX, hiX};
        const float ys[2] = {loY, hiY};

        bool found = false;
        double bestErr = std::numeric_limits<double>::infinity();
        BoundaryPoint2D bestEye{};
        for (int ix = 0; ix < 2; ++ix) {
            if (ix == 1 && xs[1] == xs[0]) {
                continue;
            }
            for (int iy = 0; iy < 2; ++iy) {
                if (iy == 1 && ys[1] == ys[0]) {
                    continue;
                }
                const double cx = static_cast<double>(xs[ix]);
                const double cy = static_cast<double>(ys[iy]);
                if (!detail::boundary_fog::pointOnSegmentExact(ax, ay, bx, by, cx, cy)) {
                    continue;
                }
                const double err = std::hypot(cx - midX, cy - midY);
                if (!found || err < bestErr) {
                    found = true;
                    bestErr = err;
                    bestEye = BoundaryPoint2D{
                        detail::boundary_fog::normalizeZeroFloat(xs[ix]),
                        detail::boundary_fog::normalizeZeroFloat(ys[iy])
                    };
                }
            }
        }
        if (!found) {
            throw std::invalid_argument("boundary edge midpoint is not representable on the boundary");
        }
        eye = bestEye;
    }

    const BoundaryDistanceSample contact = zone.measureDistance(eye);
    if (contact.region != BoundaryRegion::Boundary ||
        contact.signedDistance != 0.f ||
        contact.boundaryDistance != 0.f) {
        throw std::invalid_argument("boundary wall camera eye is not classified as boundary");
    }

    const double signedArea = zone.signedArea();
    if (!std::isfinite(signedArea) || !(std::abs(signedArea) > 0.0)) {
        throw std::invalid_argument("zone boundary polygon must have non-zero finite area");
    }

    const double outwardXD = detail::boundary_fog::clampVal(
        (signedArea > 0.0) ? (dy / edgeLen) : (-dy / edgeLen), -1.0, 1.0);
    const double outwardYD = detail::boundary_fog::clampVal(
        (signedArea > 0.0) ? (-dx / edgeLen) : (dx / edgeLen), -1.0, 1.0);
    const BoundaryPoint2D outward{
        detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outwardXD)),
        detail::boundary_fog::normalizeZeroFloat(static_cast<float>(outwardYD))
    };
    if (!std::isfinite(outward.x) || !std::isfinite(outward.y) ||
        !(std::hypot(static_cast<double>(outward.x), static_cast<double>(outward.y)) > 0.0)) {
        throw std::invalid_argument("boundary wall outward normal must be finite and unit-length");
    }

    return BoundaryWallCamera{eye, outward};
}

inline float evaluateLinearFogOpacity(const FogParams& fog, float viewDistance) {
    if (!std::isfinite(viewDistance) || viewDistance < 0.f) {
        throw std::invalid_argument("view distance must be finite and non-negative");
    }
    validateBoundaryFogColor(fog.color);
    if (!std::isfinite(fog.start) || !std::isfinite(fog.end)) {
        throw std::invalid_argument("fog start and end must be finite");
    }
    if (!fog.enabled) {
        return 0.f;
    }
    if (!detail::boundary_fog::isValidFogRangePair(fog.start, fog.end)) {
        throw std::invalid_argument("enabled fog requires 0 <= start < end with finite positive inverse range");
    }
    if (viewDistance <= fog.start) {
        return 0.f;
    }
    if (viewDistance >= fog.end) {
        return 1.f;
    }
    const double num = static_cast<double>(viewDistance) - static_cast<double>(fog.start);
    const double den = static_cast<double>(fog.end) - static_cast<double>(fog.start);
    return detail::boundary_fog::clampVal(static_cast<float>(num / den), 0.f, 1.f);
}

inline float combineBoundaryFogOpacity(float viewFogOpacity, float wallOpacity) {
    if (!std::isfinite(viewFogOpacity) || viewFogOpacity < 0.f || viewFogOpacity > 1.f) {
        throw std::invalid_argument("view fog opacity must be finite and within [0, 1]");
    }
    if (!std::isfinite(wallOpacity) || wallOpacity < 0.f || wallOpacity > 1.f) {
        throw std::invalid_argument("wall opacity must be finite and within [0, 1]");
    }
    const float combined = detail::boundary_fog::maxVal(viewFogOpacity, wallOpacity);
    return (combined == 0.f) ? 0.f : combined;
}

inline double boundaryProjectionFar(float policyFar, float blendFactor) {
    if (!std::isfinite(policyFar) || !(policyFar > 0.f)) {
        throw std::invalid_argument("boundary projection far clip must be finite and strictly positive");
    }
    if (!std::isfinite(blendFactor) || blendFactor < 0.f || blendFactor > 1.f) {
        throw std::invalid_argument("boundary projection blend factor must be finite and within [0, 1]");
    }

    const double baseFar = static_cast<double>(policyFar);
    const double weight = static_cast<double>(blendFactor);
    if (weight == 0.0) {
        return baseFar;
    }

    const double fullScaledFar = baseFar * 1.05;
    const float nextFloatFar = std::nextafter(policyFar, std::numeric_limits<float>::infinity());
    if (std::isfinite(nextFloatFar) && static_cast<double>(nextFloatFar) > fullScaledFar) {
        const double fullFar = static_cast<double>(nextFloatFar);
        if (weight == 1.0) {
            return fullFar;
        }
        return detail::boundary_fog::clampVal(
            baseFar + weight * (fullFar - baseFar), baseFar, fullFar);
    }

    if (weight == 1.0) {
        return fullScaledFar;
    }
    return detail::boundary_fog::clampVal(
        baseFar * (1.0 + 0.05 * weight), baseFar, fullScaledFar);
}

class BoundaryFogPolicy {
public:
    BoundaryFogPolicy(BoundaryZonePolygon polygon,
                      BoundaryViewFogConfig viewConfig,
                      float wallFadeWidth)
        : polygon_(std::move(polygon)),
          viewConfig_(viewConfig),
          wallFadeWidth_(wallFadeWidth) {
        validateBoundaryViewFogConfig(viewConfig_);
        validateBoundaryWidth(wallFadeWidth_, "wall fade width");
    }

    const BoundaryZonePolygon& polygon() const noexcept {
        return polygon_;
    }

    const BoundaryViewFogConfig& viewConfig() const noexcept {
        return viewConfig_;
    }

    float wallFadeWidth() const noexcept {
        return wallFadeWidth_;
    }

    BoundaryDistanceSample measureDistance(BoundaryPoint2D point) const {
        return polygon_.measureDistance(point);
    }

    BoundaryViewFogResult evaluateViewFog(BoundaryPoint2D cameraPoint) const {
        return evaluateBoundaryViewFog(polygon_, viewConfig_, cameraPoint);
    }

    BoundaryWallSample evaluateWallOpacity(BoundaryPoint2D worldPoint) const {
        return evaluateBoundaryWallOpacity(polygon_, wallFadeWidth_, worldPoint);
    }

    float evaluateCombinedFogOpacity(BoundaryPoint2D cameraPoint,
                                     float viewDistance,
                                     BoundaryPoint2D worldPoint) const {
        const BoundaryViewFogResult view = evaluateViewFog(cameraPoint);
        const float linearFog = evaluateLinearFogOpacity(view.fog, viewDistance);
        const BoundaryWallSample wall = evaluateWallOpacity(worldPoint);
        return combineBoundaryFogOpacity(linearFog, wall.opacity);
    }

private:
    BoundaryZonePolygon polygon_;
    BoundaryViewFogConfig viewConfig_{};
    float wallFadeWidth_ = 0.f;
};

} // namespace pp
