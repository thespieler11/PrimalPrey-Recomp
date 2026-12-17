#if !defined(_WIN32) || !defined(_WIN64)
#error "BoundaryRenderTests requires 64-bit Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d3d11.h>

#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/scene.hpp"
#include "renderer/d3d11.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using pp::d3d11::ComRef;
using Rgb8 = std::array<std::uint8_t, 3>;
using Rgba8 = std::array<std::uint8_t, 4>;

constexpr std::uint32_t kWidth = 256u;
constexpr std::uint32_t kHeight = 256u;
constexpr double kPi = 3.14159265358979323846;

// Distinct high-separation synthetic colors (clear vs geometry vs policy fog vs legacy fog).
constexpr std::array<float, 4> kClearColor{0.90f, 0.12f, 0.86f, 0.0f};
constexpr Rgb8 kClearRgb{230u, 31u, 219u};
constexpr Rgb8 kGeomRgb{230u, 77u, 26u};
constexpr Rgb8 kAltGeomRgb{240u, 220u, 40u};
constexpr std::array<float, 3> kPolicyFogColor{0.20f, 0.70f, 0.90f};
constexpr std::array<float, 3> kAltPolicyFogColor{0.85f, 0.75f, 0.25f};
constexpr std::array<float, 3> kLegacyFogColor{0.10f, 0.90f, 0.20f};
constexpr std::array<float, 3> kSkyZenithColor{0.05f, 0.15f, 0.55f};

void failTest(const std::string& message, int line) {
    std::ostringstream oss;
    oss << "BoundaryRenderTests failed at line " << line << ": " << message;
    throw std::runtime_error(oss.str());
}

void requireCond(bool condition, const char* expr, int line) {
    if (!condition) {
        failTest(std::string("condition failed: ") + expr, line);
    }
}

#define BR_REQUIRE(cond) requireCond((cond), #cond, __LINE__)

void requireHr(HRESULT hr, const char* label, int line) {
    if (FAILED(hr)) {
        std::ostringstream oss;
        oss << label << " failed with HRESULT 0x"
            << std::hex << std::uppercase << std::setw(8) << std::setfill('0')
            << static_cast<std::uint32_t>(hr);
        failTest(oss.str(), line);
    }
}

#define BR_REQUIRE_HR(hr, label) requireHr((hr), (label), __LINE__)

Rgb8 expectedFoggedRgb(const Rgb8& baseRgb,
                       const std::array<float, 3>& fogColor,
                       float opacity) noexcept {
    const float t = std::clamp(opacity, 0.f, 1.f);
    Rgb8 out{};
    for (std::size_t c = 0u; c < 3u; ++c) {
        const float base = static_cast<float>(baseRgb[c]) / 255.f;
        const float blended = base + (fogColor[c] - base) * t;
        const float clamped = std::clamp(blended, 0.f, 1.f);
        out[c] = static_cast<std::uint8_t>(std::lround(clamped * 255.f));
    }
    return out;
}

