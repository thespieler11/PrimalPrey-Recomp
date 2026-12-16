#include "core/camera.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace pp {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kMinVectorLength = 1e-12;
constexpr double kMinBasisSine = 1e-6;
constexpr double kMinTanHalfFov = 1e-6;
constexpr double kMaxTanHalfFov = 1e6;
constexpr double kMinAspectRatio = 1e-6;
constexpr double kMaxAspectRatio = 1e6;
constexpr double kMaxFarNearRatio = 1e6;
constexpr double kMaxDepthScaleQ = 1e5;

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct BasisD {
    Vec3d right{};
    Vec3d up{};
    Vec3d forward{};
};

using Matrix4d = std::array<std::array<double, 4>, 4>;

void validateConvention(CameraConvention convention) {
    require(convention == CameraConvention::D3DLeftHandedZeroToOne,
            "unsupported camera convention");
}

void requireFinitePoint(Point p, const char* msg) {
    require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), msg);
}

float narrowToFloat(double value, const char* msg) {
    require(std::isfinite(value), msg);
    require(std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max()), msg);
    const float out = static_cast<float>(value);
    require(std::isfinite(out), msg);
    return out;
}

Point narrowVec3(Vec3d v, const char* msg) {
    return Point{
        narrowToFloat(v.x, msg),
        narrowToFloat(v.y, msg),
        narrowToFloat(v.z, msg),
    };
}

Matrix narrowMatrix(const Matrix4d& src, const char* msg) {
    Matrix out{};
    for (std::size_t r = 0; r < 4u; ++r) {
        for (std::size_t c = 0; c < 4u; ++c) {
            out[r][c] = narrowToFloat(src[r][c], msg);
        }
    }
    return out;
}

