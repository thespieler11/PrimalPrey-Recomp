#include "assets.hpp"
#include "core/camera.hpp"
#include "core/geometry.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using pp::CameraBasis;
using pp::CameraConvention;
using pp::CameraMatrices;
using pp::CameraPose;
using pp::ClipPoint;
using pp::Matrix;
using pp::MissingMaterialPolicy;
using pp::Model;
using pp::ModelSceneOptions;
using pp::PerspectiveParams;
using pp::PlayerStartCameraInput;
using pp::Point;
using pp::Reader;
using pp::StartHeightQuery;
using pp::ZoneMap;
using pp::ZoneSceneOptions;
using pp::require;

constexpr double kPi = 3.14159265358979323846;

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec3d toVec3d(Point p) noexcept {
    return Vec3d{static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z)};
}

Vec3d add3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3d sub3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3d mul3(Vec3d v, double s) noexcept {
    return Vec3d{v.x * s, v.y * s, v.z * s};
}

double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

double len3(Vec3d v) noexcept {
    return std::sqrt(dot3(v, v));
}

Vec3d norm3(Vec3d v) noexcept {
    const double l = len3(v);
    return Vec3d{v.x / l, v.y / l, v.z / l};
}

Point toPoint(Vec3d v) noexcept {
    return Point{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

bool nearValue(double actual, double expected, double tol) noexcept {
    return std::isfinite(actual) && std::isfinite(expected) && std::abs(actual - expected) <= tol;
}

bool nearScaled(double actual, double expected, double baseTol) noexcept {
    const double scale = std::max(1.0, std::abs(expected));
    return nearValue(actual, expected, baseTol * scale);
}

void requireNearPoint(Point actual, Vec3d expected, double tol, const char* msg) {
    require(nearValue(actual.x, expected.x, tol) &&
            nearValue(actual.y, expected.y, tol) &&
            nearValue(actual.z, expected.z, tol),
            msg);
}

void requireNearClip(const ClipPoint& actual, double ex, double ey, double ez, double ew,
                     double baseTol, const char* msg) {
    require(nearScaled(actual.x, ex, baseTol) &&
            nearScaled(actual.y, ey, baseTol) &&
            nearScaled(actual.z, ez, baseTol) &&
            nearScaled(actual.w, ew, baseTol),
            msg);
}

std::uint32_t floatBits(float value) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

bool sameMatrixBits(const Matrix& a, const Matrix& b) noexcept {
    for (std::size_t r = 0; r < 4u; ++r) {
        for (std::size_t c = 0; c < 4u; ++c) {
            if (floatBits(a[r][c]) != floatBits(b[r][c])) {
                return false;
            }
        }
    }
    return true;
}

template <class Action>
void expectRejected(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

struct AnalyticCamera {
    Vec3d eye{};
    Vec3d right{};
    Vec3d up{};
    Vec3d forward{};
    double tanHalfFov = 0.0;
    double aspect = 0.0;
    double nearZ = 0.0;
    double farZ = 0.0;
    double xScale = 0.0;
    double yScale = 0.0;
    double q = 0.0;
    double zTrans = 0.0;

    static AnalyticCamera from(const CameraPose& pose, const PerspectiveParams& params) {
        AnalyticCamera a{};
        a.eye = toVec3d(pose.eye);
        a.forward = norm3(toVec3d(pose.lookDirection));
        const Vec3d upHint = norm3(toVec3d(pose.up));
        a.right = norm3(cross3(upHint, a.forward));
        a.up = norm3(cross3(a.forward, a.right));
        a.tanHalfFov = std::tan(0.5 * static_cast<double>(params.verticalFovRadians));
        a.aspect = static_cast<double>(params.aspectRatio);
        a.nearZ = static_cast<double>(params.nearPlane);
        a.farZ = static_cast<double>(params.farPlane);
        a.yScale = 1.0 / a.tanHalfFov;
        a.xScale = a.yScale / a.aspect;
        a.q = a.farZ / (a.farZ - a.nearZ);
        a.zTrans = -a.nearZ * a.q;
        return a;
    }

    Vec3d worldAtView(double vx, double vy, double vz) const noexcept {
        return add3(eye, add3(mul3(right, vx), add3(mul3(up, vy), mul3(forward, vz))));
    }

    std::array<double, 4> expectedClip(Vec3d worldPos) const noexcept {
        const Vec3d rel = sub3(worldPos, eye);
        const double vx = dot3(rel, right);
        const double vy = dot3(rel, up);
        const double vz = dot3(rel, forward);
        return {vx * xScale, vy * yScale, vz * q + zTrans, vz};
    }

    double expectedNdcZ(double vz) const noexcept {
        return (vz * q + zTrans) / vz;
    }
};

struct Bytes {
    std::vector<char> bytes;

    void u8(unsigned v) { bytes.push_back(static_cast<char>(v & 255u)); }
    void u16(unsigned v) {
        u8(v);
        u8(v >> 8);
    }
    void u32(unsigned v) {
        u16(v);
        u16(v >> 16);
    }
    void patchU32(std::size_t at, unsigned v) {
        bytes.at(at + 0) = static_cast<char>(v & 255u);
        bytes.at(at + 1) = static_cast<char>((v >> 8) & 255u);
        bytes.at(at + 2) = static_cast<char>((v >> 16) & 255u);
        bytes.at(at + 3) = static_cast<char>((v >> 24) & 255u);
    }
    void real(float v) { u32(floatBits(v)); }
    void zero(std::size_t n) { bytes.insert(bytes.end(), n, 0); }
    void text(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
    void str(const std::string& s) {
        u16(static_cast<unsigned>(s.size()));
        text(s);
    }
};

std::vector<char> makeSyntheticModelBytesForCamera(std::size_t frameGroupBytes) {
    Bytes b;
    b.text("SSMO");
    b.u32(1u);
    for (unsigned n : {3u, 1u, 1u, 1u, 0u, 1u, 0u}) b.u16(n);

    // 1 triangle face.
    for (unsigned v : {0u, 1u, 2u}) b.u16(v);
    b.zero(2);
    for (float uv : {0.f, 0.f, 1.f, 0.f, 0.f, 1.f}) b.real(uv);
    b.u16(0u);
    b.zero(2);

    // 1 material.
    b.zero(4);
    b.str("file;cam_model.stx");

    // 1 frame with 3 vertices and 1 group byte per group.
    b.zero(8);
    b.str("frame0");
    b.zero(frameGroupBytes);
    const std::array<Point, 3> verts{{
        {0.f, 0.f, 0.f},
        {2.f, 0.f, 0.f},
        {0.f, 3.f, 1.f},
    }};
    for (Point p : verts) {
        b.real(p.x);
        b.real(p.y);
        b.real(p.z);
    }

    // 1 group with 1 skin.
    b.zero(8);
    b.str("body");
    b.u16(1u);
    b.u16(0u);
    b.str("default");
    b.u16(0u);

    return b.bytes;
}

Model makeSyntheticModelForCamera() {
    Reader reader(makeSyntheticModelBytesForCamera(1u));
    return Model(reader);
}

ZoneMap makeSyntheticZoneForCamera() {
    Bytes b;
    b.text("SMAP");
    b.u16(0x202u);
    b.u32(2u);
    b.u32(2u);
    b.real(2.f);
    b.zero(26);
    b.u32(0u);

    auto beginSection = [&](unsigned tag) -> std::pair<std::size_t, std::size_t> {
        b.u16(tag);
        const std::size_t lenPos = b.bytes.size();
        b.u32(0u);
        return {lenPos, b.bytes.size()};
    };
    auto endSection = [&](std::pair<std::size_t, std::size_t> s, unsigned declaredExtra,
                          unsigned measuredExtra) {
        const std::size_t body = b.bytes.size() - s.second;
        b.patchU32(s.first, static_cast<unsigned>(body + declaredExtra - measuredExtra));
    };

    // Section 5: PlayerStart with stored raw Y = 12.5 (file order X, Z, Y) and nonzero angle field.
    {
        auto s = beginSection(5u);
        b.u32(1u);
        b.str("PlayerStart");
        b.real(0.5f);   // X
        b.real(0.5f);   // Z
        b.real(12.5f);  // stored raw Y (above terrain at y = 2.0)
        b.real(0.f);
        b.real(0.5f);   // nonzero parser +14 angle field
        b.real(1.25f);
        b.zero(29);
        endSection(s, 0u, 4u);
    }
    // Sections 7, 10, 12, 13 (empty).
    {
        auto s = beginSection(7u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(10u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(12u);
        b.u32(0u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(13u);
        b.u32(0u);
        endSection(s, 0u, 0u);
    }
    // Section 15: 1 texture.
    {
        auto s = beginSection(15u);
        b.u16(1u);
        b.str("tex0");
        endSection(s, 2u, 0u);
    }
    // Section 16: 3 vertices forming a flat triangle at y = 2.0 covering (0.5, 0.5).
    {
        auto s = beginSection(16u);
        b.u32(3u);
        const std::array<Point, 3> verts{{
            {0.f, 2.f, 0.f},
            {2.f, 2.f, 0.f},
            {0.f, 2.f, 2.f},
        }};
        for (Point p : verts) {
            b.real(p.x);
            b.real(p.y);
            b.real(p.z);
            b.zero(12);
        }
        endSection(s, 0u, 0u);
    }
    // Section 18: 4 cells; face 0 in cell (0, 0).
    {
        auto s = beginSection(18u);
        b.u32(4u);
        b.u16(1u);
        b.u32(0u);
        b.u16(0u);
        b.u16(0u);
        b.u16(0u);
        endSection(s, 0u, 0u);
    }
    // Sections 20, 21, 22.
    {
        auto s = beginSection(20u);
        b.u8(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(21u);
        b.u8(0u);
        endSection(s, 0u, 0u);
    }
    {
        auto s = beginSection(22u);
        b.u32(0u);
        endSection(s, 0u, 4u);
    }
    // Section 23: 1 face with 1 layer.
    {
        auto s = beginSection(23u);
        b.u32(1u);
        b.u8(0u);
        b.u8(7u);
        b.u32(3u);
        for (unsigned c = 0; c < 3u; ++c) {
            b.u32(c);
            b.u8(255u);
            b.u8(255u);
            b.u8(255u);
        }
        b.u8(1u);
        b.u16(0u);
        const std::array<float, 3> us{0.f, 1.f, 0.f};
        const std::array<float, 3> vs{0.f, 0.f, 1.f};
        for (unsigned c = 0; c < 3u; ++c) {
            b.real(us[c]);
            b.real(vs[c]);
            b.u8(255u);
        }
        endSection(s, 2u, 0u);
    }
    b.u8(2u);

    Reader reader(b.bytes);
    return ZoneMap(reader);
}

void verifyBasisOrthonormalLH(const CameraBasis& basis, const AnalyticCamera& ref, const char* msg) {
    const Vec3d r = toVec3d(basis.right);
    const Vec3d u = toVec3d(basis.up);
    const Vec3d f = toVec3d(basis.forward);
    requireNearPoint(basis.right, ref.right, 1e-6, msg);
    requireNearPoint(basis.up, ref.up, 1e-6, msg);
    requireNearPoint(basis.forward, ref.forward, 1e-6, msg);
    require(nearValue(len3(r), 1.0, 1e-6) &&
            nearValue(len3(u), 1.0, 1e-6) &&
            nearValue(len3(f), 1.0, 1e-6), msg);
    require(nearValue(dot3(r, u), 0.0, 1e-6) &&
            nearValue(dot3(r, f), 0.0, 1e-6) &&
            nearValue(dot3(u, f), 0.0, 1e-6), msg);
    // LH determinant check: cross(up, forward) == right and dot(cross(right, up), forward) == +1.
    const Vec3d uxF = cross3(u, f);
    require(nearValue(uxF.x, r.x, 1e-6) &&
            nearValue(uxF.y, r.y, 1e-6) &&
            nearValue(uxF.z, r.z, 1e-6), msg);
    require(nearValue(dot3(cross3(r, u), f), 1.0, 1e-6), msg);
}

void verifyFrustumCase(const CameraPose& pose, const PerspectiveParams& params, const char* label) {
    const AnalyticCamera ref = AnalyticCamera::from(pose, params);
    const CameraMatrices cam = pp::buildCameraMatrices(pose, params);
    require(cam.convention == CameraConvention::D3DLeftHandedZeroToOne, label);
    require(sameMatrixBits(cam.view, pp::makeViewMatrix(pose)), label);
    require(sameMatrixBits(cam.projection, pp::makePerspectiveMatrix(params)), label);
    const CameraBasis standaloneBasis = pp::computeCameraBasis(pose);
    requireNearPoint(cam.basis.right, toVec3d(standaloneBasis.right), 1e-7, label);
    requireNearPoint(cam.basis.up, toVec3d(standaloneBasis.up), 1e-7, label);
    requireNearPoint(cam.basis.forward, toVec3d(standaloneBasis.forward), 1e-7, label);
    verifyBasisOrthonormalLH(cam.basis, ref, label);

    // Check view matrix transforms eye and basis offsets accurately.
    const ClipPoint eyeView = pp::transformToClip(pose.eye, cam.view);
    requireNearClip(eyeView, 0.0, 0.0, 0.0, 1.0, 1e-4, label);
    const ClipPoint rightView = pp::transformToClip(toPoint(ref.worldAtView(1.0, 0.0, 0.0)), cam.view);
    requireNearClip(rightView, 1.0, 0.0, 0.0, 1.0, 1e-4, label);
    const ClipPoint upView = pp::transformToClip(toPoint(ref.worldAtView(0.0, 1.0, 0.0)), cam.view);
    requireNearClip(upView, 0.0, 1.0, 0.0, 1.0, 1e-4, label);
    const ClipPoint fwdView = pp::transformToClip(toPoint(ref.worldAtView(0.0, 0.0, 1.0)), cam.view);
    requireNearClip(fwdView, 0.0, 0.0, 1.0, 1.0, 1e-4, label);

    // Check center, left, right, top, bottom at near, midpoint, and far.
    const double midZ = 0.5 * (ref.nearZ + ref.farZ);
    const std::array<double, 3> depths{ref.nearZ, midZ, ref.farZ};
    const std::array<double, 3> expectedNdcZs{
        0.0,
        ref.farZ / (ref.nearZ + ref.farZ),
        1.0,
    };

    for (std::size_t i = 0; i < depths.size(); ++i) {
        const double d = depths[i];
        const double ez = expectedNdcZs[i];
        const double halfH = d * ref.tanHalfFov;
        const double halfW = halfH * ref.aspect;

        struct Sample {
            double vx;
            double vy;
            double ndcX;
            double ndcY;
        };
        const std::array<Sample, 5> samples{{
            {0.0,    0.0,    0.0,  0.0},
            {-halfW, 0.0,   -1.0,  0.0},
            {halfW,  0.0,    1.0,  0.0},
            {0.0,    halfH,  0.0,  1.0},
            {0.0,   -halfH,  0.0, -1.0},
        }};

        for (const auto& s : samples) {
            const Vec3d worldPt = ref.worldAtView(s.vx, s.vy, d);
            const auto expectedClip = ref.expectedClip(worldPt);
            const ClipPoint clip = pp::transformToClip(toPoint(worldPt), cam.viewProjection);
            requireNearClip(clip, expectedClip[0], expectedClip[1], expectedClip[2], expectedClip[3],
                            1e-3, label);
            const Point ndc = pp::perspectiveDivide(clip);
            requireNearPoint(ndc, Vec3d{s.ndcX, s.ndcY, ez}, 1e-3, label);
        }

        // Slightly inset interior point must lie inside the D3D LH clip volume.
        const double insetZ = (i == 0u) ? (ref.nearZ * 1.02)
                            : (i == 2u) ? (ref.farZ * 0.98)
                                        : midZ;
        const double insetHalfH = insetZ * ref.tanHalfFov * 0.95;
        const double insetHalfW = insetHalfH * ref.aspect;
        const ClipPoint inside = pp::transformToClip(
            toPoint(ref.worldAtView(insetHalfW, -insetHalfH, insetZ)), cam.viewProjection);
        require(pp::isInsideClipVolume(inside), label);
    }

    // Outside-frustum checks: before near, beyond far, past left/right/top/bottom.
    const ClipPoint tooNear = pp::transformToClip(
        toPoint(ref.worldAtView(0.0, 0.0, ref.nearZ * 0.5)), cam.viewProjection);
    require(tooNear.w > 0.f && tooNear.z < 0.f && !pp::isInsideClipVolume(tooNear), label);

    const ClipPoint tooFar = pp::transformToClip(
        toPoint(ref.worldAtView(0.0, 0.0, ref.farZ * 1.25)), cam.viewProjection);
    require(tooFar.w > 0.f && tooFar.z > tooFar.w && !pp::isInsideClipVolume(tooFar), label);

    const double midHalfH = midZ * ref.tanHalfFov;
    const double midHalfW = midHalfH * ref.aspect;
    const ClipPoint pastRight = pp::transformToClip(
        toPoint(ref.worldAtView(midHalfW * 1.05, 0.0, midZ)), cam.viewProjection);
    require(pastRight.w > 0.f && pastRight.x > pastRight.w && !pp::isInsideClipVolume(pastRight), label);
    const ClipPoint pastTop = pp::transformToClip(
        toPoint(ref.worldAtView(0.0, midHalfH * 1.05, midZ)), cam.viewProjection);
    require(pastTop.w > 0.f && pastTop.y > pastTop.w && !pp::isInsideClipVolume(pastTop), label);

    // Behind-camera point retains signed negative W and rejects perspective division.
    const Vec3d behindWorld = ref.worldAtView(2.0, -3.0, -ref.nearZ * 2.0);
    const auto behindExp = ref.expectedClip(behindWorld);
    const ClipPoint behindClip = pp::transformToClip(toPoint(behindWorld), cam.viewProjection);
    require(behindClip.w < 0.f, label);
    requireNearClip(behindClip, behindExp[0], behindExp[1], behindExp[2], behindExp[3], 1e-3, label);
    require(!pp::isInsideClipVolume(behindClip), label);
    expectRejected([&] { (void)pp::perspectiveDivide(behindClip); }, "behind camera perspective divide");

    // Point on the eye plane has W ~= 0 and rejects perspective division.
    const ClipPoint eyePlaneClip = pp::transformToClip(
        toPoint(ref.worldAtView(1.5, -0.5, 0.0)), cam.viewProjection);
    require(nearValue(eyePlaneClip.w, 0.0, 1e-4) && eyePlaneClip.z < 0.f, label);
    require(!pp::isInsideClipVolume(eyePlaneClip), label);
    expectRejected([&] { (void)pp::perspectiveDivide(ClipPoint{1.f, 0.f, -1.f, 0.f}); },
                   "zero W perspective divide");
}

void testPosesAndFrustums() {
    // 1. Non-origin axis-aligned pose.
    {
        const CameraPose pose{
            Point{12.5f, -4.25f, 30.f},
            Point{0.f, 0.f, 2.5f},
            Point{0.f, 3.f, 0.f},
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const PerspectiveParams params{
            static_cast<float>(kPi / 3.0),
            4.f / 3.f,
            0.5f,
            100.f,
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        verifyFrustumCase(pose, params, "non-origin axis-aligned pose");
    }

    // 2. Non-origin oblique pose with unnormalized, non-orthogonal up vector.
    {
        const CameraPose pose{
            Point{100.f, 25.5f, -42.f},
            Point{3.f, -2.f, 4.f},
            Point{0.5f, 2.f, -0.25f},
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const PerspectiveParams params{
            static_cast<float>(kPi / 2.5),
            16.f / 9.f,
            1.f,
            250.f,
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        verifyFrustumCase(pose, params, "oblique non-origin pose");
    }

    // 3. Vertical pose looking straight down (-Y) with +Z up.
    {
        const CameraPose pose{
            Point{-18.f, 50.f, 9.f},
            Point{0.f, -5.f, 0.f},
            Point{0.f, 0.f, 2.f},
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const PerspectiveParams params{
            static_cast<float>(kPi / 3.0),
            1.5f,
            0.25f,
            120.f,
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const CameraBasis basis = pp::computeCameraBasis(pose);
        requireNearPoint(basis.right, Vec3d{1.0, 0.0, 0.0}, 1e-6, "vertical down right");
        requireNearPoint(basis.up, Vec3d{0.0, 0.0, 1.0}, 1e-6, "vertical down up");
        requireNearPoint(basis.forward, Vec3d{0.0, -1.0, 0.0}, 1e-6, "vertical down forward");
        verifyFrustumCase(pose, params, "vertical down pose");
    }

    // 4. Vertical pose looking straight up (+Y) with -Z up.
    {
        const CameraPose pose{
            Point{7.f, -12.f, -3.f},
            Point{0.f, 4.f, 0.f},
            Point{0.f, 0.f, -3.f},
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const PerspectiveParams params{
            static_cast<float>(kPi / 4.0),
            0.75f,
            0.5f,
            80.f,
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        const CameraBasis basis = pp::computeCameraBasis(pose);
        requireNearPoint(basis.right, Vec3d{1.0, 0.0, 0.0}, 1e-6, "vertical up right");
        requireNearPoint(basis.up, Vec3d{0.0, 0.0, -1.0}, 1e-6, "vertical up up");
        requireNearPoint(basis.forward, Vec3d{0.0, 1.0, 0.0}, 1e-6, "vertical up forward");
        verifyFrustumCase(pose, params, "vertical up pose");
    }
}

void testAspectRatioChanges() {
    const CameraPose pose{
        Point{4.f, 5.f, -10.f},
        Point{1.f, 0.f, 2.f},
        Point{0.f, 1.f, 0.f},
        CameraConvention::D3DLeftHandedZeroToOne,
    };
    const std::array<float, 3> aspects{0.5f, 1.0f, 16.f / 9.f};
    std::array<Matrix, 3> projections{};
    for (std::size_t i = 0; i < aspects.size(); ++i) {
        const PerspectiveParams params{
            static_cast<float>(kPi / 3.0),
            aspects[i],
            1.f,
            100.f,
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        projections[i] = pp::makePerspectiveMatrix(params);
        verifyFrustumCase(pose, params, "aspect ratio change");
        require(nearValue(static_cast<double>(projections[i][0][0]) * aspects[i],
                          static_cast<double>(projections[i][1][1]), 1e-5),
                "xScale * aspect == yScale");
    }
    // Y scale and depth entries remain unchanged when only aspect changes.
    for (std::size_t i = 1; i < aspects.size(); ++i) {
        require(nearValue(projections[i][1][1], projections[0][1][1], 1e-6), "yScale invariant to aspect");
        require(nearValue(projections[i][2][2], projections[0][2][2], 1e-6), "q invariant to aspect");
        require(nearValue(projections[i][3][2], projections[0][3][2], 1e-6), "zTrans invariant to aspect");
        require(projections[i][0][0] < projections[i - 1][0][0], "wider aspect reduces xScale");
    }
}

void testTranslatedModelWorldComposition() {
    const Model model = makeSyntheticModelForCamera();

    Matrix world = pp::identityMatrix();
    world[3][0] = 15.f;
    world[3][1] = -3.5f;
    world[3][2] = 22.f;

    const CameraPose pose{
        Point{5.f, 2.f, 4.f},
        Point{10.f, -4.f, 18.f},
        Point{0.f, 1.f, 0.f},
        CameraConvention::D3DLeftHandedZeroToOne,
    };
    const PerspectiveParams params{
        static_cast<float>(kPi / 3.0),
        16.f / 9.f,
        1.f,
        200.f,
        CameraConvention::D3DLeftHandedZeroToOne,
    };
    const AnalyticCamera ref = AnalyticCamera::from(pose, params);
    const CameraMatrices cam = pp::buildCameraMatrices(pose, params);

    ModelSceneOptions opts{};
    opts.frameIndex = 0u;
    opts.world = world;
    opts.viewProjection = cam.viewProjection;
    opts.missingMaterial = MissingMaterialPolicy::AllowUnbound;

    const auto built = pp::buildModelScene(model, opts);
    require(built.batches.size() == 1u, "synthetic model batch count");
    const auto& batch = built.batches.front();
    pp::validateDrawBatch(batch, false);
    require(sameMatrixBits(batch.world, world), "model batch preserves world matrix");
    require(sameMatrixBits(batch.viewProjection, cam.viewProjection), "model batch preserves viewProjection");

    const Matrix wvp = pp::multiplyMatrices(batch.world, batch.viewProjection);
    for (const auto& v : batch.vertices) {
        const Point worldPos = pp::transformPoint(v.position, batch.world);
        const Vec3d expectedWorld{
            static_cast<double>(v.position.x) + 15.0,
            static_cast<double>(v.position.y) - 3.5,
            static_cast<double>(v.position.z) + 22.0,
        };
        requireNearPoint(worldPos, expectedWorld, 1e-6, "model world translation");

        const ClipPoint clipSequential = pp::transformToClip(worldPos, batch.viewProjection);
        const ClipPoint clipComposed = pp::transformToClip(v.position, wvp);
        const auto expectedClip = ref.expectedClip(expectedWorld);

        requireNearClip(clipSequential, expectedClip[0], expectedClip[1], expectedClip[2],
                        expectedClip[3], 1e-4, "model sequential world -> viewProjection");
        requireNearClip(clipComposed, expectedClip[0], expectedClip[1], expectedClip[2],
                        expectedClip[3], 1e-4, "model composed world * viewProjection");
        requireNearClip(clipComposed, clipSequential.x, clipSequential.y, clipSequential.z,
                        clipSequential.w, 1e-4, "model sequential vs composed clip match");
        require(pp::isInsideClipVolume(clipComposed), "translated model vertex inside frustum");
    }
}

void testPlayerStartHeightDistinction() {
    const ZoneMap map = makeSyntheticZoneForCamera();
    const Point storedRaw = map.header.terrainStart();
    const auto starts = map.playerStarts();
    require(starts.size() == 1u && starts.front().actorIndex == 0u, "synthetic PlayerStart count");
    const ZoneMap::PlayerStart& start = starts.front();

    // Verify all three Y concepts remain distinct:
    // 1. stored raw Y from actor record (12.5)
    // 2. pre-physics PlayerStart position.y (0.0)
    // 3. caller-provided surface query altitude (2.0)
    require(nearValue(storedRaw.y, 12.5, 1e-6), "stored raw Y preserved");
    require(nearValue(map.actors[start.actorIndex].position.y, 12.5, 1e-6), "actor stored raw Y");
    require(start.position.x == storedRaw.x && start.position.z == storedRaw.z &&
            start.position.y == 0.f, "zeroed pre-physics PlayerStart Y");
    require(start.angles.y != 0.f, "synthetic nonzero start angle");

    const auto hits = map.surfaces(start.position.x, start.position.z);
    require(hits.size() == 1u && nearValue(hits[0].y, 2.0, 1e-6), "synthetic single terrain crossing");

    // Isolated applyStartHeight updates a separate copy without altering stored raw Y or start.
    Point grounded = start.position;
    const bool applied = pp::applyStartHeight(grounded, StartHeightQuery{hits[0].y, 99.0, 1u});
    require(applied && nearValue(grounded.y, 2.0, 1e-6) &&
            grounded.x == start.position.x && grounded.z == start.position.z,
            "caller surface height applied explicitly");

    // Explicit camera pose derivation uses start X, Z + groundHeight + eyeHeightOffset only.
    const PlayerStartCameraInput input{
        hits[0].y,
        1.75,
        Point{0.f, 0.f, 1.f},
        Point{0.f, 1.f, 0.f},
        CameraConvention::D3DLeftHandedZeroToOne,
    };
    const CameraPose pose = pp::makePlayerStartCameraPose(start, input);
    require(pose.eye.x == start.position.x && pose.eye.z == start.position.z, "pose X/Z from PlayerStart");
    require(nearValue(pose.eye.y, 3.75, 1e-6), "pose Y equals groundHeight + eyeHeightOffset");
    require(pose.eye.y != storedRaw.y && pose.eye.y != start.position.y,
            "pose Y distinct from stored raw Y and pre-physics zero");
    require(pose.lookDirection.x == 0.f && pose.lookDirection.y == 0.f && pose.lookDirection.z == 1.f,
            "pose uses explicit caller lookDirection rather than start.angles");

    // Mutating start.position.y must have zero effect on makePlayerStartCameraPose.
    ZoneMap::PlayerStart modifiedStart = start;
    modifiedStart.position.y = 777.f;
    const CameraPose poseIgnoringStartY = pp::makePlayerStartCameraPose(modifiedStart, input);
    require(poseIgnoringStartY.eye.x == pose.eye.x &&
            poseIgnoringStartY.eye.y == pose.eye.y &&
            poseIgnoringStartY.eye.z == pose.eye.z,
            "makePlayerStartCameraPose ignores start.position.y");
}

void testInvalidInputs() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float ninf = -inf;

    const CameraPose validPose{
        Point{0.f, 2.f, 0.f},
        Point{0.f, 0.f, 1.f},
        Point{0.f, 1.f, 0.f},
        CameraConvention::D3DLeftHandedZeroToOne,
    };
    const PerspectiveParams validParams{
        static_cast<float>(kPi / 3.0),
        4.f / 3.f,
        0.5f,
        100.f,
        CameraConvention::D3DLeftHandedZeroToOne,
    };

    // Default zero-initialized structs must fail closed (no hidden gameplay defaults).
    expectRejected([&] { (void)pp::makeViewMatrix(CameraPose{}); }, "default CameraPose");
    expectRejected([&] { (void)pp::makePerspectiveMatrix(PerspectiveParams{}); }, "default PerspectiveParams");

    // Invalid convention enum.
    {
        CameraPose p = validPose;
        p.convention = static_cast<CameraConvention>(99);
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "invalid pose convention");
        expectRejected([&] { (void)pp::buildCameraMatrices(p, validParams); }, "invalid build pose convention");
    }
    {
        PerspectiveParams p = validParams;
        p.convention = static_cast<CameraConvention>(99);
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "invalid perspective convention");
        expectRejected([&] { (void)pp::buildCameraMatrices(validPose, p); }, "invalid build perspective convention");
    }

    // Zero, near-zero, parallel, anti-parallel, and nearly-parallel basis vectors.
    {
        CameraPose p = validPose;
        p.lookDirection = Point{0.f, 0.f, 0.f};
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "zero lookDirection");
    }
    {
        CameraPose p = validPose;
        p.lookDirection = Point{1e-15f, 0.f, 0.f};
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "near-zero lookDirection");
    }
    {
        CameraPose p = validPose;
        p.up = Point{0.f, 0.f, 0.f};
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "zero up");
    }
    {
        CameraPose p = validPose;
        p.up = p.lookDirection;
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "parallel up and lookDirection");
    }
    {
        CameraPose p = validPose;
        p.up = Point{0.f, 0.f, -2.f};
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "anti-parallel up and lookDirection");
    }
    {
        CameraPose p = validPose;
        p.up = Point{1e-7f, 0.f, 1.f};
        expectRejected([&] { (void)pp::computeCameraBasis(p); }, "nearly parallel up and lookDirection");
    }

    // Non-finite pose values.
    {
        CameraPose p = validPose;
        p.eye.x = nan;
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "NaN eye");
        p.eye.x = inf;
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "Inf eye");
    }
    {
        CameraPose p = validPose;
        p.lookDirection.z = nan;
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "NaN lookDirection");
    }
    {
        CameraPose p = validPose;
        p.up.y = ninf;
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "NegInf up");
    }

    // Invalid and ill-conditioned perspective parameters.
    {
        PerspectiveParams p = validParams;
        p.verticalFovRadians = 0.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "zero FOV");
        p.verticalFovRadians = -0.5f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "negative FOV");
        p.verticalFovRadians = static_cast<float>(kPi);
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "pi FOV");
        p.verticalFovRadians = 3.5f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "FOV > pi");
        p.verticalFovRadians = 1e-8f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "near-zero FOV");
        p.verticalFovRadians = static_cast<float>(kPi - 5e-7);
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "near-pi FOV");
        p.verticalFovRadians = nan;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "NaN FOV");
    }
    {
        PerspectiveParams p = validParams;
        p.aspectRatio = 0.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "zero aspect");
        p.aspectRatio = -1.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "negative aspect");
        p.aspectRatio = 1e-8f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "tiny aspect");
        p.aspectRatio = 1e8f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "huge aspect");
        p.aspectRatio = inf;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "Inf aspect");
    }
    {
        PerspectiveParams p = validParams;
        p.nearPlane = 0.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "zero near");
        p.nearPlane = -1.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "negative near");
        p.nearPlane = 10.f;
        p.farPlane = 10.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "far == near");
        p.farPlane = 5.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "far < near");
        p.nearPlane = 1e-4f;
        p.farPlane = 1e4f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "excessive far/near ratio");
        p.nearPlane = 100.f;
        p.farPlane = 100.0005f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "near and far too close");
        p.nearPlane = 2e38f;
        p.farPlane = 3e38f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "zTrans float overflow");
        p.nearPlane = nan;
        p.farPlane = 10.f;
        expectRejected([&] { (void)pp::makePerspectiveMatrix(p); }, "NaN near");
    }

    // Narrowing overflows in view, viewProjection, multiplyMatrices, transformToClip, perspectiveDivide.
    {
        CameraPose p = validPose;
        p.eye = Point{3e38f, 3e38f, 3e38f};
        p.lookDirection = Point{1.f, 1.f, 1.f};
        p.up = Point{0.f, 1.f, 0.f};
        expectRejected([&] { (void)pp::makeViewMatrix(p); }, "view translation float overflow");
    }
    {
        CameraPose p = validPose;
        p.eye = Point{1e36f, 0.f, 0.f};
        PerspectiveParams narrowFov = validParams;
        narrowFov.verticalFovRadians = 1e-3f; // yScale ~= 2000
        narrowFov.aspectRatio = 1e-2f;        // xScale ~= 2e5 -> view * proj overflows float
        (void)pp::makeViewMatrix(p);
        (void)pp::makePerspectiveMatrix(narrowFov);
        expectRejected([&] { (void)pp::buildCameraMatrices(p, narrowFov); },
                       "viewProjection product float overflow");
    }
    {
        Matrix big = pp::identityMatrix();
        big[0][0] = 1e25f;
        expectRejected([&] { (void)pp::multiplyMatrices(big, big); }, "multiplyMatrices overflow");
        Matrix bad = pp::identityMatrix();
        bad[1][2] = nan;
        expectRejected([&] { (void)pp::multiplyMatrices(bad, pp::identityMatrix()); },
                       "multiplyMatrices NaN lhs");
        expectRejected([&] { (void)pp::multiplyMatrices(pp::identityMatrix(), bad); },
                       "multiplyMatrices NaN rhs");
    }
    {
        Matrix big = pp::identityMatrix();
        big[0][0] = 1e25f;
        expectRejected([&] { (void)pp::transformToClip(Point{1e25f, 0.f, 0.f}, big); },
                       "transformToClip overflow");
        expectRejected([&] { (void)pp::transformToClip(Point{nan, 0.f, 0.f}, pp::identityMatrix()); },
                       "transformToClip NaN point");
        Matrix bad = pp::identityMatrix();
        bad[3][3] = inf;
        expectRejected([&] { (void)pp::transformToClip(Point{0.f, 0.f, 0.f}, bad); },
                       "transformToClip Inf matrix");
    }
    {
        expectRejected([&] { (void)pp::perspectiveDivide(ClipPoint{1.f, 1.f, 0.5f, 0.f}); },
                       "perspectiveDivide zero W");
        expectRejected([&] { (void)pp::perspectiveDivide(ClipPoint{1.f, 1.f, 0.5f, -1.f}); },
                       "perspectiveDivide negative W");
        expectRejected([&] { (void)pp::perspectiveDivide(ClipPoint{100.f, 0.f, 0.f, 1e-38f}); },
                       "perspectiveDivide quotient overflow");
        expectRejected([&] { (void)pp::perspectiveDivide(ClipPoint{nan, 0.f, 0.f, 1.f}); },
                       "perspectiveDivide NaN X");
        require(!pp::isInsideClipVolume(ClipPoint{nan, 0.f, 0.5f, 1.f}), "NaN clip outside volume");
        require(!pp::isInsideClipVolume(ClipPoint{0.f, 0.f, 0.5f, -1.f}), "negative W outside volume");
        require(!pp::isInsideClipVolume(ClipPoint{0.f, 0.f, 0.f, 0.f}), "zero W outside volume");
    }

    // Invalid makePlayerStartCameraPose inputs.
    {
        const ZoneMap::PlayerStart validStart{0u, Point{1.f, 0.f, 2.f}, Point{0.f, 0.f, 0.f}};
        const PlayerStartCameraInput validInput{
            10.0, 2.0, Point{0.f, 0.f, 1.f}, Point{0.f, 1.f, 0.f},
            CameraConvention::D3DLeftHandedZeroToOne,
        };
        ZoneMap::PlayerStart badStart = validStart;
        badStart.position.x = nan;
        expectRejected([&] { (void)pp::makePlayerStartCameraPose(badStart, validInput); },
                       "PlayerStart NaN position");

        PlayerStartCameraInput badInput = validInput;
        badInput.groundHeight = inf;
        expectRejected([&] { (void)pp::makePlayerStartCameraPose(validStart, badInput); },
                       "PlayerStart Inf groundHeight");

        badInput = validInput;
        badInput.eyeHeightOffset = nan;
        expectRejected([&] { (void)pp::makePlayerStartCameraPose(validStart, badInput); },
                       "PlayerStart NaN eyeHeightOffset");

        badInput = validInput;
        badInput.groundHeight = 3e38;
        badInput.eyeHeightOffset = 3e38;
        expectRejected([&] { (void)pp::makePlayerStartCameraPose(validStart, badInput); },
                       "PlayerStart eye height float overflow");

        badInput = validInput;
        badInput.up = badInput.lookDirection;
        expectRejected([&] { (void)pp::makePlayerStartCameraPose(validStart, badInput); },
                       "PlayerStart parallel basis");
    }

    // Malformed synthetic SSM model with 3 frame group bytes for 1 group must fail closed.
    expectRejected(
        [] {
            Reader reader(makeSyntheticModelBytesForCamera(3u));
            (void)Model(reader);
        },
        "malformed SSM frame groupBytes (3 bytes for 1 group)");
}