float smoothstep01(float x) noexcept {
    const float t = std::clamp(x, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

Rgb8 expectedBoundarySkyRgb(const std::array<float, 3>& fogColor,
                            const std::array<float, 3>& zenithColor,
                            float viewBlendFactor,
                            float normalizedViewportY,
                            float horizonY = 0.5f) noexcept {
    const float vertical = smoothstep01(2.f * (horizonY - normalizedViewportY));
    const float skyWeight = std::clamp(viewBlendFactor * vertical, 0.f, 1.f);
    Rgb8 out{};
    for (std::size_t c = 0u; c < 3u; ++c) {
        const float blended = fogColor[c] + (zenithColor[c] - fogColor[c]) * skyWeight;
        const float clamped = std::clamp(blended, 0.f, 1.f);
        out[c] = static_cast<std::uint8_t>(std::lround(clamped * 255.f));
    }
    return out;
}

void expectRgbNear(const Rgba8& actual,
                   const Rgb8& expected,
                   int maxChannelDiff,
                   const std::string& label,
                   int line) {
    const int dr = std::abs(static_cast<int>(actual[0]) - static_cast<int>(expected[0]));
    const int dg = std::abs(static_cast<int>(actual[1]) - static_cast<int>(expected[1]));
    const int db = std::abs(static_cast<int>(actual[2]) - static_cast<int>(expected[2]));
    if (dr > maxChannelDiff || dg > maxChannelDiff || db > maxChannelDiff) {
        std::ostringstream oss;
        oss << label << " RGB mismatch: actual=("
            << static_cast<int>(actual[0]) << ","
            << static_cast<int>(actual[1]) << ","
            << static_cast<int>(actual[2]) << ") expected=("
            << static_cast<int>(expected[0]) << ","
            << static_cast<int>(expected[1]) << ","
            << static_cast<int>(expected[2]) << ") diff=("
            << dr << "," << dg << "," << db << ") maxDiff=" << maxChannelDiff;
        failTest(oss.str(), line);
    }
}

#define BR_EXPECT_RGB(actual, expected, tol, label) \
    expectRgbNear((actual), (expected), (tol), (label), __LINE__)

class MappedResourceGuard {
public:
    MappedResourceGuard() noexcept = default;
    MappedResourceGuard(ID3D11DeviceContext* context,
                        ID3D11Resource* resource,
                        UINT subresource) noexcept
        : context_(context), resource_(resource), subresource_(subresource),
          mapped_(context != nullptr && resource != nullptr) {}
    ~MappedResourceGuard() noexcept { unmap(); }

    MappedResourceGuard(const MappedResourceGuard&) = delete;
    MappedResourceGuard& operator=(const MappedResourceGuard&) = delete;

    void unmap() noexcept {
        if (mapped_ && context_ && resource_) {
            context_->Unmap(resource_, subresource_);
        }
        mapped_ = false;
        context_ = nullptr;
        resource_ = nullptr;
        subresource_ = 0u;
    }

private:
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11Resource* resource_ = nullptr;
    UINT subresource_ = 0u;
    bool mapped_ = false;
};

struct FrameReadback {
    std::vector<Rgba8> color;
    std::vector<float> depth;
    bool hasDepth = false;

    const Rgba8& pixel(std::uint32_t x, std::uint32_t y) const {
        BR_REQUIRE(x < kWidth && y < kHeight);
        return color[static_cast<std::size_t>(y) * kWidth + x];
    }

    float depthAt(std::uint32_t x, std::uint32_t y) const {
        BR_REQUIRE(hasDepth && x < kWidth && y < kHeight);
        return depth[static_cast<std::size_t>(y) * kWidth + x];
    }
};

HRESULT createWarpD3D11Device(ComRef<ID3D11Device>& outDevice,
                              ComRef<ID3D11DeviceContext>& outContext,
                              D3D_FEATURE_LEVEL& outLevel) noexcept {
    static constexpr D3D_FEATURE_LEVEL kLevelsWith11_1[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_WARP,
        nullptr,
        D3D11_CREATE_DEVICE_SINGLETHREADED,
        kLevelsWith11_1,
        static_cast<UINT>(sizeof(kLevelsWith11_1) / sizeof(kLevelsWith11_1[0])),
        D3D11_SDK_VERSION,
        outDevice.put(),
        &outLevel,
        outContext.put());
    if (hr == E_INVALIDARG) {
        static constexpr D3D_FEATURE_LEVEL kLevel11_0[] = {
            D3D_FEATURE_LEVEL_11_0,
        };
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            D3D11_CREATE_DEVICE_SINGLETHREADED,
            kLevel11_0,
            1u,
            D3D11_SDK_VERSION,
            outDevice.put(),
            &outLevel,
            outContext.put());
    }
    return hr;
}

class WarpHarness {
public:
    void initialize() {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
        HRESULT hr = createWarpD3D11Device(device_, context_, level);
        BR_REQUIRE_HR(hr, "D3D11CreateDevice(WARP)");
        BR_REQUIRE(device_ && context_ && level >= D3D_FEATURE_LEVEL_11_0);

        hr = renderer_.initialize(device_.get(), context_.get());
        if (FAILED(hr)) {
            failTest("D3D11Renderer::initialize failed: " + renderer_.lastError(), __LINE__);
        }

        // Offscreen RGBA8 color target + staging readback.
        D3D11_TEXTURE2D_DESC colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.MipLevels = 1u;
        colorDesc.ArraySize = 1u;
        colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorDesc.SampleDesc.Count = 1u;
        colorDesc.Usage = D3D11_USAGE_DEFAULT;
        colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
        BR_REQUIRE_HR(device_->CreateTexture2D(&colorDesc, nullptr, colorTex_.put()),
                      "CreateTexture2D(color)");

        D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = colorDesc.Format;
        rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        BR_REQUIRE_HR(device_->CreateRenderTargetView(colorTex_.get(), &rtvDesc, rtv_.put()),
                      "CreateRenderTargetView");

        D3D11_TEXTURE2D_DESC colorStagingDesc = colorDesc;
        colorStagingDesc.Usage = D3D11_USAGE_STAGING;
        colorStagingDesc.BindFlags = 0u;
        colorStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        BR_REQUIRE_HR(device_->CreateTexture2D(&colorStagingDesc, nullptr, colorStaging_.put()),
                      "CreateTexture2D(colorStaging)");

        // Offscreen D32F depth target + staging readback.
        D3D11_TEXTURE2D_DESC depthDesc{};
        depthDesc.Width = kWidth;
        depthDesc.Height = kHeight;
        depthDesc.MipLevels = 1u;
        depthDesc.ArraySize = 1u;
        depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depthDesc.SampleDesc.Count = 1u;
        depthDesc.Usage = D3D11_USAGE_DEFAULT;
        depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        BR_REQUIRE_HR(device_->CreateTexture2D(&depthDesc, nullptr, depthTex_.put()),
                      "CreateTexture2D(depth)");

        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = depthDesc.Format;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        BR_REQUIRE_HR(device_->CreateDepthStencilView(depthTex_.get(), &dsvDesc, dsv_.put()),
                      "CreateDepthStencilView");

        D3D11_TEXTURE2D_DESC depthStagingDesc = depthDesc;
        depthStagingDesc.Usage = D3D11_USAGE_STAGING;
        depthStagingDesc.BindFlags = 0u;
        depthStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hasDepthStaging_ =
            SUCCEEDED(device_->CreateTexture2D(&depthStagingDesc, nullptr, depthStaging_.put())) &&
            static_cast<bool>(depthStaging_);

        // 1x1 white RGBA8 texture so vertex RGB controls the exact base color.
        const std::array<std::uint8_t, 4> whitePixel{255u, 255u, 255u, 255u};
        D3D11_TEXTURE2D_DESC texDesc{};
        texDesc.Width = 1u;
        texDesc.Height = 1u;
        texDesc.MipLevels = 1u;
        texDesc.ArraySize = 1u;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1u;
        texDesc.Usage = D3D11_USAGE_IMMUTABLE;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = whitePixel.data();
        initData.SysMemPitch = 4u;
        BR_REQUIRE_HR(device_->CreateTexture2D(&texDesc, &initData, whiteTex_.put()),
                      "CreateTexture2D(white)");

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = texDesc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1u;
        BR_REQUIRE_HR(device_->CreateShaderResourceView(whiteTex_.get(), &srvDesc, whiteSrv_.put()),
                      "CreateShaderResourceView(white)");
    }

    void clear(const std::array<float, 4>& clearRgba = kClearColor) {
        clearWithDepth(clearRgba, 1.0f);
    }

    void clearWithDepth(const std::array<float, 4>& clearRgba, float clearDepth) {
        context_->ClearRenderTargetView(rtv_.get(), clearRgba.data());
        context_->ClearDepthStencilView(dsv_.get(), D3D11_CLEAR_DEPTH, clearDepth, 0u);
    }

    pp::d3d11::OffscreenPassTarget makeBaseTarget() const noexcept {
        pp::d3d11::OffscreenPassTarget target{};
        target.colorTarget = rtv_.get();
        target.depthTarget = dsv_.get();
        target.viewport = pp::Viewport{
            0.f,
            0.f,
            static_cast<float>(kWidth),
            static_cast<float>(kHeight),
            0.f,
            1.f,
        };
        return target;
    }

    HRESULT submit(const pp::d3d11::OffscreenPassTarget& target, const pp::DrawBatch& batch) noexcept {
        return renderer_.submitBatch(target, batch, whiteSrv_.get());
    }

    HRESULT drawBoundarySky(const pp::d3d11::OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith) noexcept {
        return renderer_.drawBoundarySky(target, zenith);
    }

    HRESULT drawBoundarySky(const pp::d3d11::OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float horizonY) noexcept {
        return renderer_.drawBoundarySky(target, zenith, horizonY);
    }

    HRESULT drawBoundarySky(const pp::d3d11::OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float pitchRadians,
                            float verticalFovRadians) noexcept {
        return renderer_.drawBoundarySky(target, zenith, pitchRadians, verticalFovRadians);
    }

    FrameReadback readback() {
        FrameReadback frame{};
        frame.color.resize(static_cast<std::size_t>(kWidth) * kHeight);

        context_->CopyResource(colorStaging_.get(), colorTex_.get());
        D3D11_MAPPED_SUBRESOURCE colorMapped{};
        BR_REQUIRE_HR(context_->Map(colorStaging_.get(), 0u, D3D11_MAP_READ, 0u, &colorMapped),
                      "Map(colorStaging)");
        {
            MappedResourceGuard guard(context_.get(), colorStaging_.get(), 0u);
            BR_REQUIRE(colorMapped.pData != nullptr);
            for (std::uint32_t y = 0u; y < kHeight; ++y) {
                const auto* row =
                    static_cast<const std::uint8_t*>(colorMapped.pData) +
                    static_cast<std::size_t>(y) * colorMapped.RowPitch;
                for (std::uint32_t x = 0u; x < kWidth; ++x) {
                    const std::size_t src = static_cast<std::size_t>(x) * 4u;
                    frame.color[static_cast<std::size_t>(y) * kWidth + x] = {
                        row[src + 0u],
                        row[src + 1u],
                        row[src + 2u],
                        row[src + 3u],
                    };
                }
            }
        }

        if (hasDepthStaging_) {
            context_->CopyResource(depthStaging_.get(), depthTex_.get());
            D3D11_MAPPED_SUBRESOURCE depthMapped{};
            if (SUCCEEDED(context_->Map(depthStaging_.get(), 0u, D3D11_MAP_READ, 0u, &depthMapped)) &&
                depthMapped.pData != nullptr) {
                MappedResourceGuard guard(context_.get(), depthStaging_.get(), 0u);
                frame.depth.resize(static_cast<std::size_t>(kWidth) * kHeight);
                for (std::uint32_t y = 0u; y < kHeight; ++y) {
                    const auto* row = reinterpret_cast<const float*>(
                        static_cast<const std::uint8_t*>(depthMapped.pData) +
                        static_cast<std::size_t>(y) * depthMapped.RowPitch);
                    for (std::uint32_t x = 0u; x < kWidth; ++x) {
                        frame.depth[static_cast<std::size_t>(y) * kWidth + x] = row[x];
                    }
                }
                frame.hasDepth = true;
            }
        }

        return frame;
    }

private:
    ComRef<ID3D11Device> device_;
    ComRef<ID3D11DeviceContext> context_;
    pp::d3d11::D3D11Renderer renderer_;
    ComRef<ID3D11Texture2D> colorTex_;
    ComRef<ID3D11RenderTargetView> rtv_;
    ComRef<ID3D11Texture2D> colorStaging_;
    ComRef<ID3D11Texture2D> depthTex_;
    ComRef<ID3D11DepthStencilView> dsv_;
    ComRef<ID3D11Texture2D> depthStaging_;
    bool hasDepthStaging_ = false;
    ComRef<ID3D11Texture2D> whiteTex_;
    ComRef<ID3D11ShaderResourceView> whiteSrv_;
};

pp::Point addScaled(pp::Point base, pp::Point dir, float s) noexcept {
    return pp::Point{
        base.x + dir.x * s,
        base.y + dir.y * s,
        base.z + dir.z * s,
    };
}

pp::CameraMatrices makeTestCamera(pp::Point eye,
                                  pp::Point lookDirection,
                                  float nearPlane = 1.f,
                                  float farPlane = 1000.f) {
    pp::CameraPose pose{};
    pose.eye = eye;
    pose.lookDirection = lookDirection;
    pose.up = pp::Point{0.f, 1.f, 0.f};
    pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(kPi * 0.5); // tan(fov/2) == 1.0
    persp.aspectRatio = static_cast<float>(kWidth) / static_cast<float>(kHeight); // 1.0
    persp.nearPlane = nearPlane;
    persp.farPlane = farPlane;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    return pp::buildCameraMatrices(pose, persp);
}

// Exact world XYZ at pixel center (px + 0.5, py + 0.5) on the plane dot(P - eye, forward) == depth
// for verticalFovRadians == pi/2 and aspectRatio == 1.0 (xScale == 1, yScale == 1).
pp::Point pixelCenterWorldOnDepthPlane(pp::Point eye,
                                       const pp::CameraBasis& basis,
                                       float depth,
                                       std::uint32_t px,
                                       std::uint32_t py) noexcept {
    const double ndcX = ((static_cast<double>(px) + 0.5) / static_cast<double>(kWidth)) * 2.0 - 1.0;
    const double ndcY = 1.0 - ((static_cast<double>(py) + 0.5) / static_cast<double>(kHeight)) * 2.0;
    const double d = static_cast<double>(depth);
    return pp::Point{
        static_cast<float>(static_cast<double>(eye.x) +
                           static_cast<double>(basis.forward.x) * d +
                           static_cast<double>(basis.right.x) * (ndcX * d) +
                           static_cast<double>(basis.up.x) * (ndcY * d)),
        static_cast<float>(static_cast<double>(eye.y) +
                           static_cast<double>(basis.forward.y) * d +
                           static_cast<double>(basis.right.y) * (ndcX * d) +
                           static_cast<double>(basis.up.y) * (ndcY * d)),
        static_cast<float>(static_cast<double>(eye.z) +
                           static_cast<double>(basis.forward.z) * d +
                           static_cast<double>(basis.right.z) * (ndcX * d) +
                           static_cast<double>(basis.up.z) * (ndcY * d)),
    };
}

pp::DrawBatch makeWorldQuadBatch(const std::array<pp::Point, 4>& corners,
                                 const Rgb8& rgb,
                                 const pp::Matrix& viewProjection,
                                 const pp::FogParams& batchFog) {
    pp::DrawBatch batch{};
    batch.source = pp::BatchSourceKind::Custom;
    batch.texture = pp::TextureRef{1u, true, "synthetic_white"};
    batch.world = pp::identityMatrix();
    batch.viewProjection = viewProjection;
    batch.fog = batchFog;

    batch.state.addressU = pp::AddressMode::Clamp;
    batch.state.addressV = pp::AddressMode::Clamp;
    batch.state.filter = pp::FilterMode::Point;
    batch.state.alpha = pp::AlphaMode::Opaque;
    batch.state.depth = pp::DepthMode::ReadWrite;
    batch.state.cull = pp::CullMode::None;
    batch.state.frontCounterClockwise = false;
    batch.state.colorOrder = pp::ColorChannelOrder::Rgb;
    batch.state.vertexColor = pp::VertexColorMode::ModulateRgb;

    const std::array<std::array<float, 2>, 4> uvs{{
        {0.f, 1.f},
        {1.f, 1.f},
        {1.f, 0.f},
        {0.f, 0.f},
    }};
    batch.vertices.reserve(4u);
    for (std::size_t i = 0u; i < 4u; ++i) {
        pp::SceneVertex v{};
        v.position = corners[i];
        v.u = uvs[i][0];
        v.v = uvs[i][1];
        v.color = rgb;
        v.alpha = 255u;
        batch.vertices.push_back(v);
    }
    batch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return batch;
}

pp::DrawBatch makeCameraFacingQuad(pp::Point eye,
                                   const pp::CameraMatrices& cam,
                                   float depth,
                                   float halfWidth,
                                   float halfHeight,
                                   const Rgb8& rgb,
                                   const pp::FogParams& batchFog) {
    const pp::Point center = addScaled(eye, cam.basis.forward, depth);
    const std::array<pp::Point, 4> corners{{
        addScaled(addScaled(center, cam.basis.right, -halfWidth), cam.basis.up, -halfHeight),
        addScaled(addScaled(center, cam.basis.right, +halfWidth), cam.basis.up, -halfHeight),
        addScaled(addScaled(center, cam.basis.right, +halfWidth), cam.basis.up, +halfHeight),
        addScaled(addScaled(center, cam.basis.right, -halfWidth), cam.basis.up, +halfHeight),
    }};
    return makeWorldQuadBatch(corners, rgb, cam.viewProjection, batchFog);
}

pp::BoundaryFogPolicy makeSquarePolicy(float halfExtent = 500.f,
                                       bool clockwise = false,
                                       const std::array<float, 3>& fogColor = kPolicyFogColor) {
    std::vector<pp::BoundaryPoint2D> verts = {
        {-halfExtent, -halfExtent},
        {halfExtent, -halfExtent},
        {halfExtent, halfExtent},
        {-halfExtent, halfExtent},
    };
    if (clockwise) {
        std::reverse(verts.begin(), verts.end());
    }
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::BoundaryFogRange{40.f, 100.f, 150.f};
    cfg.custom = pp::BoundaryFogRange{200.f, 360.f, 440.f};
    cfg.color = fogColor;
    cfg.blendWidth = 100.f;
    return pp::BoundaryFogPolicy(pp::BoundaryZonePolygon(std::move(verts)), cfg, 60.f);
}

void testContractDefaultsAndInvalidCamera(WarpHarness& harness) {
    const pp::d3d11::OffscreenPassTarget defaults{};
    BR_REQUIRE(defaults.boundaryFog == nullptr);
    BR_REQUIRE(defaults.cameraXZ.x == 0.f && defaults.cameraXZ.y == 0.f);

    const pp::BoundaryFogPolicy policy = makeSquarePolicy();
    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
    const pp::DrawBatch quad = makeCameraFacingQuad(
        eye, cam, 50.f, 60.f, 60.f, kGeomRgb, pp::FogParams{});

    pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    target.boundaryFog = &policy;
    target.cameraXZ = pp::BoundaryPoint2D{std::numeric_limits<float>::quiet_NaN(), 0.f};
    BR_REQUIRE(FAILED(harness.submit(target, quad)));

    target.cameraXZ = pp::BoundaryPoint2D{0.f, std::numeric_limits<float>::infinity()};
    BR_REQUIRE(FAILED(harness.submit(target, quad)));
}

void testWallVsInteriorSingleQuadAndBothAxes(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);

    // Part A: Single quad crossing +X boundary (x = 500) while camera is deep inside
    // (boundaryDistance = 105 > blendWidth 100 -> full extended custom view {200, 360, 440}).
    // Quad is at depth 130 (< custom.fogStart 200 even at corners), so view fog is 0 everywhere.
    // Aggressive decoy lime-green batch.fog must be overridden by target.boundaryFog.
    {
        const pp::Point eye{395.f, 0.f, -130.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(camXZ);
        BR_REQUIRE(view.blendFactor == 1.f);
        BR_REQUIRE(view.fog.start == 200.f && view.fog.end == 360.f && view.farClip == 440.f);

        const float depth = 130.f;
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
        const pp::FogParams decoyBatchFog{true, 1.f, 2.f, kLegacyFogColor};
        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 1.1f, depth * 1.1f, kGeomRgb, decoyBatchFog);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), "submit(+X wall quad)");

        const FrameReadback frame = harness.readback();
        const std::uint32_t rowY = kHeight / 2u;

        // Verify per-pixel match across interior, smooth wall transition, boundary, and exterior.
        std::uint8_t prevBlue = 0u;
        bool sawInterior = false;
        bool sawMidRamp = false;
        bool sawExterior = false;
        for (std::uint32_t px = 16u; px <= 248u; px += 2u) {
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
            const pp::BoundaryPoint2D worldXZ{wp.x, wp.z};
            const float expectedOpacity = policy.evaluateCombinedFogOpacity(camXZ, depth, worldXZ);
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, expectedOpacity);
            const Rgba8 actual = frame.pixel(px, rowY);

            const int tol = (expectedOpacity == 0.f || expectedOpacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(actual, expected, tol,
                          "PartA +X quad px=" + std::to_string(px) +
                              " x=" + std::to_string(wp.x));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) < 1.f);
            }

            if (px > 16u) {
                // Blue rises monotonically from geometry (26) to policy fog (230) moving toward +X wall.
                BR_REQUIRE(static_cast<int>(actual[2]) + 1 >= static_cast<int>(prevBlue));
            }
            prevBlue = actual[2];

            if (expectedOpacity == 0.f && wp.x > 400.f) {
                sawInterior = true;
            }
            if (expectedOpacity > 0.35f && expectedOpacity < 0.65f) {
                sawMidRamp = true;
            }
            if (expectedOpacity == 1.f && wp.x > 505.f) {
                sawExterior = true;
            }
        }
        BR_REQUIRE(sawInterior && sawMidRamp && sawExterior);
    }

    // Part B: Single quad crossing +Z boundary (z = 500) with camera looking along +X,
    // confirming world Z maps to BoundaryPoint2D::y and disabled batch.fog is overridden.
    {
        const pp::Point eye{-130.f, 0.f, 395.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 1.f);

        const float depth = 130.f;
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{1.f, 0.f, 0.f});
        const pp::FogParams disabledBatchFog{false, 0.f, 1.f, kLegacyFogColor};
        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 1.1f, depth * 1.1f, kGeomRgb, disabledBatchFog);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), "submit(+Z wall quad)");

        const FrameReadback frame = harness.readback();
        const std::uint32_t rowY = kHeight / 2u;

        bool sawInteriorZ = false;
        bool sawMidRampZ = false;
        bool sawExteriorZ = false;
        for (std::uint32_t px = 8u; px <= 240u; px += 4u) {
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
            const pp::BoundaryPoint2D worldXZ{wp.x, wp.z};
            const float expectedOpacity = policy.evaluateCombinedFogOpacity(camXZ, depth, worldXZ);
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, expectedOpacity);
            const int tol = (expectedOpacity == 0.f || expectedOpacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(px, rowY), expected, tol,
                          "PartB +Z quad px=" + std::to_string(px) +
                              " z=" + std::to_string(wp.z));
            if (expectedOpacity == 0.f && wp.z < 435.f) {
                sawInteriorZ = true;
            }
            if (expectedOpacity > 0.35f && expectedOpacity < 0.65f) {
                sawMidRampZ = true;
            }
            if (expectedOpacity == 1.f && wp.z > 505.f) {
                sawExteriorZ = true;
            }
        }
        BR_REQUIRE(sawInteriorZ && sawMidRampZ && sawExteriorZ);
    }

    // Part C: Extended view with partial linear view fog (0.50 at d = 280) combined with the
    // mandatory polygon wall (wall ramp > 0.50 and exterior wall == 1.0 must dominate view fog).
    {
        const pp::Point eye{390.f, 0.f, -280.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 1.f);

        const float depth = 280.f; // midpoint of custom [200, 360] -> linear view fog == 0.50
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 1.1f, depth * 1.1f, kGeomRgb, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), "submit(combined view+wall quad)");

        const FrameReadback frame = harness.readback();
        const std::uint32_t rowY = kHeight / 2u;

        // Interior center pixel (wall == 0, viewFog == 0.50).
        {
            const std::uint32_t px = 128u;
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
            const float opacity = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
            BR_REQUIRE(std::abs(opacity - 0.5f) < 1e-4f);
            BR_EXPECT_RGB(frame.pixel(px, rowY),
                          expectedFoggedRgb(kGeomRgb, kPolicyFogColor, opacity),
                          4,
                          "PartC interior view-fog midpoint");
        }
        // Upper wall ramp pixel near boundary (wall ~ 0.90 > viewFog 0.50).
        {
            const std::uint32_t px = 171u;
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
            const float wallOp = policy.evaluateWallOpacity({wp.x, wp.z}).opacity;
            const float combined = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
            BR_REQUIRE(wallOp > 0.80f && wallOp < 0.98f && combined == wallOp);
            BR_EXPECT_RGB(frame.pixel(px, rowY),
                          expectedFoggedRgb(kGeomRgb, kPolicyFogColor, combined),
                          4,
                          "PartC wall ramp dominates partial view fog");
        }
        // Exterior pixel beyond boundary (wall == 1.0 even though extended viewFog is 0.50).
        {
            const std::uint32_t px = 192u;
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
            BR_REQUIRE(policy.evaluateWallOpacity({wp.x, wp.z}).opacity == 1.f);
            BR_EXPECT_RGB(frame.pixel(px, rowY),
                          expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f),
                          2,
                          "PartC exterior wall fully opaque under extended view");
        }
    }
}

