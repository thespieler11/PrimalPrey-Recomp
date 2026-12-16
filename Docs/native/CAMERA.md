# M2 portable scene camera

## Scope

The portable CPU C++17 camera module lives in `Native/core/camera.hpp` and `Native/core/camera.cpp` inside `PreyCore` with no Windows headers, device calls, windows, or viewer dependencies. Production camera sources and their `PreyCore` build registration were committed in `d69fe86`. Regression tests live in `Native/tests/camera_tests.cpp` (`PreyCameraTests`), which remained an unaccepted working-tree draft through run 82 until job `114714` repaired its synthetic SSMO fixture while retaining malformed rejection and commit `89e174c` accepted both the test file and its `Native/CMakeLists.txt` registration.

## Conventions

The camera API selects `pp::CameraConvention::D3DLeftHandedZeroToOne` explicitly as a native scene math contract independent of original 1.0.0.1 camera behavior.

- Row-vector positions `[x, y, z, 1]` multiply on the right by row-major `pp::Matrix` values, matching `pp::transformPoint` in `Native/core/geometry.cpp` and `gViewProjection` in `pp::DrawBatch`.
- View space is left-handed with `+X` right, `+Y` up, and `+Z` forward. Right equals normalized `cross(up, forward)`, and orthogonal up equals normalized `cross(forward, right)`.
- Perspective projection maps caller-supplied vertical FOV in radians, positive aspect ratio, and positive raw-map-unit near and far distances into clip depth `0` at near and `1` at far, with clip `w` equal to view-space `z`.
- Combined matrices compose left to right as `viewProjection = view * projection` and `worldViewProjection = world * viewProjection`.
- All basis, matrix, multiplication, clip-transform, and perspective-division intermediates run in `double` with checked narrowing to binary32 `float`.

## Validation and clip utilities

Every entry point validates finite inputs and rejects degenerate or ill-conditioned values through `pp::require`.

- Basis construction rejects zero or near-zero look and up vectors as well as parallel, anti-parallel, or nearly parallel pairs.
- Perspective construction rejects non-positive or `>= pi` FOV values, extreme `tan(fov / 2)` or aspect ratios, non-positive near planes, `far <= near`, excessive `far / near` ratios, nearly equal near and far planes, binary32 collapse of the depth scale to `1`, and binary32 overflow.
- `pp::transformToClip` returns a 4D `pp::ClipPoint` that retains signed homogeneous `w` so behind-camera (`w < 0`) and eye-plane (`w == 0`) points stay inspectable without dividing.
- `pp::isInsideClipVolume` checks finite coordinates with `w > 0`, `-w <= x <= w`, `-w <= y <= w`, and `0 <= z <= w`.
- `pp::perspectiveDivide` requires finite coordinates, strictly positive `w`, and finite binary32 quotients.

## PlayerStart height separation

`pp::makePlayerStartCameraPose` consumes only `x` and `z` from `pp::ZoneMap::PlayerStart` together with explicit caller-supplied `groundHeight`, `eyeHeightOffset`, `lookDirection`, and `up`. It ignores `start.position.y` and `start.angles`, never reads stored actor Y, never infers eye height from the stored height gap above terrain, and introduces no hardcoded gameplay values.

Three Y values stay distinct in both code and tests.

| Value | Source | Meaning |
| --- | --- | --- |
| Stored raw Y | `Zone::terrainStart().y` or `ZoneMap::actors[i].position.y` | Raw actor altitude stored above the terrain mesh |
| Pre-physics zero Y | `ZoneMap::PlayerStart::position.y` | Literal zero before floor query or physics |
| Surface query altitude | Caller query such as `ZoneMap::surfaces(x, z)` | Explicit ground height fed by the caller with an explicit eye offset |

## Tests and verification limits

`Native/tests/camera_tests.cpp` began as an unaccepted working-tree draft from job `111916` (excluded from `d69fe86`) that stayed unmodified through run 82 before job `114714` corrected its synthetic SSMO fixture while retaining malformed rejection. Commit `89e174c` accepted the repaired test file and its `Native/CMakeLists.txt` registration, and both camera tests passed in green Release x64 run 84 (48/48) and Release Win32 run 86 (47/47) (see [STATUS.md](STATUS.md) and [PARITY.md](PARITY.md)).

- `camera_synthetic` previously failed on both Release x64 and Win32 in runs 72, 74, 76, 78, 80 and 82 with `"material index"` (prior draft SHA-256 `3AE6C9C414724076AED3664CCCD67139B59481A69CF1056ACFEB35F4F362FEA5`) because its synthetic SSMO fixture declared 1 group then wrote 3 group-state bytes after the frame name, contradicting `Native/assets.cpp` and the archive-validated one-byte-per-group rule. Production parser rejection stayed unchanged. In `89e174c`, `makeSyntheticModelForCamera` passes 1 byte via `makeSyntheticModelBytesForCamera(1u)` while `testInvalidInputs` explicitly retains a rejection check for `makeSyntheticModelBytesForCamera(3u)`. `camera_synthetic` passed on Release x64 (run 84) and Win32 (run 86).
- `camera_zone_corpus` (registered when `PREY_ZONE_ROOT` is configured, accepted in `89e174c`) passed on both Release x64 and Win32 from runs 72 and 74 through runs 84 and 86. Across the three archived zone files it verified 3 maps, 3 starts, 3 crossings, 9 chosen batches and 27 checked vertices using caller-provided synthetic offset and orientation parameters, printing only aggregate counts.

These CTest checks cover portable CPU camera math and scene-batch matrix propagation with synthetic caller parameters only. No GPU device, shader draw, or rendered frame runs in these tests, and this module does not validate original 1.0.0.1 live camera direction, eye height, handedness, depth range, FOV or clip planes. Original camera parameters still require runtime traces and same-camera frame comparisons.