void runZoneCorpus(const pp::fs::path& root) {
    const std::array<const char*, 3> mapFiles{{
        "cretaceous13.zon",
        "cretaceous24.zon",
        "trophy_gallery.ZON",
    }};

    // Synthetic test parameters used for geometry checks only (not a live original camera claim).
    constexpr double kSyntheticEyeOffset = 2.25;
    const Point kSyntheticForward{0.f, 0.f, 1.f};
    const Point kSyntheticUp{0.f, 1.f, 0.f};
    const PerspectiveParams kSyntheticPerspective{
        static_cast<float>(kPi / 3.0),
        4.f / 3.f,
        1.f,
        256.f,
        CameraConvention::D3DLeftHandedZeroToOne,
    };

    std::size_t totalMaps = 0u;
    std::size_t totalStarts = 0u;
    std::size_t totalCrossings = 0u;
    std::size_t totalChosenBatches = 0u;
    std::size_t totalCheckedVertices = 0u;

    for (const char* fileName : mapFiles) {
        Reader reader(root / fileName);
        const ZoneMap map(reader);

        const Point storedRaw = map.header.terrainStart();
        const auto starts = map.playerStarts();
        require(starts.size() == 1u && starts.front().actorIndex == 0u,
                "zone corpus expected one PlayerStart at actor 0");
        const ZoneMap::PlayerStart& start = starts.front();
        require(start.position.x == storedRaw.x && start.position.z == storedRaw.z &&
                start.position.y == 0.f && storedRaw.y != 0.f,
                "zone corpus PlayerStart raw Y vs zeroed pre-physics Y");

        const auto hits = map.surfaces(start.position.x, start.position.z);
        require(hits.size() == 1u, "zone corpus expected one terrain crossing at PlayerStart XZ");
        require(hits.front().face < map.triangles.size() && std::isfinite(hits.front().y),
                "zone corpus valid crossing");
        require(std::abs(static_cast<double>(storedRaw.y) - hits.front().y) > 0.1,
                "zone corpus stored raw Y differs from terrain crossing");

        const CameraPose pose = pp::makePlayerStartCameraPose(
            start,
            PlayerStartCameraInput{
                hits.front().y,
                kSyntheticEyeOffset,
                kSyntheticForward,
                kSyntheticUp,
                CameraConvention::D3DLeftHandedZeroToOne,
            });
        require(pose.eye.x == start.position.x && pose.eye.z == start.position.z &&
                nearValue(pose.eye.y, hits.front().y + kSyntheticEyeOffset, 1e-4) &&
                pose.eye.y != storedRaw.y,
                "zone corpus explicit synthetic camera eye height");

        const CameraMatrices cam = pp::buildCameraMatrices(pose, kSyntheticPerspective);
        const AnalyticCamera ref = AnalyticCamera::from(pose, kSyntheticPerspective);

        // Verify centered forward axis and near/far clipping bounds.
        const double nearZ = static_cast<double>(kSyntheticPerspective.nearPlane);
        const double farZ = static_cast<double>(kSyntheticPerspective.farPlane);
        const double midZ = 0.5 * (nearZ + farZ);

        const ClipPoint nearCenter = pp::transformToClip(toPoint(ref.worldAtView(0.0, 0.0, nearZ)),
                                                         cam.viewProjection);
        const Point nearNdc = pp::perspectiveDivide(nearCenter);
        require(nearValue(nearCenter.w, nearZ, 1e-3), "zone corpus near W");
        requireNearPoint(nearNdc, Vec3d{0.0, 0.0, 0.0}, 1e-3, "zone corpus near centered NDC");

        const ClipPoint midCenter = pp::transformToClip(toPoint(ref.worldAtView(0.0, 0.0, midZ)),
                                                        cam.viewProjection);
        const Point midNdc = pp::perspectiveDivide(midCenter);
        require(pp::isInsideClipVolume(midCenter), "zone corpus midpoint inside frustum");
        requireNearPoint(midNdc, Vec3d{0.0, 0.0, farZ / (nearZ + farZ)}, 1e-3,
                         "zone corpus midpoint centered NDC");

        const ClipPoint farCenter = pp::transformToClip(toPoint(ref.worldAtView(0.0, 0.0, farZ)),
                                                        cam.viewProjection);
        const Point farNdc = pp::perspectiveDivide(farCenter);
        require(nearValue(farCenter.w, farZ, 1e-2), "zone corpus far W");
        requireNearPoint(farNdc, Vec3d{0.0, 0.0, 1.0}, 1e-3, "zone corpus far centered NDC");

        const ClipPoint beforeNear = pp::transformToClip(
            toPoint(ref.worldAtView(0.0, 0.0, nearZ * 0.5)), cam.viewProjection);
        require(beforeNear.w > 0.f && beforeNear.z < 0.f && !pp::isInsideClipVolume(beforeNear),
                "zone corpus before near clipped");
        const ClipPoint insideNear = pp::transformToClip(
            toPoint(ref.worldAtView(0.0, 0.0, nearZ * 1.05)), cam.viewProjection);
        require(pp::isInsideClipVolume(insideNear), "zone corpus just inside near");
        const ClipPoint insideFar = pp::transformToClip(
            toPoint(ref.worldAtView(0.0, 0.0, farZ * 0.95)), cam.viewProjection);
        require(pp::isInsideClipVolume(insideFar), "zone corpus just inside far");
        const ClipPoint beyondFar = pp::transformToClip(
            toPoint(ref.worldAtView(0.0, 0.0, farZ * 1.1)), cam.viewProjection);
        require(beyondFar.w > 0.f && beyondFar.z > beyondFar.w && !pp::isInsideClipVolume(beyondFar),
                "zone corpus beyond far clipped");
        const ClipPoint behindEye = pp::transformToClip(
            toPoint(ref.worldAtView(0.0, 0.0, -nearZ)), cam.viewProjection);
        require(behindEye.w < 0.f && !pp::isInsideClipVolume(behindEye),
                "zone corpus behind eye signed W");

        // Verify crossing point lands centered when a synthetic downward camera looks straight down.
        const CameraPose downPose = pp::makePlayerStartCameraPose(
            start,
            PlayerStartCameraInput{
                hits.front().y,
                kSyntheticEyeOffset,
                Point{0.f, -1.f, 0.f},
                Point{0.f, 0.f, 1.f},
                CameraConvention::D3DLeftHandedZeroToOne,
            });
        const CameraMatrices downCam = pp::buildCameraMatrices(downPose, kSyntheticPerspective);
        const AnalyticCamera downRef = AnalyticCamera::from(downPose, kSyntheticPerspective);
        const Point surfacePt{start.position.x, static_cast<float>(hits.front().y), start.position.z};
        const ClipPoint surfaceClip = pp::transformToClip(surfacePt, downCam.viewProjection);
        require(pp::isInsideClipVolume(surfaceClip), "zone corpus crossing point visible downward");
        requireNearPoint(pp::perspectiveDivide(surfaceClip),
                         Vec3d{0.0, 0.0, downRef.expectedNdcZ(kSyntheticEyeOffset)},
                         1e-3, "zone corpus crossing point centered downward");

        // Verify consistent viewProjection propagation and transform through buildZoneScene for one face.
        const std::uint32_t chosenFace = hits.front().face;
        require(!map.triangles[chosenFace].layers.empty(), "zone corpus chosen face has layers");
        ZoneSceneOptions sceneOpts{};
        sceneOpts.world = pp::identityMatrix();
        sceneOpts.viewProjection = cam.viewProjection;
        sceneOpts.visibleFaces = std::vector<std::uint32_t>{chosenFace};
        sceneOpts.missingMaterial = MissingMaterialPolicy::AllowUnbound;

        const auto built = pp::buildZoneScene(map, sceneOpts);
        require(built.stats.inputFaces == 1u && !built.batches.empty() &&
                built.stats.emittedTriangles == map.triangles[chosenFace].layers.size(),
                "zone corpus chosen face batch emission");

        for (const auto& batch : built.batches) {
            pp::validateDrawBatch(batch, false);
            require(sameMatrixBits(batch.viewProjection, cam.viewProjection),
                    "zone corpus batch preserves viewProjection");
            for (const auto& v : batch.vertices) {
                const ClipPoint clipCombined = pp::transformToClip(v.position, batch.viewProjection);
                const ClipPoint viewSpace = pp::transformToClip(v.position, cam.view);
                require(nearValue(viewSpace.w, 1.0, 1e-6), "zone corpus view transform W == 1");
                const ClipPoint clipTwoStep = pp::transformToClip(
                    Point{viewSpace.x, viewSpace.y, viewSpace.z}, cam.projection);
                requireNearClip(clipCombined, clipTwoStep.x, clipTwoStep.y, clipTwoStep.z, clipTwoStep.w,
                                1e-3, "zone corpus batch viewProjection matches view then projection");
                ++totalCheckedVertices;
            }
        }

        ++totalMaps;
        totalStarts += starts.size();
        totalCrossings += hits.size();
        totalChosenBatches += built.batches.size();
    }

    require(totalMaps == 3u && totalStarts == 3u && totalCrossings == 3u &&
            totalChosenBatches >= 3u && totalCheckedVertices >= 9u,
            "zone corpus aggregate counts");
    std::cout << "camera_zone_corpus maps " << totalMaps
              << " starts " << totalStarts
              << " crossings " << totalCrossings
              << " chosen_batches " << totalChosenBatches
              << " checked_vertices " << totalCheckedVertices << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            testPosesAndFrustums();
            testAspectRatioChanges();
            testTranslatedModelWorldComposition();
            testPlayerStartHeightDistinction();
            testInvalidInputs();
            return 0;
        }
        require(argc == 3 && std::string(argv[1]) == "--zones",
                "expected no arguments or --zones <dir>");
        runZoneCorpus(pp::fs::path(argv[2]));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