void testConcavePolygonBayPerPixel(WarpHarness& harness) {
    // Concave U-shape: exterior bay occupies x in (180, 320), z in (180, 500].
    const pp::BoundaryZonePolygon uPoly({
        {0.f, 0.f},
        {500.f, 0.f},
        {500.f, 500.f},
        {320.f, 500.f},
        {320.f, 180.f},
        {180.f, 180.f},
        {180.f, 500.f},
        {0.f, 500.f},
    });
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::BoundaryFogRange{40.f, 100.f, 150.f};
    cfg.custom = pp::BoundaryFogRange{350.f, 500.f, 600.f};
    cfg.color = kPolicyFogColor;
    cfg.blendWidth = 70.f;
    const pp::BoundaryFogPolicy policy(uPoly, cfg, 40.f);

    // Camera deep in bottom bar: distance 90 > blendWidth 70 -> extended custom view.
    const pp::Point eye{250.f, 0.f, 90.f};
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 1.f);

    // Single quad at z = 300 (d = 210 < custom.fogStart 350) whose 4 corners are ALL deep
    // inside the left/right arms (x = 80 and x = 420 -> wallOpacity == 0 at every vertex!),
    // while the middle spans straight across the exterior bay.
    const float depth = 210.f;
    const float quadZ = eye.z + depth;
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
    BR_REQUIRE(policy.evaluateWallOpacity({80.f, quadZ}).opacity == 0.f);
    BR_REQUIRE(policy.evaluateWallOpacity({420.f, quadZ}).opacity == 0.f);

    const std::array<pp::Point, 4> corners{{
        {80.f, -180.f, quadZ},
        {420.f, -180.f, quadZ},
        {420.f, 180.f, quadZ},
        {80.f, 180.f, quadZ},
    }};
    const pp::DrawBatch quad = makeWorldQuadBatch(corners, kGeomRgb, cam.viewProjection, pp::FogParams{});

    harness.clear();
    pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    target.boundaryFog = &policy;
    target.cameraXZ = camXZ;
    BR_REQUIRE_HR(harness.submit(target, quad), "submit(concave U-shape bay quad)");

    const FrameReadback frame = harness.readback();
    const std::uint32_t rowY = kHeight / 2u;

    // Outside the quad horizontally should still be clear magenta.
    BR_EXPECT_RGB(frame.pixel(4u, rowY), kClearRgb, 2, "concave quad left clear margin");

    // Sample left arm (interior), left bay ramp, bay center (exterior), right bay ramp, right arm (interior).
    const std::array<std::uint32_t, 5> sampleXs{{32u, 73u, 128u, 182u, 223u}};
    for (std::uint32_t px : sampleXs) {
        const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
        const float expectedOpacity = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
        const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, expectedOpacity);
        const int tol = (expectedOpacity == 0.f || expectedOpacity == 1.f) ? 2 : 4;
        BR_EXPECT_RGB(frame.pixel(px, rowY), expected, tol,
                      "concave bay px=" + std::to_string(px) + " x=" + std::to_string(wp.x));
    }

    // Explicitly verify the exact contrast: both arms un-fogged, bay center 100% policy fogged.
    BR_EXPECT_RGB(frame.pixel(32u, rowY), kGeomRgb, 2, "concave left arm un-fogged");
    BR_EXPECT_RGB(frame.pixel(128u, rowY),
                  expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f),
                  2,
                  "concave exterior bay fully fogged");
    BR_EXPECT_RGB(frame.pixel(223u, rowY), kGeomRgb, 2, "concave right arm un-fogged");
}

void testViewExtensionAndFarClipProgression(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;

    auto renderInteriorQuadAtDepth = [&](pp::BoundaryPoint2D camXZ,
                                         float depth,
                                         bool expectClipped,
                                         const std::string& label) {
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        // Ensure the sampled center pixel is deep inside the polygon so wall opacity is 0.
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);

        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), label.c_str());

        const FrameReadback frame = harness.readback();
        if (expectClipped) {
            BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, label + " (expected shader farClip)");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) == 1.f);
            }
        } else {
            const float opacity = policy.evaluateCombinedFogOpacity(
                camXZ, depth, {centerWorld.x, centerWorld.z});
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, opacity);
            const int tol = (opacity == 0.f || opacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(cx, cy), expected, tol, label);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
            }
        }
    };

    // 1. Camera on boundary (z = -500 -> original {40, 100, 150}):
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -500.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(boundaryCam);
        BR_REQUIRE(view.blendFactor == 0.f && view.farClip == 150.f);

        renderInteriorQuadAtDepth(boundaryCam, 70.f, false, "boundary cam d=70 (50% fog)");
        renderInteriorQuadAtDepth(boundaryCam, 125.f, false, "boundary cam d=125 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(boundaryCam, 180.f, true, "boundary cam d=180 (clipped > 150)");
    }

    // 2. Camera outside boundary (z = -540 -> exterior clamped to original {40, 100, 150}):
    {
        const pp::BoundaryPoint2D exteriorCam{0.f, -540.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(exteriorCam);
        BR_REQUIRE(view.blendFactor == 0.f && view.farClip == 150.f);

        renderInteriorQuadAtDepth(exteriorCam, 125.f, false, "exterior cam d=125 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(exteriorCam, 180.f, true, "exterior cam d=180 (clipped > 150)");
    }

    // 3. Camera at mid-transition (z = -450, boundaryDistance = 50 -> blendFactor = 0.5, {120, 230, 295}):
    {
        const pp::BoundaryPoint2D midCam{0.f, -450.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(midCam);
        BR_REQUIRE(std::abs(view.blendFactor - 0.5f) < 1e-5f);
        BR_REQUIRE(std::abs(view.farClip - 295.f) < 1e-4f);

        renderInteriorQuadAtDepth(midCam, 175.f, false, "transition cam d=175 (extended & 50% fog)");
        renderInteriorQuadAtDepth(midCam, 260.f, false, "transition cam d=260 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(midCam, 340.f, true, "transition cam d=340 (clipped > 295)");
    }

    // 4. Camera deep inside interior (z = -350, boundaryDistance = 150 -> custom {200, 360, 440}):
    {
        const pp::BoundaryPoint2D deepCam{0.f, -350.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(deepCam);
        BR_REQUIRE(view.blendFactor == 1.f && view.farClip == 440.f);

        renderInteriorQuadAtDepth(deepCam, 125.f, false, "deep cam d=125 (extended 0% fog)");
        renderInteriorQuadAtDepth(deepCam, 280.f, false, "deep cam d=280 (extended 50% fog)");
        renderInteriorQuadAtDepth(deepCam, 400.f, false, "deep cam d=400 (extended 100% fog, unclipped)");
        renderInteriorQuadAtDepth(deepCam, 500.f, true, "deep cam d=500 (clipped > 440)");
    }
}

void testNullResetPreservesLegacyPath(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;

    // Camera outside polygon looking outward so all geometry is in exterior XZ.
    const pp::Point eye{600.f, 0.f, 600.f};
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);

    // Step 1: Activate boundary fog on the renderer and confirm clipping at d = 500 and wall at d = 100.
    {
        const pp::DrawBatch farQuad = makeCameraFacingQuad(
            eye, cam, 500.f, 200.f, 200.f, kGeomRgb, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, farQuad), "pre-reset boundary clip");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, "pre-reset far quad clipped");
    }
    {
        const pp::DrawBatch nearExteriorQuad = makeCameraFacingQuad(
            eye, cam, 100.f, 60.f, 60.f, kGeomRgb, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, nearExteriorQuad), "pre-reset exterior wall");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f),
                      2,
                      "pre-reset exterior quad fully fogged by policy");
    }

    // Step 2: Reset target.boundaryFog = nullptr on the same renderer -> legacy fog disabled.
    // Quad at exterior XZ and d = 500 (> both original.farClip and custom.farClip) must render
    // unclipped and un-fogged as pure geometry color.
    {
        const pp::FogParams legacyOff{false, 0.f, 1.f, kLegacyFogColor};
        const pp::DrawBatch farQuad = makeCameraFacingQuad(
            eye, cam, 500.f, 200.f, 200.f, kGeomRgb, legacyOff);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, farQuad), "null-reset legacy fog disabled");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy), kGeomRgb, 2,
                      "null-reset exterior far quad renders unclipped & un-fogged");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
        }
    }

    // Step 3: Still with target.boundaryFog = nullptr -> legacy batch fog enabled.
    // Must honor batch.fog range/color (50% lime green at d = 500) without wall fog or policy color.
    {
        const pp::FogParams legacyOn{true, 400.f, 600.f, kLegacyFogColor};
        const pp::DrawBatch farQuad = makeCameraFacingQuad(
            eye, cam, 500.f, 200.f, 200.f, kGeomRgb, legacyOn);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, farQuad), "null-reset legacy fog enabled");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kLegacyFogColor, 0.5f),
                      3,
                      "null-reset legacy batch fog range and color");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
        }
    }

    // Step 4: Re-enable boundaryFog on the same renderer after null reset.
    {
        const pp::Point deepEye{0.f, 0.f, -350.f}; // deep interior -> custom farClip 440
        const pp::CameraMatrices deepCam = makeTestCamera(deepEye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::DrawBatch farQuad = makeCameraFacingQuad(
            deepEye, deepCam, 500.f, 200.f, 200.f, kGeomRgb, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = pp::BoundaryPoint2D{deepEye.x, deepEye.z};
        BR_REQUIRE_HR(harness.submit(target, farQuad), "re-enable boundary clip");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, "re-enabled boundary farClip clips d=500");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(cx, cy) == 1.f);
        }
    }
    {
        const pp::DrawBatch nearExteriorQuad = makeCameraFacingQuad(
            eye, cam, 100.f, 60.f, 60.f, kGeomRgb, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, nearExteriorQuad), "re-enable exterior wall");
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f),
                      2,
                      "re-enabled exterior wall fogs d=100");
    }
}

void testClockwisePolygonAndPolicySwap(WarpHarness& harness) {
    // Reversed CW winding and distinct warm amber fog color on the same renderer.
    const pp::BoundaryFogPolicy cwPolicy = makeSquarePolicy(500.f, true, kAltPolicyFogColor);
    const pp::Point eye{395.f, 0.f, -130.f};
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    const float depth = 130.f;
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
    const pp::DrawBatch quad = makeCameraFacingQuad(
        eye, cam, depth, depth * 1.1f, depth * 1.1f, kGeomRgb, pp::FogParams{});

    harness.clear();
    pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    target.boundaryFog = &cwPolicy;
    target.cameraXZ = camXZ;
    BR_REQUIRE_HR(harness.submit(target, quad), "submit(CW policy swap)");

    const FrameReadback frame = harness.readback();
    const std::uint32_t rowY = kHeight / 2u;

    for (std::uint32_t px : std::array<std::uint32_t, 3>{{64u, 201u, 240u}}) {
        const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, rowY);
        const float expectedOpacity = cwPolicy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
        const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kAltPolicyFogColor, expectedOpacity);
        const int tol = (expectedOpacity == 0.f || expectedOpacity == 1.f) ? 2 : 4;
        BR_EXPECT_RGB(frame.pixel(px, rowY), expected, tol,
                      "CW policy swap px=" + std::to_string(px));
    }
}

void testMultiBatchDepthCoherenceWithBoundaryWall(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const pp::Point eye{0.f, 0.f, 380.f}; // boundaryDistance = 120 > 100 -> extended custom {200, 360, 440}
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);

    // Near interior quad at d = 50 (worldZ = 430 -> d_wall = 70 > 60 -> wall = 0, viewFog = 0).
    // Covers central region of the viewport in distinct yellow color.
    const pp::DrawBatch nearInterior = makeCameraFacingQuad(
        eye, cam, 50.f, 20.f, 20.f, kAltGeomRgb, pp::FogParams{});

    // Farther exterior quad at d = 140 (worldZ = 520 -> exterior -> wall = 1.0, unclipped < 440).
    // Covers full viewport behind the near quad.
    const pp::DrawBatch farExterior = makeCameraFacingQuad(
        eye, cam, 140.f, 150.f, 150.f, kGeomRgb, pp::FogParams{});

    harness.clear();
    pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    target.boundaryFog = &policy;
    target.cameraXZ = camXZ;
    // Submit closer interior quad FIRST, farther exterior wall quad SECOND to verify depth test.
    BR_REQUIRE_HR(harness.submit(target, nearInterior), "submit(near interior)");
    BR_REQUIRE_HR(harness.submit(target, farExterior), "submit(far exterior)");

    const FrameReadback frame = harness.readback();
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;

    // Center pixel must remain the closer un-fogged yellow interior quad.
    BR_EXPECT_RGB(frame.pixel(cx, cy), kAltGeomRgb, 2, "depth coherence: near interior in front of wall");
    // Outer pixel (outside near quad) must show the farther exterior quad at 100% policy fog.
    BR_EXPECT_RGB(frame.pixel(20u, cy),
                  expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f),
                  2,
                  "depth coherence: far exterior wall around near interior");
}

pp::Matrix makeTranslationMatrix(float tx, float ty, float tz) noexcept {
    return pp::Matrix{{
        {1.f, 0.f, 0.f, 0.f},
        {0.f, 1.f, 0.f, 0.f},
        {0.f, 0.f, 1.f, 0.f},
        {tx,  ty,  tz,  1.f},
    }};
}

pp::Matrix makeRotateY90ScaleTranslateMatrix(float scale, float tx, float ty, float tz) noexcept {
    // Row-vector affine transform:
    //   world.x = scale * local.z + tx
    //   world.y = scale * local.y + ty
    //   world.z = -scale * local.x + tz
    return pp::Matrix{{
        {0.f,   0.f,   -scale, 0.f},
        {0.f,   scale, 0.f,    0.f},
        {scale, 0.f,   0.f,    0.f},
        {tx,    ty,    tz,     1.f},
    }};
}

pp::DrawBatch makeTransformedQuadBatch(const std::array<pp::Point, 4>& localCorners,
                                       const pp::Matrix& world,
                                       const Rgb8& rgb,
                                       const pp::Matrix& viewProjection,
                                       const pp::FogParams& batchFog) {
    pp::DrawBatch batch = makeWorldQuadBatch(localCorners, rgb, viewProjection, batchFog);
    batch.world = world;
    return batch;
}

