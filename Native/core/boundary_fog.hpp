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

struct BoundaryViewFogConfig {
    BoundaryFogRange original{};
    BoundaryFogRange custom{};
    std::array<float, 3> color{0.f, 0.f, 0.f};
    float blendWidth = 0.f;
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

inline double orient2d(double ax, double ay,
                       double bx, double by,
                       double cx, double cy) noexcept {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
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
    return orient2d(ax, ay, bx, by, px, py) == 0.0 &&
           pointInSegmentBox(ax, ay, bx, by, px, py);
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

    const double o1 = orient2d(ax, ay, bx, by, cx, cy);
    const double o2 = orient2d(ax, ay, bx, by, dx, dy);
    const double o3 = orient2d(cx, cy, dx, dy, ax, ay);
    const double o4 = orient2d(cx, cy, dx, dy, bx, by);

    const bool straddleAB = (o1 > 0.0 && o2 < 0.0) || (o1 < 0.0 && o2 > 0.0);
    const bool straddleCD = (o3 > 0.0 && o4 < 0.0) || (o3 < 0.0 && o4 > 0.0);
    if (straddleAB && straddleCD) {
        return true;
    }

    if (o1 == 0.0 && pointInSegmentBox(ax, ay, bx, by, cx, cy)) {
        return true;
    }
    if (o2 == 0.0 && pointInSegmentBox(ax, ay, bx, by, dx, dy)) {
        return true;
    }
    if (o3 == 0.0 && pointInSegmentBox(cx, cy, dx, dy, ax, ay)) {
        return true;
    }
    if (o4 == 0.0 && pointInSegmentBox(cx, cy, dx, dy, bx, by)) {
        return true;
    }
    return false;
}

inline double pointToSegmentDistSq(double px, double py,
                                   double ax, double ay,
                                   double bx, double by) noexcept {
    const double abx = bx - ax;
    const double aby = by - ay;
    const double apx = px - ax;
    const double apy = py - ay;
    const double abLenSq = abx * abx + aby * aby;
    if (abLenSq <= 0.0) {
        return apx * apx + apy * apy;
    }
    const double dot = apx * abx + apy * aby;
    if (dot <= 0.0) {
        return apx * apx + apy * apy;
    }
    if (dot >= abLenSq) {
        const double bpx = px - bx;
        const double bpy = py - by;
        return bpx * bpx + bpy * bpy;
    }
    const double t = dot / abLenSq;
    const double cx = ax + t * abx;
    const double cy = ay + t * aby;
    const double dx = px - cx;
    const double dy = py - cy;
    return dx * dx + dy * dy;
}

// C2 quintic smootherstep on [0, 1] with exact endpoints and zero 1st/2nd derivatives at seams.
inline double smootherstep01(double t) noexcept {
    if (t <= 0.0) {
        return 0.0;
    }
    if (t >= 1.0) {
        return 1.0;
    }
    const double s = t * t * t * (t * (6.0 * t - 15.0) + 10.0);
    return clampVal(s, 0.0, 1.0);
}

inline float blendRangeComponent(float atBoundary, float inside, double weight) noexcept {
    if (weight <= 0.0 || atBoundary == inside) {
        return atBoundary;
    }
    if (weight >= 1.0) {
        return inside;
    }
    const double a = static_cast<double>(atBoundary);
    const double b = static_cast<double>(inside);
    const float value = static_cast<float>((1.0 - weight) * a + weight * b);
    const float lo = minVal(atBoundary, inside);
    const float hi = maxVal(atBoundary, inside);
    return clampVal(value, lo, hi);
}

inline float clampFiniteDistanceToFloat(double distance) noexcept {
    if (distance <= 0.0) {
        return 0.f;
    }
    const float asFloat = static_cast<float>(distance);
    if (!std::isfinite(asFloat)) {
        return (std::numeric_limits<float>::max)();
    }
    return asFloat;
}

} // namespace boundary_fog
} // namespace detail

inline void validateBoundaryPoint(BoundaryPoint2D point, const char* label = "boundary point") {
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        throw std::invalid_argument(std::string(label ? label : "boundary point") +
                                    " coordinates must be finite");
    }
}

