#pragma once
#include "core/geometry.hpp"
#include "core/scene.hpp"
#include "core/zone.hpp"
#include <cstdint>

namespace pp {

// Explicit native camera math convention, independent of original game camera behavior.
// D3DLeftHandedZeroToOne uses row-vector positions multiplied on the right by row-major
// matrices (matching pp::transformPoint and gViewProjection), +X right, +Y up, +Z forward,
// and clip depth in [0, 1].
enum class CameraConvention : std::uint8_t {
    D3DLeftHandedZeroToOne = 0,
};

struct CameraPose {
    Point eye{};
    Point lookDirection{};
    Point up{};
    CameraConvention convention = CameraConvention::D3DLeftHandedZeroToOne;
};

struct PerspectiveParams {
    float verticalFovRadians = 0.f;
    float aspectRatio = 0.f;
    float nearPlane = 0.f;
    float farPlane = 0.f;
    CameraConvention convention = CameraConvention::D3DLeftHandedZeroToOne;
};

struct PlayerStartCameraInput {
    double groundHeight = 0.0;     // explicit caller-provided surface altitude in raw map units
    double eyeHeightOffset = 0.0;  // explicit caller-provided vertical offset above groundHeight
    Point lookDirection{};         // explicit caller-provided view direction
    Point up{};                    // explicit caller-provided up vector
    CameraConvention convention = CameraConvention::D3DLeftHandedZeroToOne;
};

struct CameraBasis {
    Point right{};
    Point up{};
    Point forward{};
};

struct CameraMatrices {
    CameraConvention convention = CameraConvention::D3DLeftHandedZeroToOne;
    CameraBasis basis{};
    Matrix view = identityMatrix();
    Matrix projection = identityMatrix();
    Matrix viewProjection = identityMatrix();
};

struct ClipPoint {
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    float w = 0.f;
};

// Validates pose inputs and returns the orthonormal left-handed basis.
CameraBasis computeCameraBasis(const CameraPose& pose);

// Builds a row-major world-to-view matrix for row-vector positions.
Matrix makeViewMatrix(const CameraPose& pose);

// Builds a row-major perspective projection matrix for row-vector positions (depth 0..1).
Matrix makePerspectiveMatrix(const PerspectiveParams& params);

// Builds basis, view, projection, and viewProjection = view * projection via double intermediates.
CameraMatrices buildCameraMatrices(const CameraPose& pose, const PerspectiveParams& params);

// Multiplies two row-major 4x4 matrices (lhs * rhs) using double intermediates with checked narrowing.
Matrix multiplyMatrices(const Matrix& lhs, const Matrix& rhs);

// Derives a camera pose from ZoneMap::PlayerStart X and Z plus caller-provided ground height,
// eye-height offset, and view orientation. Ignores start.position.y and never reads stored actor Y.
CameraPose makePlayerStartCameraPose(const ZoneMap::PlayerStart& start,
                                     const PlayerStartCameraInput& input);

// Transforms a 3D point [x, y, z, 1] by a row-major matrix, retaining signed homogeneous W.
ClipPoint transformToClip(Point point, const Matrix& matrix);

// Returns true if a finite clip point lies inside the D3D LH clip volume:
// w > 0, -w <= x <= w, -w <= y <= w, and 0 <= z <= w.
bool isInsideClipVolume(const ClipPoint& clip) noexcept;

// Performs validated finite perspective division (x/w, y/w, z/w) for positive clip W.
Point perspectiveDivide(const ClipPoint& clip);

} // namespace pp