void testTranslatedWorldNonzeroInteriorVsOutwardWallAndOrdinaryRestore(WarpHarness& harness) {
    // Nonzero shifted square polygon: origin (0, 0) is strictly exterior.
    const pp::BoundaryZonePolygon shiftedPoly({
        {1000.f, 600.f},
        {2000.f, 600.f},
        {2000.f, 1600.f},
        {1000.f, 1600.f},
    });
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::BoundaryFogRange{40.f, 100.f, 150.f};
    cfg.custom = pp::BoundaryFogRange{200.f, 360.f, 440.f};
    cfg.color = kPolicyFogColor;
    cfg.blendWidth = 100.f;
    const pp::BoundaryFogPolicy policy(shiftedPoly, cfg, 60.f);
    BR_REQUIRE(policy.evaluateWallOpacity({0.f, 0.f}).opacity == 1.f);

    const std::uint32_t rowY = kHeight / 2u;
    const pp::FogParams decoyBatchFog{true, 1.f, 2.f, kLegacyFogColor};

    // Nonzero camera deep inside shifted polygon (distance 120 to z=1600 > blendWidth 100
    // -> extended custom view {200, 360, 440}).
    const pp::Point eye{1500.f, 24.f, 1480.f};
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    const pp::BoundaryViewFogResult view = policy.evaluateViewFog(camXZ);
    BR_REQUIRE(view.region == pp::BoundaryRegion::Interior);
    BR_REQUIRE(view.blendFactor == 1.f);
    BR_REQUIRE(view.fog.start == 200.f && view.fog.end == 360.f && view.farClip == 440.f);

    const pp::CameraMatrices inwardCam = makeTestCamera(eye, pp::Point{0.f, 0.f, -1.f}, 1.f, 1000.f);
    const pp::CameraMatrices outwardCam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const Rgb8 fullPolicyFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);
    const Rgb8 halfPolicyFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 0.5f);

    // Part A: Same nonzero camera and identical depth (d = 160 < custom.fogStart 200),
    // comparing inward interior quad vs outward exterior-wall quad with opposite local-space
    // vs world-space polygon classification via non-identity translated world matrices.
    const float sharedDepth = 160.f;
    const std::array<pp::Point, 4> localExteriorAtOrigin{{
        {-80.f, -80.f, 0.f},
        {80.f, -80.f, 0.f},
        {80.f, 80.f, 0.f},
        {-80.f, 80.f, 0.f},
    }};
    BR_REQUIRE(policy.evaluateWallOpacity({-80.f, 0.f}).opacity == 1.f);
    BR_REQUIRE(policy.evaluateWallOpacity({80.f, 0.f}).opacity == 1.f);

    const std::array<pp::Point, 4> localInteriorQuad{{
        {1270.f, -70.f, 1100.f},
        {1430.f, -70.f, 1100.f},
        {1430.f, 90.f, 1100.f},
        {1270.f, 90.f, 1100.f},
    }};
    BR_REQUIRE(policy.evaluateWallOpacity({1270.f, 1100.f}).opacity == 0.f);
    BR_REQUIRE(policy.evaluateWallOpacity({1430.f, 1100.f}).opacity == 0.f);

    const pp::Matrix inwardWorld = makeTranslationMatrix(1500.f, 24.f, 1320.f);
    const pp::Matrix outwardWorld = makeTranslationMatrix(150.f, 14.f, 540.f);

    // A1: Inward pass (local exterior -> translated deep into interior at worldZ = 1320).
    {
        const pp::DrawBatch inwardBatch = makeTransformedQuadBatch(
            localExteriorAtOrigin, inwardWorld, kGeomRgb, inwardCam.viewProjection, decoyBatchFog);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, inwardBatch), "submit(translated inward interior quad)");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(16u, rowY), kClearRgb, 2, "translated inward left clear margin");
        BR_EXPECT_RGB(frame.pixel(240u, rowY), kClearRgb, 2, "translated inward right clear margin");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(16u, rowY) == 1.f);
            BR_REQUIRE(frame.depthAt(240u, rowY) == 1.f);
        }

        for (std::uint32_t px : std::array<std::uint32_t, 3>{{96u, 128u, 160u}}) {
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, inwardCam.basis, sharedDepth, px, rowY);
            BR_REQUIRE(policy.evaluateCombinedFogOpacity(camXZ, sharedDepth, {wp.x, wp.z}) == 0.f);
            BR_EXPECT_RGB(frame.pixel(px, rowY), kGeomRgb, 2,
                          "translated inward interior pixel px=" + std::to_string(px));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) < 1.f);
            }
        }
    }

    // A2: Outward pass (local interior -> translated beyond outward z=1600 wall to worldZ = 1640).
    {
        const pp::DrawBatch outwardBatch = makeTransformedQuadBatch(
            localInteriorQuad, outwardWorld, kGeomRgb, outwardCam.viewProjection, decoyBatchFog);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, outwardBatch), "submit(translated outward wall quad)");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(16u, rowY), kClearRgb, 2, "translated outward left clear margin");
        BR_EXPECT_RGB(frame.pixel(240u, rowY), kClearRgb, 2, "translated outward right clear margin");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(16u, rowY) == 1.f);
            BR_REQUIRE(frame.depthAt(240u, rowY) == 1.f);
        }

        for (std::uint32_t px : std::array<std::uint32_t, 3>{{96u, 128u, 160u}}) {
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, outwardCam.basis, sharedDepth, px, rowY);
            BR_REQUIRE(policy.evaluateWallOpacity({wp.x, wp.z}).opacity == 1.f);
            BR_REQUIRE(pp::evaluateLinearFogOpacity(view.fog, sharedDepth) == 0.f);
            BR_EXPECT_RGB(frame.pixel(px, rowY), fullPolicyFogRgb, 2,
                          "translated outward exterior wall pixel px=" + std::to_string(px));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) < 1.f);
            }
        }
    }

    // Part B: Single frame containing three non-overlapping translated quads at depths 40, 90, 160
    // (all < custom.fogStart 200): left interior (wall=0), center mid-wall (wall=0.5), right exterior (wall=1).
    const std::array<pp::Point, 4> localBandLeft{{
        {-10.f, -20.f, 0.f},
        {10.f, -20.f, 0.f},
        {10.f, 20.f, 0.f},
        {-10.f, 20.f, 0.f},
    }};
    const std::array<pp::Point, 4> localBandCenter{{
        {-22.5f, -45.f, 0.f},
        {22.5f, -45.f, 0.f},
        {22.5f, 45.f, 0.f},
        {-22.5f, 45.f, 0.f},
    }};
    const std::array<pp::Point, 4> localBandRight{{
        {1310.f, -70.f, 1100.f},
        {1390.f, -70.f, 1100.f},
        {1390.f, 90.f, 1100.f},
        {1310.f, 90.f, 1100.f},
    }};
    const pp::Matrix worldBandLeft = makeTranslationMatrix(1476.f, 24.f, 1520.f);
    const pp::Matrix worldBandCenter = makeTranslationMatrix(1500.f, 24.f, 1570.f);
    const pp::Matrix worldBandRight = makeTranslationMatrix(246.f, 14.f, 540.f);

    {
        const pp::DrawBatch leftBatch = makeTransformedQuadBatch(
            localBandLeft, worldBandLeft, kGeomRgb, outwardCam.viewProjection, decoyBatchFog);
        const pp::DrawBatch centerBatch = makeTransformedQuadBatch(
            localBandCenter, worldBandCenter, kGeomRgb, outwardCam.viewProjection, decoyBatchFog);
        const pp::DrawBatch rightBatch = makeTransformedQuadBatch(
            localBandRight, worldBandRight, kGeomRgb, outwardCam.viewProjection, decoyBatchFog);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, leftBatch), "submit(3-band left interior)");
        BR_REQUIRE_HR(harness.submit(target, centerBatch), "submit(3-band center mid-wall)");
        BR_REQUIRE_HR(harness.submit(target, rightBatch), "submit(3-band right exterior)");

        const FrameReadback frame = harness.readback();
        for (std::uint32_t clearPx : std::array<std::uint32_t, 4>{{8u, 90u, 166u, 248u}}) {
            BR_EXPECT_RGB(frame.pixel(clearPx, rowY), kClearRgb, 2,
                          "3-band boundary clear gap px=" + std::to_string(clearPx));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(clearPx, rowY) == 1.f);
            }
        }

        const pp::Point wpLeft = pixelCenterWorldOnDepthPlane(eye, outwardCam.basis, 40.f, 51u, rowY);
        const pp::Point wpCenter = pixelCenterWorldOnDepthPlane(eye, outwardCam.basis, 90.f, 128u, rowY);
        const pp::Point wpRight = pixelCenterWorldOnDepthPlane(eye, outwardCam.basis, 160.f, 204u, rowY);
        BR_REQUIRE(policy.evaluateCombinedFogOpacity(camXZ, 40.f, {wpLeft.x, wpLeft.z}) == 0.f);
        BR_REQUIRE(std::abs(policy.evaluateCombinedFogOpacity(camXZ, 90.f, {wpCenter.x, wpCenter.z}) - 0.5f) < 1e-4f);
        BR_REQUIRE(policy.evaluateCombinedFogOpacity(camXZ, 160.f, {wpRight.x, wpRight.z}) == 1.f);

        BR_EXPECT_RGB(frame.pixel(51u, rowY), kGeomRgb, 2, "3-band left translated interior");
        BR_EXPECT_RGB(frame.pixel(128u, rowY), halfPolicyFogRgb, 3, "3-band center translated mid-wall");
        BR_EXPECT_RGB(frame.pixel(204u, rowY), fullPolicyFogRgb, 2, "3-band right translated exterior");

        BR_REQUIRE(frame.pixel(51u, rowY)[2] < frame.pixel(128u, rowY)[2]);
        BR_REQUIRE(frame.pixel(128u, rowY)[2] < frame.pixel(204u, rowY)[2]);
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(51u, rowY) < frame.depthAt(128u, rowY));
            BR_REQUIRE(frame.depthAt(128u, rowY) < frame.depthAt(204u, rowY));
            BR_REQUIRE(frame.depthAt(204u, rowY) < 1.f);
        }
    }

    // Part C: Rotated + scaled + translated affine world transform crossing the outward +X wall
    // (x = 2000) from a local YZ-plane quad, plus rejection of non-affine world matrices.
    {
        const pp::Point eyeX{1895.f, 18.f, 1070.f};
        const pp::BoundaryPoint2D camX_XZ{eyeX.x, eyeX.z};
        BR_REQUIRE(policy.evaluateViewFog(camX_XZ).blendFactor == 1.f);

        const float depthX = 130.f;
        const pp::CameraMatrices camX = makeTestCamera(eyeX, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const std::array<pp::Point, 4> localYzQuad{{
            {0.f, -70.f, -70.f},
            {0.f, -70.f, 70.f},
            {0.f, 70.f, 70.f},
            {0.f, 70.f, -70.f},
        }};
        const pp::Matrix affineWorld = makeRotateY90ScaleTranslateMatrix(2.f, 1895.f, 18.f, 1200.f);
        const pp::DrawBatch affineBatch = makeTransformedQuadBatch(
            localYzQuad, affineWorld, kGeomRgb, camX.viewProjection, decoyBatchFog);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camX_XZ;
        BR_REQUIRE_HR(harness.submit(target, affineBatch), "submit(rotated+scaled+translated +X wall)");

        const FrameReadback frame = harness.readback();
        const pp::Point wpIntA = pixelCenterWorldOnDepthPlane(eyeX, camX.basis, depthX, 64u, rowY);
        const pp::Point wpIntB = pixelCenterWorldOnDepthPlane(eyeX, camX.basis, depthX, 128u, rowY);
        const pp::Point wpRamp = pixelCenterWorldOnDepthPlane(eyeX, camX.basis, depthX, 201u, rowY);
        const pp::Point wpExt = pixelCenterWorldOnDepthPlane(eyeX, camX.basis, depthX, 244u, rowY);

        BR_REQUIRE(policy.evaluateCombinedFogOpacity(camX_XZ, depthX, {wpIntA.x, wpIntA.z}) == 0.f);
        BR_REQUIRE(policy.evaluateCombinedFogOpacity(camX_XZ, depthX, {wpIntB.x, wpIntB.z}) == 0.f);
        const float rampOpacity = policy.evaluateCombinedFogOpacity(camX_XZ, depthX, {wpRamp.x, wpRamp.z});
        BR_REQUIRE(rampOpacity > 0.40f && rampOpacity < 0.60f);
        BR_REQUIRE(policy.evaluateCombinedFogOpacity(camX_XZ, depthX, {wpExt.x, wpExt.z}) == 1.f);

        BR_EXPECT_RGB(frame.pixel(64u, rowY), kGeomRgb, 2, "affine +X wall interior px=64");
        BR_EXPECT_RGB(frame.pixel(128u, rowY), kGeomRgb, 2, "affine +X wall interior px=128");
        BR_EXPECT_RGB(frame.pixel(201u, rowY),
                      expectedFoggedRgb(kGeomRgb, kPolicyFogColor, rampOpacity),
                      4,
                      "affine +X wall mid-ramp px=201");
        BR_EXPECT_RGB(frame.pixel(244u, rowY), fullPolicyFogRgb, 2, "affine +X wall exterior px=244");

        // Non-affine world matrices must be rejected while boundaryFog is active.
        pp::DrawBatch nonAffineW = affineBatch;
        nonAffineW.world[3][3] = 2.f;
        BR_REQUIRE(harness.submit(target, nonAffineW) == DXGI_ERROR_UNSUPPORTED);

        pp::DrawBatch nonAffineCol = affineBatch;
        nonAffineCol.world = inwardWorld;
        nonAffineCol.world[0][3] = 0.25f;
        BR_REQUIRE(harness.submit(target, nonAffineCol) == DXGI_ERROR_UNSUPPORTED);
    }

    // Part D: Restore ordinary pass (target.boundaryFog = nullptr) on the same renderer with
    // translated non-identity world transforms.
    const std::array<pp::Point, 4> localFarQuad{{
        {-200.f, -200.f, 0.f},
        {200.f, -200.f, 0.f},
        {200.f, 200.f, 0.f},
        {-200.f, 200.f, 0.f},
    }};
    const pp::Matrix farOutwardWorld = makeTranslationMatrix(1500.f, 24.f, 1980.f); // d = 500 > custom farClip 440

    // D1: Confirm far translated quad is clipped while boundaryFog is enabled.
    {
        const pp::DrawBatch farBatch = makeTransformedQuadBatch(
            localFarQuad, farOutwardWorld, kGeomRgb, outwardCam.viewProjection, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, farBatch), "submit(pre-restore translated far clip)");

        const FrameReadback frame = harness.readback();
        for (std::uint32_t px : std::array<std::uint32_t, 3>{{100u, 128u, 156u}}) {
            BR_EXPECT_RGB(frame.pixel(px, rowY), kClearRgb, 2,
                          "pre-restore translated far quad clipped px=" + std::to_string(px));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) == 1.f);
            }
        }
    }

    // D2a: Ordinary pass (boundaryFog == nullptr, legacy fog disabled) renders the same far
    // translated exterior quad unclipped and un-fogged.
    {
        const pp::FogParams legacyOff{false, 0.f, 1.f, kLegacyFogColor};
        const pp::DrawBatch farBatch = makeTransformedQuadBatch(
            localFarQuad, farOutwardWorld, kGeomRgb, outwardCam.viewProjection, legacyOff);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, farBatch), "submit(restored ordinary far translated quad)");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(16u, rowY), kClearRgb, 2, "ordinary far left clear margin");
        BR_EXPECT_RGB(frame.pixel(240u, rowY), kClearRgb, 2, "ordinary far right clear margin");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(16u, rowY) == 1.f);
            BR_REQUIRE(frame.depthAt(240u, rowY) == 1.f);
        }
        for (std::uint32_t px : std::array<std::uint32_t, 3>{{100u, 128u, 156u}}) {
            BR_EXPECT_RGB(frame.pixel(px, rowY), kGeomRgb, 2,
                          "ordinary far exterior unclipped & un-fogged px=" + std::to_string(px));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) < 1.f);
            }
        }
    }

    // D2b: Ordinary pass (boundaryFog == nullptr, legacy fog disabled) renders all three
    // translated quads (interior, former mid-wall, former exterior) without any wall fog.
    {
        const pp::FogParams legacyOff{false, 0.f, 1.f, kLegacyFogColor};
        const pp::DrawBatch leftBatch = makeTransformedQuadBatch(
            localBandLeft, worldBandLeft, kGeomRgb, outwardCam.viewProjection, legacyOff);
        const pp::DrawBatch centerBatch = makeTransformedQuadBatch(
            localBandCenter, worldBandCenter, kGeomRgb, outwardCam.viewProjection, legacyOff);
        const pp::DrawBatch rightBatch = makeTransformedQuadBatch(
            localBandRight, worldBandRight, kGeomRgb, outwardCam.viewProjection, legacyOff);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, leftBatch), "submit(ordinary 3-band left)");
        BR_REQUIRE_HR(harness.submit(target, centerBatch), "submit(ordinary 3-band center)");
        BR_REQUIRE_HR(harness.submit(target, rightBatch), "submit(ordinary 3-band right)");

        const FrameReadback frame = harness.readback();
        for (std::uint32_t clearPx : std::array<std::uint32_t, 4>{{8u, 90u, 166u, 248u}}) {
            BR_EXPECT_RGB(frame.pixel(clearPx, rowY), kClearRgb, 2,
                          "ordinary 3-band clear gap px=" + std::to_string(clearPx));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(clearPx, rowY) == 1.f);
            }
        }
        BR_EXPECT_RGB(frame.pixel(51u, rowY), kGeomRgb, 2, "ordinary 3-band left un-fogged");
        BR_EXPECT_RGB(frame.pixel(128u, rowY), kGeomRgb, 2, "ordinary 3-band center un-fogged");
        BR_EXPECT_RGB(frame.pixel(204u, rowY), kGeomRgb, 2, "ordinary 3-band right un-fogged");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(51u, rowY) < frame.depthAt(128u, rowY));
            BR_REQUIRE(frame.depthAt(128u, rowY) < frame.depthAt(204u, rowY));
            BR_REQUIRE(frame.depthAt(204u, rowY) < 1.f);
        }
    }

    // D3: Ordinary pass (boundaryFog == nullptr) with legacy batch.fog enabled honors batch.fog
    // range and color (50% lime green at d = 160) on the translated outward exterior quad.
    {
        const pp::FogParams legacyHalfAt160{true, 120.f, 200.f, kLegacyFogColor};
        const pp::DrawBatch outwardLegacyBatch = makeTransformedQuadBatch(
            localInteriorQuad, outwardWorld, kGeomRgb, outwardCam.viewProjection, legacyHalfAt160);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, outwardLegacyBatch),
                      "submit(ordinary translated outward legacy fog)");

        const FrameReadback frame = harness.readback();
        const Rgb8 expectedLegacyHalf = expectedFoggedRgb(kGeomRgb, kLegacyFogColor, 0.5f);
        BR_EXPECT_RGB(frame.pixel(16u, rowY), kClearRgb, 2, "ordinary legacy left clear margin");
        BR_EXPECT_RGB(frame.pixel(240u, rowY), kClearRgb, 2, "ordinary legacy right clear margin");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(16u, rowY) == 1.f);
            BR_REQUIRE(frame.depthAt(240u, rowY) == 1.f);
        }
        for (std::uint32_t px : std::array<std::uint32_t, 3>{{96u, 128u, 160u}}) {
            BR_EXPECT_RGB(frame.pixel(px, rowY), expectedLegacyHalf, 3,
                          "ordinary translated outward legacy 50% fog px=" + std::to_string(px));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, rowY) < 1.f);
            }
        }
    }
}