double dot(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3d cross(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

Vec3d normalizeVec(Vec3d v, const char* zeroMsg) {
    const double lenSq = dot(v, v);
    require(std::isfinite(lenSq) && lenSq > 0.0, zeroMsg);
    const double len = std::sqrt(lenSq);
    require(std::isfinite(len) && len >= kMinVectorLength, zeroMsg);
    const Vec3d unit{v.x / len, v.y / len, v.z / len};
    require(std::isfinite(unit.x) && std::isfinite(unit.y) && std::isfinite(unit.z), zeroMsg);
    return unit;
}

BasisD computeBasisD(const CameraPose& pose) {
    validateConvention(pose.convention);
    requireFinitePoint(pose.eye, "non-finite camera eye");
    requireFinitePoint(pose.lookDirection, "non-finite camera look direction");
    requireFinitePoint(pose.up, "non-finite camera up vector");

    const Vec3d forward = normalizeVec(
        Vec3d{pose.lookDirection.x, pose.lookDirection.y, pose.lookDirection.z},
        "degenerate camera look direction");
    const Vec3d upHint = normalizeVec(
        Vec3d{pose.up.x, pose.up.y, pose.up.z},
        "degenerate camera up vector");

    // D3D LH basis: +Z is forward, +X right = normalize(up x forward), +Y up = forward x right.
    const Vec3d rawRight = cross(upHint, forward);
    const double rightLenSq = dot(rawRight, rawRight);
    require(std::isfinite(rightLenSq) && rightLenSq > 0.0,
            "parallel camera look direction and up vector");
    const double rightLen = std::sqrt(rightLenSq);
    require(std::isfinite(rightLen) && rightLen >= kMinBasisSine,
            "ill-conditioned camera basis");
    const Vec3d right{rawRight.x / rightLen, rawRight.y / rightLen, rawRight.z / rightLen};

    const Vec3d orthoUp = normalizeVec(cross(forward, right), "ill-conditioned camera basis");
    return BasisD{right, orthoUp, forward};
}

Matrix4d buildViewD(const CameraPose& pose, const BasisD& basis) {
    const Vec3d eye{pose.eye.x, pose.eye.y, pose.eye.z};
    const double tx = -dot(eye, basis.right);
    const double ty = -dot(eye, basis.up);
    const double tz = -dot(eye, basis.forward);
    return Matrix4d{{
        {basis.right.x, basis.up.x, basis.forward.x, 0.0},
        {basis.right.y, basis.up.y, basis.forward.y, 0.0},
        {basis.right.z, basis.up.z, basis.forward.z, 0.0},
        {tx,            ty,         tz,              1.0},
    }};
}

Matrix4d buildPerspectiveD(const PerspectiveParams& params) {
    validateConvention(params.convention);
    require(std::isfinite(params.verticalFovRadians) &&
            std::isfinite(params.aspectRatio) &&
            std::isfinite(params.nearPlane) &&
            std::isfinite(params.farPlane),
            "non-finite perspective parameter");

    const double fov = static_cast<double>(params.verticalFovRadians);
    const double aspect = static_cast<double>(params.aspectRatio);
    const double nearZ = static_cast<double>(params.nearPlane);
    const double farZ = static_cast<double>(params.farPlane);

    require(fov > 0.0 && fov < kPi, "camera vertical FOV must be in (0, pi)");
    const double tanHalfFov = std::tan(0.5 * fov);
    require(std::isfinite(tanHalfFov) &&
            tanHalfFov >= kMinTanHalfFov && tanHalfFov <= kMaxTanHalfFov,
            "ill-conditioned camera vertical FOV");

    require(aspect >= kMinAspectRatio && aspect <= kMaxAspectRatio,
            "invalid or ill-conditioned camera aspect ratio");

    require(nearZ > 0.0, "camera near plane must be positive");
    require(farZ > nearZ, "camera far plane must exceed near plane");
    const double range = farZ - nearZ;
    require(std::isfinite(range) && range > 0.0, "invalid camera depth range");

    const double farNearRatio = farZ / nearZ;
    require(std::isfinite(farNearRatio) && farNearRatio <= kMaxFarNearRatio,
            "ill-conditioned camera near/far ratio");

    const double q = farZ / range;
    require(std::isfinite(q) && q > 1.0 && q <= kMaxDepthScaleQ,
            "ill-conditioned camera depth projection scale");

    const double yScale = 1.0 / tanHalfFov;
    const double xScale = yScale / aspect;
    const double zTrans = -nearZ * q;

    const float xScaleF = narrowToFloat(xScale, "camera projection X scale overflow");
    const float yScaleF = narrowToFloat(yScale, "camera projection Y scale overflow");
    const float qF = narrowToFloat(q, "camera projection depth scale overflow");
    const float zTransF = narrowToFloat(zTrans, "camera projection depth offset overflow");
    require(xScaleF > 0.f && yScaleF > 0.f, "camera projection scale underflow");
    require(qF > 1.f, "camera depth scale collapsed in binary32");
    require(zTransF < 0.f, "camera depth offset underflow");

    return Matrix4d{{
        {xScale, 0.0,    0.0,    0.0},
        {0.0,    yScale, 0.0,    0.0},
        {0.0,    0.0,    q,      1.0},
        {0.0,    0.0,    zTrans, 0.0},
    }};
}

Matrix4d multiplyMatricesD(const Matrix4d& lhs, const Matrix4d& rhs) noexcept {
    Matrix4d out{};
    for (std::size_t r = 0; r < 4u; ++r) {
        for (std::size_t c = 0; c < 4u; ++c) {
            double sum = 0.0;
            for (std::size_t k = 0; k < 4u; ++k) {
                sum += lhs[r][k] * rhs[k][c];
            }
            out[r][c] = sum;
        }
    }
    return out;
}
} // namespace

CameraBasis computeCameraBasis(const CameraPose& pose) {
    const BasisD basisD = computeBasisD(pose);
    return CameraBasis{
        narrowVec3(basisD.right, "camera basis overflow"),
        narrowVec3(basisD.up, "camera basis overflow"),
        narrowVec3(basisD.forward, "camera basis overflow"),
    };
}

Matrix makeViewMatrix(const CameraPose& pose) {
    const BasisD basisD = computeBasisD(pose);
    return narrowMatrix(buildViewD(pose, basisD), "camera view matrix overflow");
}

Matrix makePerspectiveMatrix(const PerspectiveParams& params) {
    return narrowMatrix(buildPerspectiveD(params), "camera projection matrix overflow");
}

CameraMatrices buildCameraMatrices(const CameraPose& pose, const PerspectiveParams& params) {
    validateConvention(pose.convention);
    validateConvention(params.convention);
    require(pose.convention == params.convention, "camera pose and perspective convention mismatch");

    const BasisD basisD = computeBasisD(pose);
    const Matrix4d viewD = buildViewD(pose, basisD);
    const Matrix4d projD = buildPerspectiveD(params);
    const Matrix4d vpD = multiplyMatricesD(viewD, projD);

    CameraMatrices out{};
    out.convention = pose.convention;
    out.basis = CameraBasis{
        narrowVec3(basisD.right, "camera basis overflow"),
        narrowVec3(basisD.up, "camera basis overflow"),
        narrowVec3(basisD.forward, "camera basis overflow"),
    };
    out.view = narrowMatrix(viewD, "camera view matrix overflow");
    out.projection = narrowMatrix(projD, "camera projection matrix overflow");
    out.viewProjection = narrowMatrix(vpD, "camera viewProjection matrix overflow");
    return out;
}

Matrix multiplyMatrices(const Matrix& lhs, const Matrix& rhs) {
    validateMatrix(lhs, "non-finite left matrix");
    validateMatrix(rhs, "non-finite right matrix");
    Matrix4d lhsD{};
    Matrix4d rhsD{};
    for (std::size_t r = 0; r < 4u; ++r) {
        for (std::size_t c = 0; c < 4u; ++c) {
            lhsD[r][c] = static_cast<double>(lhs[r][c]);
            rhsD[r][c] = static_cast<double>(rhs[r][c]);
        }
    }
    return narrowMatrix(multiplyMatricesD(lhsD, rhsD), "matrix product overflow");
}

CameraPose makePlayerStartCameraPose(const ZoneMap::PlayerStart& start,
                                     const PlayerStartCameraInput& input) {
    validateConvention(input.convention);
    requireFinitePoint(start.position, "non-finite player start position");
    require(std::isfinite(input.groundHeight), "non-finite camera ground height");
    require(std::isfinite(input.eyeHeightOffset), "non-finite camera eye height offset");

    // Use only X and Z from ZoneMap::PlayerStart; ignore start.position.y (pre-physics zero)
    // and never derive eye height from stored actor Y.
    const double eyeY = input.groundHeight + input.eyeHeightOffset;
    CameraPose pose{};
    pose.eye = Point{
        start.position.x,
        narrowToFloat(eyeY, "camera eye height overflow"),
        start.position.z,
    };
    pose.lookDirection = input.lookDirection;
    pose.up = input.up;
    pose.convention = input.convention;
    (void)computeBasisD(pose);
    return pose;
}

ClipPoint transformToClip(Point point, const Matrix& matrix) {
    requireFinitePoint(point, "non-finite point for clip transform");
    validateMatrix(matrix, "non-finite clip transform matrix");
    const double px = static_cast<double>(point.x);
    const double py = static_cast<double>(point.y);
    const double pz = static_cast<double>(point.z);
    auto component = [&](std::size_t col) -> float {
        const double value = px * static_cast<double>(matrix[0][col]) +
                             py * static_cast<double>(matrix[1][col]) +
                             pz * static_cast<double>(matrix[2][col]) +
                             static_cast<double>(matrix[3][col]);
        return narrowToFloat(value, "clip transform overflow");
    };
    return ClipPoint{component(0u), component(1u), component(2u), component(3u)};
}

bool isInsideClipVolume(const ClipPoint& clip) noexcept {
    if (!std::isfinite(clip.x) || !std::isfinite(clip.y) ||
        !std::isfinite(clip.z) || !std::isfinite(clip.w)) {
        return false;
    }
    if (!(clip.w > 0.f)) {
        return false;
    }
    return clip.x >= -clip.w && clip.x <= clip.w &&
           clip.y >= -clip.w && clip.y <= clip.w &&
           clip.z >= 0.f && clip.z <= clip.w;
}

Point perspectiveDivide(const ClipPoint& clip) {
    require(std::isfinite(clip.x) && std::isfinite(clip.y) &&
            std::isfinite(clip.z) && std::isfinite(clip.w),
            "non-finite clip point");
    require(clip.w > 0.f, "perspective division requires positive clip W");
    const double w = static_cast<double>(clip.w);
    return Point{
        narrowToFloat(static_cast<double>(clip.x) / w, "perspective division X overflow"),
        narrowToFloat(static_cast<double>(clip.y) / w, "perspective division Y overflow"),
        narrowToFloat(static_cast<double>(clip.z) / w, "perspective division Z overflow"),
    };
}

} // namespace pp