inline void validateBoundaryFogRange(const BoundaryFogRange& range, const char* label = "fog range") {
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
    if (range.farClip < range.fogEnd) {
        throw std::invalid_argument(prefix + " farClip must be greater than or equal to fogEnd");
    }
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
    validateBoundaryFogRange(config.original, "original boundary fog range");
    validateBoundaryFogRange(config.custom, "custom boundary fog range");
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
        const double lenSq = dx * dx + dy * dy;
        if (!(lenSq > 0.0) || !std::isfinite(lenSq) || !std::isfinite(static_cast<float>(std::sqrt(lenSq)))) {
            throw std::invalid_argument("zone boundary polygon edge length must be positive and finite");
        }
    }

    // Reject 180-degree collinear fold-backs while permitting forward collinear seam vertices.
    for (std::size_t i = 0; i < n; ++i) {
        const BoundaryPoint2D& a = vertices[i];
        const BoundaryPoint2D& b = vertices[(i + 1) % n];
        const BoundaryPoint2D& c = vertices[(i + 2) % n];
        const double ux = static_cast<double>(b.x) - static_cast<double>(a.x);
        const double uy = static_cast<double>(b.y) - static_cast<double>(a.y);
        const double vx = static_cast<double>(c.x) - static_cast<double>(b.x);
        const double vy = static_cast<double>(c.y) - static_cast<double>(b.y);
        const double cross = ux * vy - uy * vx;
        const double dot = ux * vx + uy * vy;
        if (cross == 0.0 && dot <= 0.0) {
            throw std::invalid_argument("zone boundary polygon contains a folded collinear edge");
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

    const double ox = static_cast<double>(vertices[0].x);
    const double oy = static_cast<double>(vertices[0].y);
    double twiceArea = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t j = (i + 1 == n) ? 0 : (i + 1);
        const double x0 = static_cast<double>(vertices[i].x) - ox;
        const double y0 = static_cast<double>(vertices[i].y) - oy;
        const double x1 = static_cast<double>(vertices[j].x) - ox;
        const double y1 = static_cast<double>(vertices[j].y) - oy;
        twiceArea += x0 * y1 - x1 * y0;
    }

    const double area = 0.5 * twiceArea;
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

        double minDistSq = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1 == n) ? 0 : (i + 1);
            const double ax = static_cast<double>(vertices_[i].x);
            const double ay = static_cast<double>(vertices_[i].y);
            const double bx = static_cast<double>(vertices_[j].x);
            const double by = static_cast<double>(vertices_[j].y);

            if (detail::boundary_fog::pointOnSegmentExact(ax, ay, bx, by, px, py)) {
                return BoundaryDistanceSample{BoundaryRegion::Boundary, 0.f, 0.f};
            }

            const double dSq = detail::boundary_fog::pointToSegmentDistSq(px, py, ax, ay, bx, by);
            if (dSq < minDistSq) {
                minDistSq = dSq;
            }
        }

        if (!(minDistSq > 0.0)) {
            return BoundaryDistanceSample{BoundaryRegion::Boundary, 0.f, 0.f};
        }

        bool inside = false;
        if (px >= minX_ && px <= maxX_ && py >= minY_ && py <= maxY_) {
            int winding = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t j = (i + 1 == n) ? 0 : (i + 1);
                const double ax = static_cast<double>(vertices_[i].x);
                const double ay = static_cast<double>(vertices_[i].y);
                const double bx = static_cast<double>(vertices_[j].x);
                const double by = static_cast<double>(vertices_[j].y);
                if (ay <= py) {
                    if (by > py && detail::boundary_fog::orient2d(ax, ay, bx, by, px, py) > 0.0) {
                        ++winding;
                    }
                } else {
                    if (by <= py && detail::boundary_fog::orient2d(ax, ay, bx, by, px, py) < 0.0) {
                        --winding;
                    }
                }
            }
            inside = (winding != 0);
        }

        const float unsignedDist = detail::boundary_fog::clampFiniteDistanceToFloat(std::sqrt(minDistSq));
        if (inside) {
            return BoundaryDistanceSample{BoundaryRegion::Interior, unsignedDist, unsignedDist};
        }
        const float signedExterior = (unsignedDist == 0.f) ? 0.f : -unsignedDist;
        return BoundaryDistanceSample{BoundaryRegion::Exterior, signedExterior, 0.f};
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

    const double t = static_cast<double>(dist.boundaryDistance) / static_cast<double>(config.blendWidth);
    const double weight = detail::boundary_fog::smootherstep01(t);
    result.blendFactor = detail::boundary_fog::clampVal(static_cast<float>(weight), 0.f, 1.f);

    float fogStart = detail::boundary_fog::blendRangeComponent(
        config.original.fogStart, config.custom.fogStart, weight);
    float fogEnd = detail::boundary_fog::blendRangeComponent(
        config.original.fogEnd, config.custom.fogEnd, weight);
    float farClip = detail::boundary_fog::blendRangeComponent(
        config.original.farClip, config.custom.farClip, weight);

    if (!(fogEnd > fogStart)) {
        fogEnd = std::nextafter(fogStart, std::numeric_limits<float>::infinity());
    }
    if (farClip < fogEnd) {
        farClip = fogEnd;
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

    const double t = static_cast<double>(dist.boundaryDistance) / static_cast<double>(wallFadeWidth);
    const double opacity = 1.0 - detail::boundary_fog::smootherstep01(t);
    sample.opacity = detail::boundary_fog::clampVal(static_cast<float>(opacity), 0.f, 1.f);
    return sample;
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
    if (fog.start < 0.f || !(fog.end > fog.start)) {
        throw std::invalid_argument("enabled fog requires 0 <= start < end");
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
    return detail::boundary_fog::maxVal(viewFogOpacity, wallOpacity);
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