void testBoundarySkyPixelMathAndSubViewport(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const Rgb8 solidFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);
    const std::array<std::uint32_t, 9> sampleRows{{0u, 16u, 32u, 64u, 96u, 127u, 128u, 192u, 255u}};

    // 1. Deep interior (blendFactor == 1.0): full zenith-to-fog smoothstep gradient above horizon,
    // solid policy fog at/below horizon, alpha == 1, horizontal uniformity.
    {
        const pp::BoundaryPoint2D deepCam{0.f, 0.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(deepCam);
        BR_REQUIRE(view.blendFactor == 1.f);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(interior)");

        const FrameReadback frame = harness.readback();
        std::uint8_t prevGreen = 0u;
        for (std::uint32_t py : sampleRows) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY);
            const int tol = (py >= 128u || py == 0u) ? 2 : 3;
            for (std::uint32_t px : std::array<std::uint32_t, 3>{{8u, 128u, 248u}}) {
                const Rgba8 actual = frame.pixel(px, py);
                BR_EXPECT_RGB(actual, expected, tol,
                              "sky interior px=" + std::to_string(px) + " py=" + std::to_string(py));
                BR_REQUIRE(actual[3] == 255u);
            }
            const std::uint8_t centerGreen = frame.pixel(128u, py)[1];
            if (py > 0u) {
                BR_REQUIRE(static_cast<int>(centerGreen) + 1 >= static_cast<int>(prevGreen));
            }
            prevGreen = centerGreen;
        }
        // Confirm distinct gradient progression from top toward horizon and solid fog below.
        BR_REQUIRE(frame.pixel(128u, 0u)[1] + 40 < frame.pixel(128u, 64u)[1]);
        BR_REQUIRE(frame.pixel(128u, 64u)[1] + 40 < frame.pixel(128u, 128u)[1]);
        BR_EXPECT_RGB(frame.pixel(128u, 128u), solidFogRgb, 2, "sky interior horizon solid fog");
        BR_EXPECT_RGB(frame.pixel(128u, 255u), solidFogRgb, 2, "sky interior bottom solid fog");
    }

    // 2. Blend zone (camXZ = {0, -450} -> boundaryDistance = 50 -> blendFactor == 0.5).
    {
        const pp::BoundaryPoint2D blendCam{0.f, -450.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(blendCam);
        BR_REQUIRE(std::abs(view.blendFactor - 0.5f) < 1e-5f);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = blendCam;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(blend zone)");

        const FrameReadback frame = harness.readback();
        for (std::uint32_t py : sampleRows) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected =
                expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, view.blendFactor, normY);
            const int tol = (py >= 128u) ? 2 : 3;
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, expected, tol, "sky blend zone py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
    }

    // 3. On boundary and exterior (blendFactor == 0.0): entire viewport is full policy fog.
    for (pp::BoundaryPoint2D camXZ : std::array<pp::BoundaryPoint2D, 2>{{{0.f, -500.f}, {0.f, -560.f}}}) {
        BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 0.f);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(boundary/exterior)");

        const FrameReadback frame = harness.readback();
        for (std::uint32_t py : std::array<std::uint32_t, 5>{{0u, 32u, 64u, 128u, 255u}}) {
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, solidFogRgb, 2, "sky boundary/exterior full fog py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
    }

    // 4. Sub-viewport isolation: draws only inside viewport with viewport-normalized y.
    {
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};
        target.viewport = pp::Viewport{64.f, 48.f, 128.f, 128.f, 0.f, 1.f};
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(sub-viewport)");

        const FrameReadback frame = harness.readback();
        const std::array<std::array<std::uint32_t, 2>, 6> outsidePts{{
            {16u, 16u},
            {63u, 100u},
            {192u, 100u},
            {128u, 47u},
            {128u, 176u},
            {240u, 240u},
        }};
        for (const auto& pt : outsidePts) {
            const Rgba8 actual = frame.pixel(pt[0], pt[1]);
            BR_EXPECT_RGB(actual, kClearRgb, 2, "sub-viewport outside untouched");
            BR_REQUIRE(actual[3] == 0u);
        }

        for (std::uint32_t py : std::array<std::uint32_t, 5>{{48u, 80u, 111u, 112u, 175u}}) {
            const float normY = ((static_cast<float>(py) + 0.5f) - 48.f) / 128.f;
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY);
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, expected, 3, "sub-viewport inside py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
    }

    const Rgb8 solidZenithRgb = expectedFoggedRgb(kGeomRgb, kSkyZenithColor, 1.f);
    auto renderInteriorSkyWithHorizon = [&](float horizonY, const char* label) {
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, horizonY), label);
        return harness.readback();
    };
    auto renderInteriorSkyWithPitchFov = [&](float pitchRadians,
                                             float verticalFovRadians,
                                             const char* label) {
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, pitchRadians, verticalFovRadians),
                      label);
        return harness.readback();
    };
    const float halfPiF = static_cast<float>(kPi * 0.5);
    const float atanHalfF = static_cast<float>(std::atan(0.5));

    // 5. Shifted normalized horizons (0.25 and 0.75) shift the smoothstep band and fog floor,
    // and the pitch/FOV overload matches them for pitch = -/+atan(0.5) with vertical FOV = pi/2.
    {
        const std::array<std::uint32_t, 9> rows025{{0u, 16u, 32u, 48u, 63u, 64u, 128u, 192u, 255u}};
        const FrameReadback frame = renderInteriorSkyWithHorizon(0.25f, "drawBoundarySky(horizon=0.25)");
        for (std::uint32_t py : rows025) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY, 0.25f);
            const int tol = (py >= 64u) ? 2 : 3;
            for (std::uint32_t px : std::array<std::uint32_t, 3>{{8u, 128u, 248u}}) {
                const Rgba8 actual = frame.pixel(px, py);
                BR_EXPECT_RGB(actual, expected, tol,
                              "sky horizon=0.25 px=" + std::to_string(px) + " py=" + std::to_string(py));
                BR_REQUIRE(actual[3] == 255u);
            }
        }
        BR_REQUIRE(frame.pixel(128u, 0u)[1] > solidZenithRgb[1] + 40);
        BR_REQUIRE(frame.pixel(128u, 0u)[1] + 40 < solidFogRgb[1]);
        BR_REQUIRE(frame.pixel(128u, 0u)[1] + 30 < frame.pixel(128u, 32u)[1]);
        BR_EXPECT_RGB(frame.pixel(128u, 64u), solidFogRgb, 2, "sky horizon=0.25 row 64 solid fog");
        BR_EXPECT_RGB(frame.pixel(128u, 128u), solidFogRgb, 2, "sky horizon=0.25 row 128 solid fog");
        BR_EXPECT_RGB(frame.pixel(128u, 255u), solidFogRgb, 2, "sky horizon=0.25 row 255 solid fog");

        const FrameReadback pitchFrame = renderInteriorSkyWithPitchFov(
            -atanHalfF, halfPiF, "drawBoundarySky(pitch=-atan(0.5), fov=pi/2)");
        for (std::uint32_t py : rows025) {
            for (std::uint32_t px : std::array<std::uint32_t, 3>{{8u, 128u, 248u}}) {
                const Rgba8 ref = frame.pixel(px, py);
                const Rgba8 actual = pitchFrame.pixel(px, py);
                BR_EXPECT_RGB(actual, (Rgb8{ref[0], ref[1], ref[2]}), 1,
                              "sky pitch=-atan(0.5) vs horizon=0.25 px=" + std::to_string(px) +
                                  " py=" + std::to_string(py));
                BR_REQUIRE(actual[3] == 255u);
            }
        }
    }
    {
        const std::array<std::uint32_t, 9> rows075{{0u, 32u, 63u, 64u, 128u, 160u, 191u, 192u, 255u}};
        const FrameReadback frame = renderInteriorSkyWithHorizon(0.75f, "drawBoundarySky(horizon=0.75)");
        for (std::uint32_t py : rows075) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY, 0.75f);
            const int tol = (py <= 63u || py >= 192u) ? 2 : 3;
            for (std::uint32_t px : std::array<std::uint32_t, 3>{{8u, 128u, 248u}}) {
                const Rgba8 actual = frame.pixel(px, py);
                BR_EXPECT_RGB(actual, expected, tol,
                              "sky horizon=0.75 px=" + std::to_string(px) + " py=" + std::to_string(py));
                BR_REQUIRE(actual[3] == 255u);
            }
        }
        BR_EXPECT_RGB(frame.pixel(128u, 0u), solidZenithRgb, 2, "sky horizon=0.75 top solid zenith");
        BR_EXPECT_RGB(frame.pixel(128u, 63u), solidZenithRgb, 2, "sky horizon=0.75 row 63 solid zenith");
        BR_REQUIRE(frame.pixel(128u, 128u)[1] > solidZenithRgb[1] + 40);
        BR_REQUIRE(frame.pixel(128u, 128u)[1] + 40 < solidFogRgb[1]);
        BR_REQUIRE(frame.pixel(128u, 128u)[1] + 30 < frame.pixel(128u, 160u)[1]);
        BR_EXPECT_RGB(frame.pixel(128u, 192u), solidFogRgb, 2, "sky horizon=0.75 row 192 solid fog");
        BR_EXPECT_RGB(frame.pixel(128u, 255u), solidFogRgb, 2, "sky horizon=0.75 row 255 solid fog");

        const FrameReadback pitchFrame = renderInteriorSkyWithPitchFov(
            atanHalfF, halfPiF, "drawBoundarySky(pitch=+atan(0.5), fov=pi/2)");
        for (std::uint32_t py : rows075) {
            for (std::uint32_t px : std::array<std::uint32_t, 3>{{8u, 128u, 248u}}) {
                const Rgba8 ref = frame.pixel(px, py);
                const Rgba8 actual = pitchFrame.pixel(px, py);
                BR_EXPECT_RGB(actual, (Rgb8{ref[0], ref[1], ref[2]}), 1,
                              "sky pitch=+atan(0.5) vs horizon=0.75 px=" + std::to_string(px) +
                                  " py=" + std::to_string(py));
                BR_REQUIRE(actual[3] == 255u);
            }
        }
    }

    // 6. Offscreen horizons (< 0 above top, > 1 below bottom) are accepted without clamping horizonY.
    {
        const FrameReadback frame = renderInteriorSkyWithHorizon(-0.25f, "drawBoundarySky(horizon=-0.25)");
        for (std::uint32_t py : std::array<std::uint32_t, 5>{{0u, 64u, 128u, 192u, 255u}}) {
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, solidFogRgb, 2, "sky offscreen horizon=-0.25 py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
    }
    {
        const FrameReadback frame = renderInteriorSkyWithHorizon(1.25f, "drawBoundarySky(horizon=1.25)");
        for (std::uint32_t py : std::array<std::uint32_t, 6>{{0u, 64u, 128u, 191u, 224u, 255u}}) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY, 1.25f);
            const int tol = (py <= 191u) ? 2 : 3;
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, expected, tol, "sky offscreen horizon=1.25 py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
        BR_EXPECT_RGB(frame.pixel(128u, 0u), solidZenithRgb, 2, "sky offscreen horizon=1.25 top zenith");
        BR_EXPECT_RGB(frame.pixel(128u, 191u), solidZenithRgb, 2, "sky offscreen horizon=1.25 row 191 zenith");
        BR_REQUIRE(frame.pixel(128u, 255u)[1] > solidZenithRgb[1] + 40);
        BR_REQUIRE(frame.pixel(128u, 255u)[1] + 40 < solidFogRgb[1]);
    }
    {
        const FrameReadback frame = renderInteriorSkyWithHorizon(1.75f, "drawBoundarySky(horizon=1.75)");
        for (std::uint32_t py : std::array<std::uint32_t, 5>{{0u, 64u, 128u, 192u, 255u}}) {
            const Rgba8 actual = frame.pixel(128u, py);
            BR_EXPECT_RGB(actual, solidZenithRgb, 2, "sky offscreen horizon=1.75 py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
        }
    }
}

void testBoundarySkyHorizonContinuityDepthAndSubsequentTerrain(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const Rgb8 solidFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);

    // 1. Depth buffer must remain unchanged by drawBoundarySky (verified against sentinel depth 0.5).
    {
        harness.clearWithDepth(kClearColor, 0.5f);
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(sentinel depth)");

        const FrameReadback frame = harness.readback();
        if (frame.hasDepth) {
            for (std::uint32_t py : std::array<std::uint32_t, 4>{{8u, 64u, 128u, 240u}}) {
                BR_REQUIRE(frame.depthAt(128u, py) == 0.5f);
            }
        }
    }

    // 2. Deep interior sky before terrain: horizon continuity with 100%-fogged distant terrain,
    // near terrain passes depth test above and below horizon, far-clipped quad reveals sky.
    {
        const pp::Point eye{0.f, 0.f, -350.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(camXZ);
        BR_REQUIRE(view.blendFactor == 1.f && view.farClip == 440.f);

        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);

        // Distant terrain at d = 400 (360 <= 400 < 440 -> 100% view fog, unclipped) covering y <= 0 (py >= 128).
        const std::array<pp::Point, 4> farHorizonCorners{{
            {-440.f, -440.f, 50.f},
            {440.f, -440.f, 50.f},
            {440.f, 0.f, 50.f},
            {-440.f, 0.f, 50.f},
        }};
        const pp::DrawBatch farHorizonTerrain =
            makeWorldQuadBatch(farHorizonCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});

        // Near interior ridge at d = 80 (0% fog) on right side spanning across the horizon (py in ~[90, 230]).
        const std::array<pp::Point, 4> nearRidgeCorners{{
            {16.f, -64.f, -270.f},
            {64.f, -64.f, -270.f},
            {64.f, 24.f, -270.f},
            {16.f, 24.f, -270.f},
        }};
        const pp::DrawBatch nearRidgeTerrain =
            makeWorldQuadBatch(nearRidgeCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});

        // Far-clipped quad at d = 500 (> custom farClip 440) in upper-left sky (px in ~[26, 102], py in ~[26, 115]).
        const std::array<pp::Point, 4> clippedFarCorners{{
            {-400.f, 50.f, 150.f},
            {-100.f, 50.f, 150.f},
            {-100.f, 400.f, 150.f},
            {-400.f, 400.f, 150.f},
        }};
        const pp::DrawBatch clippedFarTerrain =
            makeWorldQuadBatch(clippedFarCorners, kAltGeomRgb, cam.viewProjection, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;

        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(before terrain)");
        BR_REQUIRE_HR(harness.submit(target, farHorizonTerrain), "submit(distant horizon terrain)");
        BR_REQUIRE_HR(harness.submit(target, nearRidgeTerrain), "submit(near ridge terrain)");
        BR_REQUIRE_HR(harness.submit(target, clippedFarTerrain), "submit(far-clipped terrain)");

        const FrameReadback frame = harness.readback();

        // Horizon continuity: sky row 127 and distant 100%-fogged terrain row 128 meet seamlessly at fog color.
        const Rgba8 aboveHorizon = frame.pixel(64u, 127u);
        const Rgba8 belowHorizon = frame.pixel(64u, 128u);
        BR_EXPECT_RGB(aboveHorizon, solidFogRgb, 2, "horizon continuity sky row 127");
        BR_EXPECT_RGB(belowHorizon, solidFogRgb, 2, "horizon continuity terrain row 128");
        BR_REQUIRE(aboveHorizon[3] == 255u && belowHorizon[3] == 255u);
        for (std::size_t c = 0u; c < 3u; ++c) {
            BR_REQUIRE(std::abs(static_cast<int>(aboveHorizon[c]) - static_cast<int>(belowHorizon[c])) <= 2);
        }

        // Far-clipped quad leaves sky gradient untouched behind it.
        const Rgb8 expectedClippedSky =
            expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, 64.5f / static_cast<float>(kHeight));
        BR_EXPECT_RGB(frame.pixel(64u, 64u), expectedClippedSky, 3, "far-clipped quad reveals sky");

        // Sky above near ridge remains intact; near ridge overwrites sky above horizon and far terrain below.
        const Rgb8 expectedUpperSky =
            expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, 32.5f / static_cast<float>(kHeight));
        BR_EXPECT_RGB(frame.pixel(192u, 32u), expectedUpperSky, 3, "sky above near ridge");
        BR_EXPECT_RGB(frame.pixel(192u, 104u), kGeomRgb, 2, "near ridge renders over sky above horizon");
        BR_EXPECT_RGB(frame.pixel(192u, 192u), kGeomRgb, 2, "near ridge occludes far terrain below horizon");
        BR_EXPECT_RGB(frame.pixel(64u, 192u), solidFogRgb, 2, "distant terrain below horizon fully fogged");

        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(64u, 127u) == 1.f);
            BR_REQUIRE(frame.depthAt(64u, 64u) == 1.f);
            BR_REQUIRE(frame.depthAt(192u, 32u) == 1.f);
            BR_REQUIRE(frame.depthAt(64u, 128u) < 1.f);
            BR_REQUIRE(frame.depthAt(64u, 192u) < 1.f);
            BR_REQUIRE(frame.depthAt(192u, 104u) < 1.f);
            BR_REQUIRE(frame.depthAt(192u, 192u) < frame.depthAt(64u, 192u));
        }
    }
}

void testBoundarySkyInvalidInputRejection(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    const float piF = static_cast<float>(kPi);
    const float halfPiF = static_cast<float>(kPi * 0.5);

    pp::d3d11::OffscreenPassTarget validTarget = harness.makeBaseTarget();
    validTarget.boundaryFog = &policy;
    validTarget.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};

    // Uninitialized renderer must reject drawBoundarySky.
    {
        pp::d3d11::D3D11Renderer uninit;
        BR_REQUIRE(FAILED(uninit.drawBoundarySky(validTarget, kSkyZenithColor)));
        BR_REQUIRE(uninit.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, halfPiF) == E_UNEXPECTED);
    }

    harness.clear();

    // Missing required boundaryFog or colorTarget.
    {
        pp::d3d11::OffscreenPassTarget t = validTarget;
        t.boundaryFog = nullptr;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t = validTarget;
        t.colorTarget = nullptr;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);
    }

    // Non-finite cameraXZ.
    {
        pp::d3d11::OffscreenPassTarget t = validTarget;
        t.cameraXZ = pp::BoundaryPoint2D{nanVal, 0.f};
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t.cameraXZ = pp::BoundaryPoint2D{0.f, infVal};
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t.cameraXZ = pp::BoundaryPoint2D{-infVal, 0.f};
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);
    }

    // Out-of-range or non-finite zenith channels.
    {
        BR_REQUIRE(harness.drawBoundarySky(validTarget, {-0.01f, 0.5f, 0.5f}) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.5f, 1.01f, 0.5f}) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.5f, 0.5f, nanVal}) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, {infVal, 0.5f, 0.5f}) == E_INVALIDARG);
    }

    // Non-finite horizonY.
    {
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, nanVal) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, infVal) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, -infVal) == E_INVALIDARG);
    }

    // Invalid pitch or vertical FOV for the pitch/FOV overload.
    {
        // Invalid pitch: non-finite or |pitch| >= pi/2.
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, nanVal, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, infVal, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, -infVal, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, halfPiF, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, -halfPiF, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 2.f, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, -2.f, halfPiF) == E_INVALIDARG);

        // Invalid vertical FOV: non-finite, <= 0, or >= pi.
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, nanVal) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, infVal) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, -infVal) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, 0.f) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, -0.5f) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, piF) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(validTarget, kSkyZenithColor, 0.f, 3.5f) == E_INVALIDARG);
    }

    // Invalid viewports.
    {
        pp::d3d11::OffscreenPassTarget t = validTarget;
        t.viewport.width = 0.f;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t = validTarget;
        t.viewport.height = -1.f;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t = validTarget;
        t.viewport.x = nanVal;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);

        t = validTarget;
        t.viewport.minDepth = 0.8f;
        t.viewport.maxDepth = 0.2f;
        BR_REQUIRE(harness.drawBoundarySky(t, kSkyZenithColor) == E_INVALIDARG);
    }

    // Rejected calls must not touch the render target.
    {
        const FrameReadback frame = harness.readback();
        const Rgba8 center = frame.pixel(kWidth / 2u, kHeight / 2u);
        BR_EXPECT_RGB(center, kClearRgb, 2, "invalid sky calls leave color target untouched");
        BR_REQUIRE(center[3] == 0u);
        for (std::uint32_t py : std::array<std::uint32_t, 2>{{0u, 255u}}) {
            const Rgba8 sample = frame.pixel(128u, py);
            BR_EXPECT_RGB(sample, kClearRgb, 2, "invalid sky calls leave edge untouched py=" + std::to_string(py));
            BR_REQUIRE(sample[3] == 0u);
        }
    }

    // Valid normalized boundary zeniths [0, 1] still succeed afterward on the same renderer.
    BR_REQUIRE_HR(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}), "drawBoundarySky(black zenith)");
    BR_REQUIRE_HR(harness.drawBoundarySky(validTarget, {1.f, 1.f, 1.f}), "drawBoundarySky(white zenith)");
    const FrameReadback afterValid = harness.readback();
    BR_EXPECT_RGB(afterValid.pixel(128u, 0u), (Rgb8{255u, 255u, 255u}), 2, "valid white zenith top pixel");
    BR_REQUIRE(afterValid.pixel(128u, 0u)[3] == 255u);

    // Non-finite horizonY and invalid pitch/FOV after a valid draw must also reject before any render target writes.
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, nanVal) == E_INVALIDARG);
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, infVal) == E_INVALIDARG);
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, -infVal) == E_INVALIDARG);
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, halfPiF, halfPiF) == E_INVALIDARG);
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, 0.f, 0.f) == E_INVALIDARG);
    BR_REQUIRE(harness.drawBoundarySky(validTarget, {0.f, 0.f, 0.f}, 0.f, piF) == E_INVALIDARG);
    const FrameReadback afterNonFinite = harness.readback();
    BR_EXPECT_RGB(afterNonFinite.pixel(128u, 0u), (Rgb8{255u, 255u, 255u}), 2,
                  "non-finite horizonY leaves prior sky untouched");
    BR_REQUIRE(afterNonFinite.pixel(128u, 0u)[3] == 255u);
}

constexpr std::array<float, 3> kStockDayFogColor{
    188.f / 255.f,
    246.f / 255.f,
    255.f / 255.f,
};

pp::BoundaryFogPolicy makeStockHighTransitionPolicy() {
    const pp::BoundaryZonePolygon poly({
        {-1000.f, -1000.f},
        {1000.f, -1000.f},
        {1000.f, 1000.f},
        {-1000.f, 1000.f},
    });
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::BoundaryFogRange{15.625f, 125.f, 79.1875f};
    cfg.custom = pp::BoundaryFogRange{200.f, 400.f, 600.f};
    cfg.color = kStockDayFogColor;
    cfg.blendWidth = 200.f;
    cfg.farClipConstraint = pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd;
    return pp::BoundaryFogPolicy(poly, cfg, 10.f);
}

void testStockHighFarClipBelowFogEndAndSmoothTransition(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeStockHighTransitionPolicy();
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const Rgb8 solidStockFogRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    auto renderInteriorQuadAtDepth = [&](pp::BoundaryPoint2D camXZ,
                                         float depth,
                                         bool expectClipped,
                                         const std::string& label) {
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        const pp::BoundaryDistanceSample dist = policy.measureDistance({centerWorld.x, centerWorld.z});
        // Keep the center pixel strictly clear of both fixed and depth-scaled angular wall fade.
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);
        BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), label.c_str());

        const FrameReadback frame = harness.readback();
        if (expectClipped) {
            BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, label + " (expected GPU farClip)");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) == 1.f);
            }
        } else {
            const float opacity = policy.evaluateCombinedFogOpacity(
                camXZ, depth, {centerWorld.x, centerWorld.z});
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, opacity);
            const int tol = (opacity == 0.f || opacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(cx, cy), expected, tol, label);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
            }
        }
    };

    // 1. Boundary camera (z = -1000 -> stock HIGH {15.625, 125, 79.1875} with farClip < fogEnd):
    //    Geometry below 79.1875 renders partially fogged (< 1.0); geometry between 79.1875 and 125
    //    is clipped on the GPU rather than clamped up to fogEnd 125.
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(boundaryCam);
        BR_REQUIRE(view.blendFactor == 0.f);
        BR_REQUIRE(view.fog.start == 15.625f && view.fog.end == 125.f && view.farClip == 79.1875f);
        BR_REQUIRE(view.farClip < view.fog.end);

        renderInteriorQuadAtDepth(boundaryCam, 45.f, false, "stock HIGH boundary d=45 (partial fog)");
        renderInteriorQuadAtDepth(boundaryCam, 75.f, false, "stock HIGH boundary d=75 (partial fog < 79.1875)");
        renderInteriorQuadAtDepth(boundaryCam, 85.f, true, "stock HIGH boundary d=85 (GPU clipped < fogEnd 125)");
        renderInteriorQuadAtDepth(boundaryCam, 110.f, true, "stock HIGH boundary d=110 (GPU clipped < fogEnd 125)");
        renderInteriorQuadAtDepth(boundaryCam, 140.f, true, "stock HIGH boundary d=140 (GPU clipped > fogEnd 125)");
    }

    // 2. Exterior camera (z = -1010 -> clamped to exact stock HIGH {15.625, 125, 79.1875}):
    {
        const pp::BoundaryPoint2D exteriorCam{0.f, -1010.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(exteriorCam);
        BR_REQUIRE(view.blendFactor == 0.f && view.farClip == 79.1875f && view.fog.end == 125.f);

        renderInteriorQuadAtDepth(exteriorCam, 70.f, false, "stock HIGH exterior d=70 (partial fog < 79.1875)");
        renderInteriorQuadAtDepth(exteriorCam, 95.f, true, "stock HIGH exterior d=95 (GPU clipped < fogEnd 125)");
    }

    // 3. Early transition (z = -950, d = 50, t = 0.25 -> farClip ~133.10 still < fogEnd ~153.47):
    //    d = 110 (clipped at boundary) is now visible; d = 145 (between farClip and fogEnd) is still clipped.
    {
        const pp::BoundaryPoint2D earlyCam{0.f, -950.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(earlyCam);
        BR_REQUIRE(view.farClip > 79.1875f && view.farClip < view.fog.end);
        BR_REQUIRE(view.farClip > 130.f && view.farClip < 136.f);
        BR_REQUIRE(view.fog.end > 150.f && view.fog.end < 156.f);

        renderInteriorQuadAtDepth(earlyCam, 110.f, false, "stock HIGH early transition d=110 (unclipped partial fog)");
        renderInteriorQuadAtDepth(earlyCam, 145.f, true, "stock HIGH early transition d=145 (GPU clipped < fogEnd)");
    }

    // 4. Mid-transition (z = -900, d = 100, t = 0.5 -> {107.8125, 262.5, 339.59375}, farClip > fogEnd):
    {
        const pp::BoundaryPoint2D midCam{0.f, -900.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(midCam);
        BR_REQUIRE(view.blendFactor == 0.5f);
        BR_REQUIRE(view.fog.start == 107.8125f && view.fog.end == 262.5f && view.farClip == 339.59375f);
        BR_REQUIRE(view.farClip > view.fog.end);

        renderInteriorQuadAtDepth(midCam, 145.f, false, "stock HIGH mid transition d=145 (unclipped partial fog)");
        renderInteriorQuadAtDepth(midCam, 300.f, false, "stock HIGH mid transition d=300 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(midCam, 360.f, true, "stock HIGH mid transition d=360 (GPU clipped > 339.59)");
    }

    // 5. Deep interior (z = -800, d = 200 -> extended custom {200, 400, 600}):
    {
        const pp::BoundaryPoint2D deepCam{0.f, -800.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(deepCam);
        BR_REQUIRE(view.blendFactor == 1.f);
        BR_REQUIRE(view.fog.start == 200.f && view.fog.end == 400.f && view.farClip == 600.f);

        renderInteriorQuadAtDepth(deepCam, 145.f, false, "stock HIGH deep interior d=145 (0% fog)");
        renderInteriorQuadAtDepth(deepCam, 300.f, false, "stock HIGH deep interior d=300 (50% fog)");
        renderInteriorQuadAtDepth(deepCam, 500.f, false, "stock HIGH deep interior d=500 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(deepCam, 650.f, true, "stock HIGH deep interior d=650 (GPU clipped > 600)");
    }

    // 6. Same-frame boundary sky + stock HIGH geometry: left quad at d = 70 (< 79.1875) renders
    //    over sky with partial fog and depth write, while right quad at d = 100 (79.1875 < 100 < 125)
    //    is clipped by the GPU leaving untouched sky color and depth == 1.0.
    {
        const pp::Point eye{0.f, 0.f, -1000.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);

        const std::array<pp::Point, 4> leftCorners{{
            {-60.f, -30.f, -930.f},
            {-10.f, -30.f, -930.f},
            {-10.f, 30.f, -930.f},
            {-60.f, 30.f, -930.f},
        }};
        const std::array<pp::Point, 4> rightCorners{{
            {10.f, -40.f, -900.f},
            {90.f, -40.f, -900.f},
            {90.f, 40.f, -900.f},
            {10.f, 40.f, -900.f},
        }};
        const pp::DrawBatch leftQuad =
            makeWorldQuadBatch(leftCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});
        const pp::DrawBatch rightQuad =
            makeWorldQuadBatch(rightCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});

        // Control render without boundaryFog confirms right quad actually covers (192, 128).
        {
            harness.clear();
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = nullptr;
            BR_REQUIRE_HR(harness.submit(target, rightQuad), "submit(stock HIGH sky control right quad)");
            const FrameReadback ctrl = harness.readback();
            BR_EXPECT_RGB(ctrl.pixel(192u, cy), kGeomRgb, 2, "control right quad at d=100 unclipped");
            if (ctrl.hasDepth) {
                BR_REQUIRE(ctrl.depthAt(192u, cy) < 1.f);
            }
        }

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(stock HIGH boundary)");
        BR_REQUIRE_HR(harness.submit(target, leftQuad), "submit(stock HIGH left quad d=70)");
        BR_REQUIRE_HR(harness.submit(target, rightQuad), "submit(stock HIGH right quad d=100)");

        const FrameReadback frame = harness.readback();
        const pp::Point leftWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, 70.f, 64u, cy);
        const float leftOpacity = policy.evaluateCombinedFogOpacity(camXZ, 70.f, {leftWorld.x, leftWorld.z});
        BR_REQUIRE(leftOpacity > 0.45f && leftOpacity < 0.55f);
        BR_EXPECT_RGB(frame.pixel(64u, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDayFogColor, leftOpacity),
                      4,
                      "stock HIGH boundary left quad d=70 partially fogged over sky");
        BR_EXPECT_RGB(frame.pixel(192u, cy),
                      solidStockFogRgb,
                      2,
                      "stock HIGH boundary right quad d=100 GPU-clipped to sky");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(64u, cy) < 1.f);
            BR_REQUIRE(frame.depthAt(192u, cy) == 1.f);
        }
    }
}

void testStockHighGpuClipActualRecedingGeometry(WarpHarness& harness) {
    // Single continuous receding horizontal ground mesh (y = -20, depth in [18, 950], fully inside
    // projection farPlane = 1000) submitted in one DrawBatch to verify pixel-accurate GPU clipping
    // of actual geometry across stock HIGH farClip 79.1875 (< fogEnd 125) and its smooth expansion
    // to extended interior farClip 600.
    const pp::BoundaryFogPolicy policy = makeStockHighTransitionPolicy();
    const std::uint32_t cx = kWidth / 2u;

    auto makeRecedingGroundBatch = [](pp::Point eye,
                                      const pp::CameraMatrices& cam,
                                      const pp::FogParams& batchFog) {
        const std::array<pp::Point, 4> corners{{
            {-120.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 950.f},
            {-120.f, -20.f, eye.z + 950.f},
        }};
        return makeWorldQuadBatch(corners, kGeomRgb, cam.viewProjection, batchFog);
    };

    // Exact planar depth on y = -20 for level eye.y = 0, verticalFov = pi/2, height = 256:
    // depth(py) = 20 * 128 / (py - 127.5) = 2560 / (py - 127.5).
    auto groundDepthAtRow = [](std::uint32_t py) noexcept -> float {
        return static_cast<float>(2560.0 / (static_cast<double>(py) - 127.5));
    };

    const std::array<std::uint32_t, 16> allProbeRows{{
        240u, 165u, 161u, 160u, 159u, 153u, 149u, 147u,
        146u, 145u, 137u, 136u, 134u, 133u, 132u, 131u,
    }};

    // 1. Control pass (boundaryFog = nullptr, legacy fog disabled): confirms the single ground
    //    mesh actually covers every probe row inside the 1000-unit projection frustum.
    {
        const pp::Point eye{0.f, 0.f, -1000.f};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::DrawBatch ground = makeRecedingGroundBatch(eye, cam, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        BR_REQUIRE_HR(harness.submit(target, ground), "submit(receding ground control)");

        const FrameReadback ctrl = harness.readback();
        float prevDepth = 0.f;
        for (std::uint32_t py : allProbeRows) {
            BR_EXPECT_RGB(ctrl.pixel(cx, py), kGeomRgb, 2,
                          "receding ground control unclipped py=" + std::to_string(py));
            if (ctrl.hasDepth) {
                const float d = ctrl.depthAt(cx, py);
                BR_REQUIRE(d > prevDepth && d < 1.f);
                prevDepth = d;
            }
        }
    }

    auto verifyGroundPass = [&](pp::BoundaryPoint2D camXZ,
                                const std::vector<std::uint32_t>& visibleRows,
                                const std::vector<std::uint32_t>& clippedRows,
                                const std::string& stageLabel) {
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::DrawBatch ground = makeRecedingGroundBatch(eye, cam, pp::FogParams{});
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(camXZ);

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, ground), stageLabel.c_str());

        const FrameReadback frame = harness.readback();
        for (std::uint32_t py : visibleRows) {
            const float depth = groundDepthAtRow(py);
            BR_REQUIRE(depth < view.farClip);
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, py);
            const pp::BoundaryDistanceSample dist = policy.measureDistance({wp.x, wp.z});
            BR_REQUIRE(policy.evaluateWallOpacity({wp.x, wp.z}).opacity == 0.f);
            BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

            const float opacity = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, opacity);
            const int tol = (opacity == 0.f || opacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(cx, py), expected, tol,
                          stageLabel + " visible py=" + std::to_string(py) +
                              " depth=" + std::to_string(depth));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, py) < 1.f);
            }
        }
        for (std::uint32_t py : clippedRows) {
            const float depth = groundDepthAtRow(py);
            BR_REQUIRE(depth > view.farClip);
            BR_EXPECT_RGB(frame.pixel(cx, py), kClearRgb, 2,
                          stageLabel + " GPU-clipped py=" + std::to_string(py) +
                              " depth=" + std::to_string(depth));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, py) == 1.f);
            }
        }
    };

    // 2. Boundary (farClip = 79.1875 < fogEnd = 125): adjacent scanlines py=160 (d=78.77) visible
    //    with partial fog vs py=159 (d=81.27), py=153 (d=100.39), py=149 (d=119.07) GPU-clipped
    //    strictly below fogEnd 125.
    verifyGroundPass(
        {0.f, -1000.f},
        {240u, 165u, 161u, 160u},
        {159u, 153u, 149u, 147u, 145u, 131u},
        "receding ground boundary (far 79.1875 < fogEnd 125)");

    // 3. Early transition (d = 50, farClip ~133.10 < fogEnd ~153.47): formerly clipped rows
    //    159..147 (up to d=131.28) become visible, while adjacent py=146 (d=138.38) and py=145
    //    (d=146.29) remain GPU-clipped below fogEnd ~153.47.
    verifyGroundPass(
        {0.f, -950.f},
        {240u, 160u, 159u, 153u, 149u, 147u},
        {146u, 145u, 136u, 131u},
        "receding ground early transition (far ~133.10 < fogEnd ~153.47)");

    // 4. Mid-transition (d = 100, farClip = 339.59375 > fogEnd = 262.5): rows 146..136 visible
    //    (reaching 100% fog at 137/136), rows 134..131 GPU-clipped beyond 339.59375.
    verifyGroundPass(
        {0.f, -900.f},
        {149u, 146u, 145u, 137u, 136u},
        {134u, 132u, 131u},
        "receding ground mid transition (far 339.59 > fogEnd 262.5)");

    // 5. Deep interior (d = 200, custom {200, 400, 600}): 0% fog at 159..145, partial fog at
    //    137..134, 100% fog at 133..132 (d=568.89), adjacent py=131 (d=731.43) GPU-clipped > 600.
    verifyGroundPass(
        {0.f, -800.f},
        {159u, 153u, 145u, 137u, 136u, 134u, 133u, 132u},
        {131u},
        "receding ground deep interior (far 600 > fogEnd 400)");

    // 6. Null-reset after AllowStockBelowFogEnd passes restores unclipped legacy rendering.
    {
        const pp::Point eye{0.f, 0.f, -1000.f};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::DrawBatch ground = makeRecedingGroundBatch(eye, cam, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = nullptr;
        BR_REQUIRE_HR(harness.submit(target, ground), "submit(receding ground post-stock null reset)");

        const FrameReadback restored = harness.readback();
        for (std::uint32_t py : std::array<std::uint32_t, 3>{{159u, 146u, 131u}}) {
            BR_EXPECT_RGB(restored.pixel(cx, py), kGeomRgb, 2,
                          "post-stock null reset restores unclipped geometry py=" + std::to_string(py));
            if (restored.hasDepth) {
                BR_REQUIRE(restored.depthAt(cx, py) < 1.f);
            }
        }
    }
}

constexpr std::array<float, 3> kStockDay2FogColor{
    215.f / 255.f,
    179.f / 255.f,
    59.f / 255.f,
};

constexpr std::array<float, 3> kStockDuskFogColor{
    255.f / 255.f,
    177.f / 255.f,
    25.f / 255.f,
};

pp::BoundaryFogPolicy makeClampedStockTransitionPolicy(const pp::BoundaryFogRange& rawOriginal,
                                                       const std::array<float, 3>& fogColor) {
    const pp::BoundaryZonePolygon poly({
        {-1000.f, -1000.f},
        {1000.f, -1000.f},
        {1000.f, 1000.f},
        {-1000.f, 1000.f},
    });
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = pp::clampBoundaryFogRange(rawOriginal);
    cfg.custom = pp::BoundaryFogRange{200.f, 400.f, 600.f};
    cfg.color = fogColor;
    cfg.blendWidth = 200.f;
    // Default AtLeastFogEnd constraint succeeds once clamped without farClipGuard.
    BR_REQUIRE(cfg.farClipConstraint == pp::BoundaryFarClipConstraint::AtLeastFogEnd);
    return pp::BoundaryFogPolicy(poly, cfg, 10.f);
}

void testClampedStockDayTerrain13FullDensityAtClipAndTransition(WarpHarness& harness) {
    const pp::BoundaryFogRange rawStockDay13{15.625f, 125.f, 79.1875f};
    const pp::BoundaryFogRange clampedDay13 = pp::clampBoundaryFogRange(rawStockDay13);
    BR_REQUIRE(clampedDay13.fogStart == 15.625f);
    BR_REQUIRE(clampedDay13.fogEnd == 79.1875f);
    BR_REQUIRE(clampedDay13.farClip == 79.1875f);

    const pp::BoundaryFogPolicy policy = makeClampedStockTransitionPolicy(rawStockDay13, kStockDayFogColor);
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const Rgb8 solidStockFogRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    auto renderInteriorQuadAtDepth = [&](pp::BoundaryPoint2D camXZ,
                                         float depth,
                                         bool expectClipped,
                                         const std::string& label) -> FrameReadback {
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        const pp::BoundaryDistanceSample dist = policy.measureDistance({centerWorld.x, centerWorld.z});
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);
        BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE(!target.farClipGuard.enabled);
        BR_REQUIRE_HR(harness.submit(target, quad), label.c_str());

        const FrameReadback frame = harness.readback();
        if (expectClipped) {
            BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, label + " (expected GPU farClip)");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) == 1.f);
            }
        } else {
            const float opacity = policy.evaluateCombinedFogOpacity(
                camXZ, depth, {centerWorld.x, centerWorld.z});
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, opacity);
            const int tol = (opacity == 0.f || opacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(cx, cy), expected, tol, label);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
            }
        }
        return frame;
    };

    // 1. Boundary camera (z = -1000 -> clamped {15.625, 79.1875, 79.1875}):
    //    Reaches full stock fog density immediately ahead of farClip = 79.1875 (without any
    //    farClipGuard) and GPU-clips cleanly just past farClip.
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(boundaryCam);
        BR_REQUIRE(view.blendFactor == 0.f);
        BR_REQUIRE(view.fog.start == 15.625f && view.fog.end == 79.1875f && view.farClip == 79.1875f);

        renderInteriorQuadAtDepth(boundaryCam, 15.f, false, "clamped day13 boundary d=15 (0% fog)");
        renderInteriorQuadAtDepth(boundaryCam, 47.40625f, false, "clamped day13 boundary d=47.40625 (50% fog)");

        // Exact dyadic depth 79.125 = farClip - 1/16: unclipped geometry already at full fog density.
        const FrameReadback atClipFrame = renderInteriorQuadAtDepth(
            boundaryCam, 79.125f, false, "clamped day13 boundary d=79.125 (full density at clip)");
        BR_EXPECT_RGB(atClipFrame.pixel(cx, cy), solidStockFogRgb, 2,
                      "clamped day13 d=79.125 matches solid fog color");
        const float rawUnclampedOpacity = static_cast<float>((79.125 - 15.625) / (125.0 - 15.625));
        const Rgb8 rawUnclampedRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, rawUnclampedOpacity);
        BR_REQUIRE(static_cast<int>(atClipFrame.pixel(cx, cy)[1]) >= static_cast<int>(rawUnclampedRgb[1]) + 50);
        BR_REQUIRE(static_cast<int>(atClipFrame.pixel(cx, cy)[2]) >= static_cast<int>(rawUnclampedRgb[2]) + 70);

        // Exact dyadic depth 79.25 = farClip + 1/16 and 100.0: GPU-clipped.
        renderInteriorQuadAtDepth(boundaryCam, 79.25f, true, "clamped day13 boundary d=79.25 (GPU clipped)");
        renderInteriorQuadAtDepth(boundaryCam, 100.f, true, "clamped day13 boundary d=100 (GPU clipped)");
    }

    // 2. Same-frame boundary sky + continuous receding ground mesh at boundary:
    //    Scanline py=160 (depth=78.77, last visible row before farClip=79.1875) reaches full
    //    stock fog density and meets clipped sky scanline py=159 (depth=81.27) seamlessly.
    {
        const pp::Point eye{0.f, 0.f, -1000.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const std::array<pp::Point, 4> groundCorners{{
            {-120.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 950.f},
            {-120.f, -20.f, eye.z + 950.f},
        }};
        const pp::DrawBatch ground = makeWorldQuadBatch(groundCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "drawBoundarySky(clamped day13 boundary)");
        BR_REQUIRE_HR(harness.submit(target, ground), "submit(clamped day13 receding ground)");

        const FrameReadback frame = harness.readback();
        auto groundDepthAtRow = [](std::uint32_t py) noexcept -> float {
            return static_cast<float>(2560.0 / (static_cast<double>(py) - 127.5));
        };

        for (std::uint32_t py : std::array<std::uint32_t, 3>{{240u, 181u, 160u}}) {
            const float depth = groundDepthAtRow(py);
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, py);
            const float opacity = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
            BR_EXPECT_RGB(frame.pixel(cx, py),
                          expectedFoggedRgb(kGeomRgb, kStockDayFogColor, opacity),
                          4,
                          "clamped day13 receding ground visible py=" + std::to_string(py));
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, py) < 1.f);
            }
        }

        // Seamless transition across the clip boundary between py=160 (visible) and py=159 (sky).
        const Rgba8 beforeClip = frame.pixel(cx, 160u);
        const Rgba8 afterClip = frame.pixel(cx, 159u);
        BR_EXPECT_RGB(beforeClip, solidStockFogRgb, 4, "clamped day13 ground right before clip at full fog");
        BR_EXPECT_RGB(afterClip, solidStockFogRgb, 2, "clamped day13 clipped scanline reveals solid fog sky");
        for (std::size_t c = 0u; c < 3u; ++c) {
            BR_REQUIRE(std::abs(static_cast<int>(beforeClip[c]) - static_cast<int>(afterClip[c])) <= 4);
        }
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(cx, 160u) < 1.f);
            BR_REQUIRE(frame.depthAt(cx, 159u) == 1.f);
        }
    }

    // 3. Smooth transition inward to custom interior range ({200, 400, 600}):
    //    Early (d=50), mid (d=100), and deep interior (d=200) all keep full fog density at farClip.
    {
        const pp::BoundaryPoint2D earlyCam{0.f, -950.f};
        const pp::BoundaryViewFogResult earlyView = policy.evaluateViewFog(earlyCam);
        BR_REQUIRE(earlyView.fog.end > 110.f && earlyView.fog.end < 115.f);
        BR_REQUIRE(earlyView.farClip > 130.f && earlyView.farClip < 136.f);
        BR_REQUIRE(earlyView.fog.end < earlyView.farClip);
        const FrameReadback earlyFull = renderInteriorQuadAtDepth(
            earlyCam, 120.f, false, "clamped day13 early transition d=120 (100% fog, unclipped)");
        BR_EXPECT_RGB(earlyFull.pixel(cx, cy), solidStockFogRgb, 2, "clamped day13 early transition full fog");
        renderInteriorQuadAtDepth(earlyCam, 145.f, true, "clamped day13 early transition d=145 (GPU clipped)");

        const pp::BoundaryPoint2D midCam{0.f, -900.f};
        const pp::BoundaryViewFogResult midView = policy.evaluateViewFog(midCam);
        BR_REQUIRE(midView.blendFactor == 0.5f);
        BR_REQUIRE(midView.fog.start == 107.8125f && midView.fog.end == 239.59375f && midView.farClip == 339.59375f);
        renderInteriorQuadAtDepth(midCam, 173.703125f, false, "clamped day13 mid transition d=173.703125 (50% fog)");
        renderInteriorQuadAtDepth(midCam, 300.f, false, "clamped day13 mid transition d=300 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(midCam, 360.f, true, "clamped day13 mid transition d=360 (GPU clipped)");

        const pp::BoundaryPoint2D deepCam{0.f, -800.f};
        const pp::BoundaryViewFogResult deepView = policy.evaluateViewFog(deepCam);
        BR_REQUIRE(deepView.blendFactor == 1.f);
        BR_REQUIRE(deepView.fog.start == 200.f && deepView.fog.end == 400.f && deepView.farClip == 600.f);
        renderInteriorQuadAtDepth(deepCam, 145.f, false, "clamped day13 deep interior d=145 (0% fog)");
        renderInteriorQuadAtDepth(deepCam, 300.f, false, "clamped day13 deep interior d=300 (50% fog)");
        renderInteriorQuadAtDepth(deepCam, 500.f, false, "clamped day13 deep interior d=500 (100% fog, unclipped)");
        renderInteriorQuadAtDepth(deepCam, 650.f, true, "clamped day13 deep interior d=650 (GPU clipped)");
    }
}

void testClampedTerrain24PreservedAndOtherTodViewWarp(WarpHarness& harness) {
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;

    auto renderAtBoundary = [&](const pp::BoundaryFogPolicy& policy,
                                const std::array<float, 3>& fogColor,
                                float depth,
                                bool expectClipped,
                                const std::string& label) {
        const pp::BoundaryPoint2D camXZ{0.f, -1000.f};
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        const pp::BoundaryDistanceSample dist = policy.measureDistance({centerWorld.x, centerWorld.z});
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);
        BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        BR_REQUIRE_HR(harness.submit(target, quad), label.c_str());

        const FrameReadback frame = harness.readback();
        if (expectClipped) {
            BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 2, label + " (expected GPU farClip)");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) == 1.f);
            }
        } else {
            const float opacity = policy.evaluateCombinedFogOpacity(
                camXZ, depth, {centerWorld.x, centerWorld.z});
            const Rgb8 expected = expectedFoggedRgb(kGeomRgb, fogColor, opacity);
            const int tol = (opacity == 0.f || opacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(frame.pixel(cx, cy), expected, tol, label);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(cx, cy) < 1.f);
            }
        }
    };

    // 1. Terrain24 day2 (0, 62.5, 79.1875): shorter fogEnd 62.5 is preserved strictly below farClip 79.1875.
    {
        const pp::BoundaryFogRange rawDay24{0.f, 62.5f, 79.1875f};
        const pp::BoundaryFogPolicy policy = makeClampedStockTransitionPolicy(rawDay24, kStockDay2FogColor);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({0.f, -1000.f});
        BR_REQUIRE(view.fog.start == 0.f && view.fog.end == 62.5f && view.farClip == 79.1875f);

        renderAtBoundary(policy, kStockDay2FogColor, 31.25f, false, "terrain24 day2 d=31.25 (50% fog)");
        renderAtBoundary(policy, kStockDay2FogColor, 62.5f, false, "terrain24 day2 d=62.5 (100% fog at preserved end)");
        renderAtBoundary(policy, kStockDay2FogColor, 75.f, false, "terrain24 day2 d=75 (100% fog, unclipped < 79.1875)");
        renderAtBoundary(policy, kStockDay2FogColor, 85.f, true, "terrain24 day2 d=85 (GPU clipped > 79.1875)");
    }

    // 2. Terrain13 dusk at UI LOW (31.25, 125, 71.9375) -> clamped (31.25, 71.9375, 71.9375):
    //    Reaches full dusk fog density right at UI LOW clip 71.875 and GPU-clips at 72.0.
    {
        const pp::BoundaryFogRange rawDuskLow{31.25f, 125.f, 71.9375f};
        const pp::BoundaryFogPolicy policy = makeClampedStockTransitionPolicy(rawDuskLow, kStockDuskFogColor);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog({0.f, -1000.f});
        BR_REQUIRE(view.fog.start == 31.25f && view.fog.end == 71.9375f && view.farClip == 71.9375f);

        renderAtBoundary(policy, kStockDuskFogColor, 25.f, false, "terrain13 dusk UI LOW d=25 (0% fog)");
        renderAtBoundary(policy, kStockDuskFogColor, 51.59375f, false, "terrain13 dusk UI LOW d=51.59375 (50% fog)");
        renderAtBoundary(policy, kStockDuskFogColor, 71.875f, false, "terrain13 dusk UI LOW d=71.875 (full density at clip)");
        renderAtBoundary(policy, kStockDuskFogColor, 72.f, true, "terrain13 dusk UI LOW d=72 (GPU clipped > 71.9375)");
    }
}

} // namespace

int main() {
    try {
        WarpHarness harness;
        harness.initialize();

        testContractDefaultsAndInvalidCamera(harness);
        testWallVsInteriorSingleQuadAndBothAxes(harness);
        testConcavePolygonBayPerPixel(harness);
        testViewExtensionAndFarClipProgression(harness);
        testNullResetPreservesLegacyPath(harness);
        testClockwisePolygonAndPolicySwap(harness);
        testMultiBatchDepthCoherenceWithBoundaryWall(harness);
        testTranslatedWorldNonzeroInteriorVsOutwardWallAndOrdinaryRestore(harness);
        testBoundarySkyPixelMathAndSubViewport(harness);
        testBoundarySkyHorizonContinuityDepthAndSubsequentTerrain(harness);
        testBoundarySkyInvalidInputRejection(harness);
        testStockHighFarClipBelowFogEndAndSmoothTransition(harness);
        testStockHighGpuClipActualRecedingGeometry(harness);
        testClampedStockDayTerrain13FullDensityAtClipAndTransition(harness);
        testClampedTerrain24PreservedAndOtherTodViewWarp(harness);

        std::cout << "BoundaryRenderTests passed (15/15 synthetic WARP D3D11 checks)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
