#if !defined(_WIN32) || !defined(_WIN64)
#error "BoundaryRenderTests requires 64-bit Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_2.h>
#ifdef DrawState
#undef DrawState
#endif

#include "core/boundary_fog.hpp"
#include "core/camera.hpp"
#include "core/field_weapon.hpp"
#include "core/scene.hpp"
#include "renderer/blood_drop_decals.hpp"
#include "renderer/footprint_decals.hpp"
#include "renderer/d3d11.hpp"
#include "renderer/field_reticle.hpp"
#include "renderer/fly_window.hpp"
#define PP_EXTERNAL_IMAGES_CPU_ONLY 1
#include "renderer/placed_models.hpp"
#include "../renderer/terrain_tint.hpp"
#include "animated_triangle.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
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

enum class D3D11BackendMode : std::uint8_t {
    Warp = 0,
    Hardware = 1,
};

constexpr const char* backendModeName(D3D11BackendMode mode) noexcept {
    return (mode == D3D11BackendMode::Hardware) ? "HARDWARE" : "WARP";
}

constexpr const char* backendDriverTypeName(D3D11BackendMode mode) noexcept {
    return (mode == D3D11BackendMode::Hardware) ? "D3D_DRIVER_TYPE_HARDWARE" : "D3D_DRIVER_TYPE_WARP";
}

constexpr D3D_DRIVER_TYPE backendDriverType(D3D11BackendMode mode) noexcept {
    return (mode == D3D11BackendMode::Hardware) ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
}

bool envRequestsHardwareD3D11() noexcept {
    char value[64]{};
    const DWORD len = GetEnvironmentVariableA(
        "PP_TEST_HARDWARE", value, static_cast<DWORD>(sizeof(value)));
    if (len == 0u || len >= sizeof(value)) {
        return false;
    }
    return std::string_view(value, static_cast<std::size_t>(len)) == "1";
}

std::string wideBufferToUtf8(const wchar_t* wide, std::size_t maxChars) {
    if (!wide || maxChars == 0u) {
        return {};
    }
    std::size_t wideLen = 0u;
    while (wideLen < maxChars && wide[wideLen] != L'\0') {
        ++wideLen;
    }
    if (wideLen == 0u) {
        return {};
    }
    const int srcLen = static_cast<int>(wideLen);
    const int needed = WideCharToMultiByte(CP_UTF8, 0u, wide, srcLen, nullptr, 0, nullptr, nullptr);
    if (needed > 0) {
        std::string out(static_cast<std::size_t>(needed), '\0');
        const int written =
            WideCharToMultiByte(CP_UTF8, 0u, wide, srcLen, out.data(), needed, nullptr, nullptr);
        if (written > 0) {
            out.resize(static_cast<std::size_t>(written));
            return out;
        }
    }
    std::string fallback;
    fallback.reserve(wideLen);
    for (std::size_t i = 0u; i < wideLen; ++i) {
        const wchar_t ch = wide[i];
        fallback.push_back((ch >= 0x20 && ch <= 0x7E) ? static_cast<char>(ch) : '?');
    }
    return fallback;
}

std::string formatFeatureLevel(D3D_FEATURE_LEVEL level) {
    switch (level) {
        case D3D_FEATURE_LEVEL_11_1: return "11_1";
        case D3D_FEATURE_LEVEL_11_0: return "11_0";
        case D3D_FEATURE_LEVEL_10_1: return "10_1";
        case D3D_FEATURE_LEVEL_10_0: return "10_0";
        case D3D_FEATURE_LEVEL_9_3:  return "9_3";
        case D3D_FEATURE_LEVEL_9_2:  return "9_2";
        case D3D_FEATURE_LEVEL_9_1:  return "9_1";
        default: {
            std::ostringstream oss;
            oss << "0x" << std::hex << std::uppercase << static_cast<std::uint32_t>(level);
            return oss.str();
        }
    }
}

struct D3D11DeviceDiagnostics {
    D3D11BackendMode requestedMode = D3D11BackendMode::Warp;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_9_1;
    bool hasAdapterDesc = false;
    bool hasAdapterFlags = false;
    bool depthStaging = false;
    std::string adapterDescription;
    UINT vendorId = 0u;
    UINT deviceId = 0u;
    UINT subSysId = 0u;
    UINT revision = 0u;
    UINT adapterFlags = 0u;

    bool isSoftwareAdapter() const noexcept {
        if (hasAdapterFlags && ((adapterFlags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u)) {
            return true;
        }
        // Microsoft Basic Render Driver (WARP) PCI IDs.
        return hasAdapterDesc && vendorId == 0x1414u && deviceId == 0x008Cu;
    }
};

D3D11DeviceDiagnostics queryDeviceDiagnostics(ID3D11Device* device,
                                              D3D11BackendMode requestedMode,
                                              D3D_FEATURE_LEVEL featureLevel) {
    D3D11DeviceDiagnostics diag{};
    diag.requestedMode = requestedMode;
    diag.featureLevel = featureLevel;
    if (!device) {
        return diag;
    }

    ComRef<IDXGIDevice> dxgiDevice;
    if (FAILED(device->QueryInterface(
            __uuidof(IDXGIDevice),
            reinterpret_cast<void**>(dxgiDevice.put()))) ||
        !dxgiDevice) {
        return diag;
    }

    ComRef<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(adapter.put())) || !adapter) {
        return diag;
    }

    ComRef<IDXGIAdapter1> adapter1;
    if (SUCCEEDED(adapter->QueryInterface(
            __uuidof(IDXGIAdapter1),
            reinterpret_cast<void**>(adapter1.put()))) &&
        adapter1) {
        DXGI_ADAPTER_DESC1 desc1{};
        if (SUCCEEDED(adapter1->GetDesc1(&desc1))) {
            diag.hasAdapterDesc = true;
            diag.hasAdapterFlags = true;
            diag.adapterDescription = wideBufferToUtf8(
                desc1.Description,
                sizeof(desc1.Description) / sizeof(desc1.Description[0]));
            diag.vendorId = desc1.VendorId;
            diag.deviceId = desc1.DeviceId;
            diag.subSysId = desc1.SubSysId;
            diag.revision = desc1.Revision;
            diag.adapterFlags = desc1.Flags;
            return diag;
        }
    }

    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(adapter->GetDesc(&desc))) {
        diag.hasAdapterDesc = true;
        diag.adapterDescription = wideBufferToUtf8(
            desc.Description,
            sizeof(desc.Description) / sizeof(desc.Description[0]));
        diag.vendorId = desc.VendorId;
        diag.deviceId = desc.DeviceId;
        diag.subSysId = desc.SubSysId;
        diag.revision = desc.Revision;
    }
    return diag;
}

std::string formatDeviceDiagnostics(const D3D11DeviceDiagnostics& diag, bool includeDepthStaging) {
    std::ostringstream oss;
    oss << "mode=" << backendModeName(diag.requestedMode)
        << " driver=" << backendDriverTypeName(diag.requestedMode)
        << " featureLevel=" << formatFeatureLevel(diag.featureLevel);
    if (diag.hasAdapterDesc) {
        oss << " adapter=\"" << (diag.adapterDescription.empty() ? "<unnamed>" : diag.adapterDescription) << "\""
            << " vendorId=0x" << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << diag.vendorId
            << " deviceId=0x" << std::setw(4) << std::setfill('0') << diag.deviceId
            << " subSysId=0x" << std::setw(8) << std::setfill('0') << diag.subSysId
            << " revision=" << std::dec << diag.revision;
        if (diag.hasAdapterFlags) {
            oss << " flags=0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << diag.adapterFlags
                << std::dec
                << " software=" << (diag.isSoftwareAdapter() ? "true" : "false");
        }
    } else {
        oss << " adapter=<unavailable>";
    }
    if (includeDepthStaging) {
        oss << " depthStaging=" << (diag.depthStaging ? "true" : "false");
    }
    return oss.str();
}

HRESULT createD3D11Device(D3D_DRIVER_TYPE driverType,
                          ComRef<ID3D11Device>& outDevice,
                          ComRef<ID3D11DeviceContext>& outContext,
                          D3D_FEATURE_LEVEL& outLevel) noexcept {
    static constexpr D3D_FEATURE_LEVEL kLevelsWith11_1[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        driverType,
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
            driverType,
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

class D3D11TestHarness {
public:
    void initialize(D3D11BackendMode mode = D3D11BackendMode::Warp) {
        deviceDiagnostics_ = D3D11DeviceDiagnostics{};
        deviceDiagnostics_.requestedMode = mode;

        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
        HRESULT hr = createD3D11Device(backendDriverType(mode), device_, context_, level);
        BR_REQUIRE_HR(
            hr,
            (mode == D3D11BackendMode::Hardware)
                ? "D3D11CreateDevice(HARDWARE, no WARP fallback)"
                : "D3D11CreateDevice(WARP)");
        BR_REQUIRE(device_ && context_ && level >= D3D_FEATURE_LEVEL_11_0);

        deviceDiagnostics_ = queryDeviceDiagnostics(device_.get(), mode, level);
        if (mode == D3D11BackendMode::Hardware) {
            if (!deviceDiagnostics_.hasAdapterDesc) {
                failTest(
                    "PP_TEST_HARDWARE=1 requested hardware D3D11 with no fallback, "
                    "but DXGI adapter query failed: " +
                        formatDeviceDiagnostics(deviceDiagnostics_, false),
                    __LINE__);
            }
            if (deviceDiagnostics_.isSoftwareAdapter()) {
                failTest(
                    "PP_TEST_HARDWARE=1 requested hardware D3D11 with no fallback, "
                    "but D3D11CreateDevice resolved to a software adapter: " +
                        formatDeviceDiagnostics(deviceDiagnostics_, false),
                    __LINE__);
            }
        }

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
        deviceDiagnostics_.depthStaging = hasDepthStaging_;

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

        // Separate R32F far-depth (1.0f) texture for stateless submitWaterBatch tests.
        const std::vector<float> farDepthPixels(static_cast<std::size_t>(kWidth) * kHeight, 1.f);
        D3D11_TEXTURE2D_DESC waterDepthDesc{};
        waterDepthDesc.Width = kWidth;
        waterDepthDesc.Height = kHeight;
        waterDepthDesc.MipLevels = 1u;
        waterDepthDesc.ArraySize = 1u;
        waterDepthDesc.Format = DXGI_FORMAT_R32_FLOAT;
        waterDepthDesc.SampleDesc.Count = 1u;
        waterDepthDesc.Usage = D3D11_USAGE_IMMUTABLE;
        waterDepthDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA waterDepthInit{};
        waterDepthInit.pSysMem = farDepthPixels.data();
        waterDepthInit.SysMemPitch = static_cast<UINT>(kWidth * sizeof(float));
        BR_REQUIRE_HR(device_->CreateTexture2D(&waterDepthDesc, &waterDepthInit, waterSceneDepthTex_.put()),
                      "CreateTexture2D(waterSceneDepth)");

        D3D11_SHADER_RESOURCE_VIEW_DESC waterDepthSrvDesc{};
        waterDepthSrvDesc.Format = waterDepthDesc.Format;
        waterDepthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        waterDepthSrvDesc.Texture2D.MipLevels = 1u;
        BR_REQUIRE_HR(device_->CreateShaderResourceView(
                          waterSceneDepthTex_.get(), &waterDepthSrvDesc, waterSceneDepthSrv_.put()),
                      "CreateShaderResourceView(waterSceneDepth)");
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

    HRESULT submit(const pp::d3d11::OffscreenPassTarget& target,
                   const pp::DrawBatch& batch,
                   pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard) noexcept {
        return renderer_.submitBatch(target, batch, whiteSrv_.get(), blendMode);
    }

    HRESULT submitWithSrv(const pp::d3d11::OffscreenPassTarget& target,
                          const pp::DrawBatch& batch,
                          ID3D11ShaderResourceView* srv,
                          pp::d3d11::BlendMode blendMode = pp::d3d11::BlendMode::Standard) noexcept {
        return renderer_.submitBatch(target, batch, srv, blendMode);
    }

    pp::d3d11::D3D11Renderer& renderer() noexcept { return renderer_; }

    HRESULT submitWater(const pp::d3d11::OffscreenPassTarget& target,
                        const pp::DrawBatch& batch,
                        float fadeDepth = 4.f) noexcept {
        return renderer_.submitWaterBatch(
            target, batch, whiteSrv_.get(), waterSceneDepthSrv_.get(), fadeDepth);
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

    HRESULT drawBoundarySkybox(const pp::d3d11::OffscreenPassTarget& target,
                               const pp::d3d11::BoundarySkyboxParams& params) noexcept {
        return renderer_.drawBoundarySkybox(target, params);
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

    ID3D11Device* device() const noexcept { return device_.get(); }
    ID3D11DeviceContext* context() const noexcept { return context_.get(); }
    ID3D11Texture2D* depthTex() const noexcept { return depthTex_.get(); }
    ID3D11ShaderResourceView* whiteSrv() const noexcept { return whiteSrv_.get(); }
    ID3D11ShaderResourceView* waterSceneDepthSrv() const noexcept { return waterSceneDepthSrv_.get(); }
    const D3D11DeviceDiagnostics& deviceDiagnostics() const noexcept { return deviceDiagnostics_; }

private:
    D3D11DeviceDiagnostics deviceDiagnostics_{};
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
    ComRef<ID3D11Texture2D> waterSceneDepthTex_;
    ComRef<ID3D11ShaderResourceView> waterSceneDepthSrv_;
};

using WarpHarness = D3D11TestHarness;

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

pp::BoundaryFogPolicy makeUnclampedStockPolicy(const pp::BoundaryFogRange& rawOriginal,
                                               const pp::BoundaryFogRange& rawCustom,
                                               const std::array<float, 3>& fogColor) {
    const pp::BoundaryZonePolygon poly({
        {-1000.f, -1000.f},
        {1000.f, -1000.f},
        {1000.f, 1000.f},
        {-1000.f, 1000.f},
    });
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = rawOriginal;
    cfg.custom = rawCustom;
    cfg.color = fogColor;
    cfg.blendWidth = 200.f;
    cfg.farClipConstraint = pp::BoundaryFarClipConstraint::AllowStockBelowFogEnd;
    return pp::BoundaryFogPolicy(poly, cfg, 10.f);
}

void testMandatoryClampContractAndInvalidPolicyAllCallers(WarpHarness& harness) {
    // 1. Default range policy and enum validator.
    const pp::d3d11::OffscreenPassTarget defaults{};
    BR_REQUIRE(defaults.boundaryFogRangePolicy ==
               pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint);
    BR_REQUIRE(pp::d3d11::isValidBoundaryFogRangePolicy(
        pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint));
    BR_REQUIRE(pp::d3d11::isValidBoundaryFogRangePolicy(
        pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp));
    BR_REQUIRE(!pp::d3d11::isValidBoundaryFogRangePolicy(
        static_cast<pp::d3d11::BoundaryFogRangePolicy>(2)));
    BR_REQUIRE(!pp::d3d11::isValidBoundaryFogRangePolicy(
        static_cast<pp::d3d11::BoundaryFogRangePolicy>(255)));

    // 2. Invalid boundaryFogRangePolicy rejected with E_INVALIDARG across every D3D11 renderer
    //    caller (submitBatch, submitWaterBatch, drawBoundarySky(horizonY), drawBoundarySky(pitch, fov))
    //    without modifying the render target.
    const pp::BoundaryFogPolicy unclampedPolicy = makeStockHighTransitionPolicy();
    const pp::Point eye{0.f, 0.f, -1000.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const pp::DrawBatch quad = makeCameraFacingQuad(
        eye, cam, 50.f, 40.f, 40.f, kGeomRgb, pp::FogParams{});
    const float halfPiF = static_cast<float>(kPi * 0.5);

    harness.clear();
    for (std::uint8_t badRaw : std::array<std::uint8_t, 2>{{2u, 255u}}) {
        pp::d3d11::OffscreenPassTarget badTarget = harness.makeBaseTarget();
        badTarget.boundaryFog = &unclampedPolicy;
        badTarget.cameraXZ = pp::BoundaryPoint2D{eye.x, eye.z};
        badTarget.boundaryFogRangePolicy = static_cast<pp::d3d11::BoundaryFogRangePolicy>(badRaw);

        BR_REQUIRE(harness.submit(badTarget, quad) == E_INVALIDARG);
        BR_REQUIRE(harness.submitWater(badTarget, quad) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(badTarget, kSkyZenithColor) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(badTarget, kSkyZenithColor, 0.25f) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(badTarget, kSkyZenithColor, 0.f, halfPiF) == E_INVALIDARG);
    }
    {
        const FrameReadback frame = harness.readback();
        const Rgba8 center = frame.pixel(kWidth / 2u, kHeight / 2u);
        BR_EXPECT_RGB(center, kClearRgb, 2, "invalid range policy leaves color target untouched");
        BR_REQUIRE(center[3] == 0u);
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(kWidth / 2u, kHeight / 2u) == 1.f);
        }
    }

    // 3. Unclamped policy whose original farClip is too tiny to form a valid clamped fog span
    //    succeeds under RespectPolicyConstraint at deep interior (custom range active), yet fails
    //    closed with E_INVALIDARG under EnforceMandatoryClamp across every D3D11 renderer caller
    //    (proving all callers, including both sky overloads, enforce mandatory pre-blend clamping).
    constexpr float kUnclampableTinyFar = 1e-40f;
    BR_REQUIRE(kUnclampableTinyFar > 0.f && !std::isfinite(1.f / kUnclampableTinyFar));
    const pp::BoundaryFogPolicy unclampablePolicy = makeUnclampedStockPolicy(
        pp::BoundaryFogRange{15.625f, 125.f, kUnclampableTinyFar},
        pp::BoundaryFogRange{200.f, 400.f, 600.f},
        kStockDayFogColor);
    const pp::Point deepEye{0.f, 0.f, -800.f};
    const pp::CameraMatrices deepCam = makeTestCamera(deepEye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const pp::DrawBatch deepQuad = makeCameraFacingQuad(
        deepEye, deepCam, 50.f, 40.f, 40.f, kGeomRgb, pp::FogParams{});

    harness.clear();
    {
        pp::d3d11::OffscreenPassTarget mandatoryTarget = harness.makeBaseTarget();
        mandatoryTarget.boundaryFog = &unclampablePolicy;
        mandatoryTarget.cameraXZ = pp::BoundaryPoint2D{deepEye.x, deepEye.z};
        mandatoryTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        BR_REQUIRE(harness.submit(mandatoryTarget, deepQuad) == E_INVALIDARG);
        BR_REQUIRE(harness.submitWater(mandatoryTarget, deepQuad) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(mandatoryTarget, kSkyZenithColor) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(mandatoryTarget, kSkyZenithColor, 0.25f) == E_INVALIDARG);
        BR_REQUIRE(harness.drawBoundarySky(mandatoryTarget, kSkyZenithColor, 0.f, halfPiF) == E_INVALIDARG);

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(kWidth / 2u, kHeight / 2u), kClearRgb, 2,
                      "unclampable mandatory clamp rejects before drawing");
        BR_REQUIRE(frame.pixel(kWidth / 2u, kHeight / 2u)[3] == 0u);
    }
    {
        pp::d3d11::OffscreenPassTarget legacyTarget = harness.makeBaseTarget();
        legacyTarget.boundaryFog = &unclampablePolicy;
        legacyTarget.cameraXZ = pp::BoundaryPoint2D{deepEye.x, deepEye.z};
        legacyTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
        BR_REQUIRE_HR(harness.drawBoundarySky(legacyTarget, kSkyZenithColor, 0.f, halfPiF),
                      "unclampable policy still accepted under RespectPolicyConstraint at deep interior");
        BR_REQUIRE_HR(harness.submit(legacyTarget, deepQuad),
                      "unclampable submitBatch accepted under RespectPolicyConstraint at deep interior");
        BR_REQUIRE_HR(harness.submitWater(legacyTarget, deepQuad),
                      "unclampable submitWaterBatch accepted under RespectPolicyConstraint at deep interior");
    }
}

void testMandatoryClampSubmitBatchWithUnclampedPolicy(WarpHarness& harness) {
    // Actual unclamped stock day terrain13 policy (AllowStockBelowFogEnd: farClip 79.1875 < fogEnd 125).
    const pp::BoundaryFogPolicy unclampedDay13 = makeStockHighTransitionPolicy();
    const pp::BoundaryViewFogResult rawBoundaryView = unclampedDay13.evaluateViewFog({0.f, -1000.f});
    BR_REQUIRE(rawBoundaryView.fog.start == 15.625f &&
               rawBoundaryView.fog.end == 125.f &&
               rawBoundaryView.farClip == 79.1875f);
    BR_REQUIRE(rawBoundaryView.farClip < rawBoundaryView.fog.end);

    // Pre-clamped reference policy for exact pixel parity checks.
    const pp::BoundaryFogPolicy clampedDay13Ref = makeClampedStockTransitionPolicy(
        pp::BoundaryFogRange{15.625f, 125.f, 79.1875f}, kStockDayFogColor);

    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    auto renderSubmitQuad = [&](const pp::BoundaryFogPolicy& policy,
                                pp::d3d11::BoundaryFogRangePolicy rangePolicy,
                                pp::BoundaryPoint2D camXZ,
                                float depth,
                                const char* label,
                                bool enableGuard = false) -> FrameReadback {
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
        target.boundaryFogRangePolicy = rangePolicy;
        target.farClipGuard.enabled = enableGuard;
        BR_REQUIRE_HR(harness.submit(target, quad), label);
        return harness.readback();
    };

    // 1. Boundary camera {0, -1000}: direct comparison of EnforceMandatoryClamp vs
    //    RespectPolicyConstraint on the exact same unclamped policy object.
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};

        // d = 15 (< fogStart 15.625): 0% fog.
        const FrameReadback nearFrame = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 15.f, "mandatory submitBatch day13 boundary d=15");
        BR_EXPECT_RGB(nearFrame.pixel(cx, cy), kGeomRgb, 2, "mandatory submitBatch d=15 un-fogged");

        // d = 47.40625 (exact 50% of clamped [15.625, 79.1875] vs ~29.1% of unclamped [15.625, 125]).
        const FrameReadback clampedMid = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 47.40625f, "mandatory submitBatch day13 boundary d=47.40625");
        const FrameReadback rawMid = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 47.40625f, "respect submitBatch day13 boundary d=47.40625");
        const FrameReadback refMid = renderSubmitQuad(
            clampedDay13Ref, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 47.40625f, "ref clamped submitBatch day13 boundary d=47.40625");
        BR_EXPECT_RGB(clampedMid.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory submitBatch d=47.40625 reaches 50% stock fog");
        BR_EXPECT_RGB(clampedMid.pixel(cx, cy),
                      (Rgb8{refMid.pixel(cx, cy)[0], refMid.pixel(cx, cy)[1], refMid.pixel(cx, cy)[2]}), 1,
                      "mandatory submitBatch matches pre-clamped reference at d=47.40625");
        const float rawMidOpacity = static_cast<float>((47.40625 - 15.625) / (125.0 - 15.625));
        BR_EXPECT_RGB(rawMid.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, rawMidOpacity), 4,
                      "respect submitBatch preserves unclamped ~29% fog at d=47.40625");
        BR_REQUIRE(static_cast<int>(clampedMid.pixel(cx, cy)[1]) >= static_cast<int>(rawMid.pixel(cx, cy)[1]) + 30);
        BR_REQUIRE(static_cast<int>(clampedMid.pixel(cx, cy)[2]) >= static_cast<int>(rawMid.pixel(cx, cy)[2]) + 40);

        // d = 79.125 (farClip - 1/16): EnforceMandatoryClamp reaches full stock fog density;
        // RespectPolicyConstraint stays ~58% fogged.
        const FrameReadback clampedAtClip = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 79.125f, "mandatory submitBatch day13 boundary d=79.125");
        const FrameReadback rawAtClip = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 79.125f, "respect submitBatch day13 boundary d=79.125");
        BR_EXPECT_RGB(clampedAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory submitBatch reaches full stock fog immediately ahead of farClip");
        if (clampedAtClip.hasDepth) {
            BR_REQUIRE(clampedAtClip.depthAt(cx, cy) < 1.f);
        }
        const float rawClipOpacity = static_cast<float>((79.125 - 15.625) / (125.0 - 15.625));
        BR_EXPECT_RGB(rawAtClip.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, rawClipOpacity), 4,
                      "respect submitBatch stays partially fogged at d=79.125");
        BR_REQUIRE(static_cast<int>(clampedAtClip.pixel(cx, cy)[1]) >= static_cast<int>(rawAtClip.pixel(cx, cy)[1]) + 50);
        BR_REQUIRE(static_cast<int>(clampedAtClip.pixel(cx, cy)[2]) >= static_cast<int>(rawAtClip.pixel(cx, cy)[2]) + 70);

        // Guarded flag under EnforceMandatoryClamp stays inert since fogEnd <= farClip after clamping.
        const FrameReadback guardedClampedMid = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 47.40625f, "mandatory+guard submitBatch d=47.40625", true);
        BR_EXPECT_RGB(guardedClampedMid.pixel(cx, cy),
                      (Rgb8{clampedMid.pixel(cx, cy)[0], clampedMid.pixel(cx, cy)[1], clampedMid.pixel(cx, cy)[2]}), 1,
                      "mandatory submitBatch with farClipGuard enabled matches unguarded clamp");

        // d = 79.25 (farClip + 1/16) and d = 100: farClip 79.1875 preserved verbatim (GPU-clipped).
        for (float clippedDepth : std::array<float, 2>{{79.25f, 100.f}}) {
            const FrameReadback clipped = renderSubmitQuad(
                unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                boundaryCam, clippedDepth, "mandatory submitBatch day13 GPU clipped");
            BR_EXPECT_RGB(clipped.pixel(cx, cy), kClearRgb, 2,
                          "mandatory submitBatch preserves farClip at d=" + std::to_string(clippedDepth));
            if (clipped.hasDepth) {
                BR_REQUIRE(clipped.depthAt(cx, cy) == 1.f);
            }
        }

        // Exterior camera {0, -1010}: locked to clamped stock range {15.625, 79.1875, 79.1875}.
        const pp::BoundaryPoint2D exteriorCam{0.f, -1010.f};
        const FrameReadback extAtClip = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            exteriorCam, 79.125f, "mandatory submitBatch day13 exterior d=79.125");
        BR_EXPECT_RGB(extAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory submitBatch exterior d=79.125 reaches full stock fog");
        const FrameReadback extClipped = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            exteriorCam, 79.25f, "mandatory submitBatch day13 exterior d=79.25");
        BR_EXPECT_RGB(extClipped.pixel(cx, cy), kClearRgb, 2,
                      "mandatory submitBatch exterior d=79.25 GPU-clipped");
    }

    // 2. Pre-interpolation clamping through early/mid transition and preserved valid custom interior.
    {
        // Early transition {0, -950} (t = 0.25): clamped fogEnd (~112.40) < d=120 < farClip (~133.10)
        // reaches 100% fog, whereas unclamped fogEnd (~153.47) is only ~71.8% fogged.
        const pp::BoundaryPoint2D earlyCam{0.f, -950.f};
        const FrameReadback earlyClamped = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            earlyCam, 120.f, "mandatory submitBatch early transition d=120");
        const FrameReadback earlyRaw = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            earlyCam, 120.f, "respect submitBatch early transition d=120");
        BR_EXPECT_RGB(earlyClamped.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory submitBatch early transition d=120 full fog (clamped before blend)");
        BR_REQUIRE(static_cast<int>(earlyClamped.pixel(cx, cy)[1]) >= static_cast<int>(earlyRaw.pixel(cx, cy)[1]) + 35);
        BR_REQUIRE(static_cast<int>(earlyClamped.pixel(cx, cy)[2]) >= static_cast<int>(earlyRaw.pixel(cx, cy)[2]) + 50);
        const FrameReadback earlyClipped = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            earlyCam, 145.f, "mandatory submitBatch early transition d=145");
        BR_EXPECT_RGB(earlyClipped.pixel(cx, cy), kClearRgb, 2,
                      "mandatory submitBatch early transition d=145 GPU-clipped");

        // Mid transition {0, -900} (t = 0.5): clamped {107.8125, 239.59375, 339.59375}
        // vs unclamped {107.8125, 262.5, 339.59375}.
        const pp::BoundaryPoint2D midCam{0.f, -900.f};
        const FrameReadback midHalf = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            midCam, 173.703125f, "mandatory submitBatch mid transition d=173.703125");
        BR_EXPECT_RGB(midHalf.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory submitBatch mid transition d=173.703125 50% fog");
        const FrameReadback midFull = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            midCam, 245.f, "mandatory submitBatch mid transition d=245");
        const FrameReadback midRaw = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            midCam, 245.f, "respect submitBatch mid transition d=245");
        BR_EXPECT_RGB(midFull.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory submitBatch mid transition d=245 full fog");
        BR_REQUIRE(static_cast<int>(midFull.pixel(cx, cy)[2]) >= static_cast<int>(midRaw.pixel(cx, cy)[2]) + 18);
        const FrameReadback midClipped = renderSubmitQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            midCam, 360.f, "mandatory submitBatch mid transition d=360");
        BR_EXPECT_RGB(midClipped.pixel(cx, cy), kClearRgb, 2,
                      "mandatory submitBatch mid transition d=360 GPU-clipped");

        // Deep interior {0, -800}: valid custom {200, 400, 600} preserved verbatim.
        const pp::BoundaryPoint2D deepCam{0.f, -800.f};
        BR_EXPECT_RGB(renderSubmitQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 145.f, "mandatory submitBatch deep d=145").pixel(cx, cy),
                      kGeomRgb, 2, "mandatory submitBatch deep d=145 0% fog");
        BR_EXPECT_RGB(renderSubmitQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 300.f, "mandatory submitBatch deep d=300").pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory submitBatch deep d=300 50% fog");
        BR_EXPECT_RGB(renderSubmitQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 500.f, "mandatory submitBatch deep d=500").pixel(cx, cy),
                      solidStockDayRgb, 2, "mandatory submitBatch deep d=500 100% fog");
        BR_EXPECT_RGB(renderSubmitQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 650.f, "mandatory submitBatch deep d=650").pixel(cx, cy),
                      kClearRgb, 2, "mandatory submitBatch deep d=650 GPU-clipped");
    }

    // 3. Unclamped custom range {100, 300, 220} is also clamped at deep interior to {100, 220, 220}.
    {
        const pp::BoundaryFogPolicy unclampedCustom = makeUnclampedStockPolicy(
            pp::BoundaryFogRange{15.625f, 125.f, 79.1875f},
            pp::BoundaryFogRange{100.f, 300.f, 220.f},
            kStockDayFogColor);
        const pp::BoundaryPoint2D deepCam{0.f, -800.f};

        const FrameReadback mid = renderSubmitQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            deepCam, 160.f, "mandatory submitBatch unclamped custom d=160");
        BR_EXPECT_RGB(mid.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory submitBatch clamps custom range: d=160 is 50% fog");

        const FrameReadback atClip = renderSubmitQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            deepCam, 219.5f, "mandatory submitBatch unclamped custom d=219.5");
        const FrameReadback rawAtClip = renderSubmitQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            deepCam, 219.5f, "respect submitBatch unclamped custom d=219.5");
        BR_EXPECT_RGB(atClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory submitBatch clamps custom range: d=219.5 full fog");
        BR_REQUIRE(static_cast<int>(atClip.pixel(cx, cy)[2]) >= static_cast<int>(rawAtClip.pixel(cx, cy)[2]) + 70);

        const FrameReadback clipped = renderSubmitQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            deepCam, 220.5f, "mandatory submitBatch unclamped custom d=220.5");
        BR_EXPECT_RGB(clipped.pixel(cx, cy), kClearRgb, 2,
                      "mandatory submitBatch clamps custom range: d=220.5 GPU-clipped");
    }

    // 4. Unclamped original with fogStart >= farClip ({90, 150, 75}) scales fogStart proportionally
    //    to {45, 75, 75}, and preserves stock dusk fog color.
    {
        const pp::BoundaryFogPolicy startPastClip = makeUnclampedStockPolicy(
            pp::BoundaryFogRange{90.f, 150.f, 75.f},
            pp::BoundaryFogRange{200.f, 400.f, 600.f},
            kStockDuskFogColor);
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const Rgb8 solidDuskRgb = expectedFoggedRgb(kGeomRgb, kStockDuskFogColor, 1.f);

        BR_EXPECT_RGB(renderSubmitQuad(
                          startPastClip, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 40.f, "mandatory submitBatch start>=clip d=40").pixel(cx, cy),
                      kGeomRgb, 2, "mandatory submitBatch start>=clip d=40 0% fog");
        BR_EXPECT_RGB(renderSubmitQuad(
                          startPastClip, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 60.f, "mandatory submitBatch start>=clip d=60").pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDuskFogColor, 0.5f), 4,
                      "mandatory submitBatch start>=clip d=60 50% dusk fog");
        const FrameReadback atClip = renderSubmitQuad(
            startPastClip, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 74.875f, "mandatory submitBatch start>=clip d=74.875");
        const FrameReadback rawAtClip = renderSubmitQuad(
            startPastClip, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 74.875f, "respect submitBatch start>=clip d=74.875");
        BR_EXPECT_RGB(atClip.pixel(cx, cy), solidDuskRgb, 2,
                      "mandatory submitBatch start>=clip d=74.875 full dusk fog");
        BR_EXPECT_RGB(rawAtClip.pixel(cx, cy), kGeomRgb, 2,
                      "respect submitBatch start>=clip d=74.875 un-fogged (< fogStart 90)");
        BR_EXPECT_RGB(renderSubmitQuad(
                          startPastClip, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 75.25f, "mandatory submitBatch start>=clip d=75.25").pixel(cx, cy),
                      kClearRgb, 2, "mandatory submitBatch start>=clip d=75.25 GPU-clipped");
    }

    // 5. Terrain24 day2 ({0, 62.5, 79.1875} under AllowStockBelowFogEnd) already has fogEnd <= farClip
    //    and is preserved verbatim; Terrain13 dusk UI LOW ({31.25, 125, 71.9375}) clamps to 71.9375.
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};

        const pp::BoundaryFogPolicy terrain24Allow = makeUnclampedStockPolicy(
            pp::BoundaryFogRange{0.f, 62.5f, 79.1875f},
            pp::BoundaryFogRange{200.f, 400.f, 600.f},
            kStockDay2FogColor);
        const Rgb8 solidDay2Rgb = expectedFoggedRgb(kGeomRgb, kStockDay2FogColor, 1.f);
        BR_EXPECT_RGB(renderSubmitQuad(
                          terrain24Allow, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 31.25f, "mandatory submitBatch terrain24 d=31.25").pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDay2FogColor, 0.5f), 4,
                      "mandatory submitBatch preserves terrain24 fogEnd=62.5 at d=31.25");
        BR_EXPECT_RGB(renderSubmitQuad(
                          terrain24Allow, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 62.5f, "mandatory submitBatch terrain24 d=62.5").pixel(cx, cy),
                      solidDay2Rgb, 2, "mandatory submitBatch terrain24 reaches full fog at 62.5");
        BR_EXPECT_RGB(renderSubmitQuad(
                          terrain24Allow, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 75.f, "mandatory submitBatch terrain24 d=75").pixel(cx, cy),
                      solidDay2Rgb, 2, "mandatory submitBatch terrain24 d=75 unclipped");
        BR_EXPECT_RGB(renderSubmitQuad(
                          terrain24Allow, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 85.f, "mandatory submitBatch terrain24 d=85").pixel(cx, cy),
                      kClearRgb, 2, "mandatory submitBatch terrain24 d=85 GPU-clipped");

        const pp::BoundaryFogPolicy duskLowUnclamped = makeUnclampedStockPolicy(
            pp::BoundaryFogRange{31.25f, 125.f, 71.9375f},
            pp::BoundaryFogRange{200.f, 400.f, 600.f},
            kStockDuskFogColor);
        const Rgb8 solidDuskRgb = expectedFoggedRgb(kGeomRgb, kStockDuskFogColor, 1.f);
        BR_EXPECT_RGB(renderSubmitQuad(
                          duskLowUnclamped, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 25.f, "mandatory submitBatch dusk low d=25").pixel(cx, cy),
                      kGeomRgb, 2, "mandatory submitBatch dusk low d=25 0% fog");
        BR_EXPECT_RGB(renderSubmitQuad(
                          duskLowUnclamped, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 51.59375f, "mandatory submitBatch dusk low d=51.59375").pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDuskFogColor, 0.5f), 4,
                      "mandatory submitBatch dusk low d=51.59375 50% dusk fog");
        const FrameReadback duskAtClip = renderSubmitQuad(
            duskLowUnclamped, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 71.875f, "mandatory submitBatch dusk low d=71.875");
        const FrameReadback duskRawAtClip = renderSubmitQuad(
            duskLowUnclamped, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 71.875f, "respect submitBatch dusk low d=71.875");
        BR_EXPECT_RGB(duskAtClip.pixel(cx, cy), solidDuskRgb, 2,
                      "mandatory submitBatch dusk low d=71.875 full dusk fog");
        BR_REQUIRE(static_cast<int>(duskAtClip.pixel(cx, cy)[1]) >= static_cast<int>(duskRawAtClip.pixel(cx, cy)[1]) + 45);
        BR_EXPECT_RGB(renderSubmitQuad(
                          duskLowUnclamped, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          boundaryCam, 72.f, "mandatory submitBatch dusk low d=72").pixel(cx, cy),
                      kClearRgb, 2, "mandatory submitBatch dusk low d=72 GPU-clipped");
    }
}

void testMandatoryClampWaterBatchWithUnclampedPolicy(WarpHarness& harness) {
    const pp::BoundaryFogPolicy unclampedDay13 = makeStockHighTransitionPolicy();
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    auto renderWaterQuad = [&](const pp::BoundaryFogPolicy& policy,
                               pp::d3d11::BoundaryFogRangePolicy rangePolicy,
                               pp::BoundaryPoint2D camXZ,
                               float depth,
                               pp::DepthMode depthMode,
                               std::uint8_t vertexAlpha,
                               const std::array<float, 4>& clearRgba,
                               const char* label) -> FrameReadback {
        const pp::Point eye{camXZ.x, 0.f, camXZ.y};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        const pp::BoundaryDistanceSample dist = policy.measureDistance({centerWorld.x, centerWorld.z});
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);
        BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

        pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});
        quad.state.depth = depthMode;
        if (vertexAlpha < 255u) {
            quad.state.alpha = pp::AlphaMode::AlphaBlend;
            quad.state.vertexColor = pp::VertexColorMode::ModulateRgba;
            for (pp::SceneVertex& v : quad.vertices) {
                v.alpha = vertexAlpha;
            }
        } else if (depthMode == pp::DepthMode::ReadOnly) {
            quad.state.alpha = pp::AlphaMode::AlphaBlend;
        }

        harness.clear(clearRgba);
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        target.boundaryFogRangePolicy = rangePolicy;
        BR_REQUIRE_HR(harness.submitWater(target, quad), label);
        return harness.readback();
    };

    // 1. Boundary {0, -1000} with DepthMode::ReadWrite (opaque water writes depth) and
    //    DepthMode::ReadOnly (no depth write): EnforceMandatoryClamp vs RespectPolicyConstraint
    //    on the same actual unclamped policy.
    for (pp::DepthMode mode : std::array<pp::DepthMode, 2>{{pp::DepthMode::ReadWrite, pp::DepthMode::ReadOnly}}) {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const bool expectDepthWrite = (mode == pp::DepthMode::ReadWrite);

        const FrameReadback nearFrame = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 15.f, mode, 255u, kClearColor, "mandatory water boundary d=15");
        BR_EXPECT_RGB(nearFrame.pixel(cx, cy), kGeomRgb, 2, "mandatory water d=15 0% fog");
        if (nearFrame.hasDepth) {
            BR_REQUIRE(expectDepthWrite ? (nearFrame.depthAt(cx, cy) < 1.f)
                                        : (nearFrame.depthAt(cx, cy) == 1.f));
        }

        const FrameReadback clampedMid = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 47.40625f, mode, 255u, kClearColor, "mandatory water boundary d=47.40625");
        const FrameReadback rawMid = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 47.40625f, mode, 255u, kClearColor, "respect water boundary d=47.40625");
        BR_EXPECT_RGB(clampedMid.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory water d=47.40625 reaches 50% stock fog");
        BR_REQUIRE(static_cast<int>(clampedMid.pixel(cx, cy)[1]) >= static_cast<int>(rawMid.pixel(cx, cy)[1]) + 30);
        BR_REQUIRE(static_cast<int>(clampedMid.pixel(cx, cy)[2]) >= static_cast<int>(rawMid.pixel(cx, cy)[2]) + 40);

        const FrameReadback clampedAtClip = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 79.125f, mode, 255u, kClearColor, "mandatory water boundary d=79.125");
        const FrameReadback rawAtClip = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 79.125f, mode, 255u, kClearColor, "respect water boundary d=79.125");
        BR_EXPECT_RGB(clampedAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory water d=79.125 reaches full stock fog density ahead of farClip");
        if (clampedAtClip.hasDepth) {
            BR_REQUIRE(expectDepthWrite ? (clampedAtClip.depthAt(cx, cy) < 1.f)
                                        : (clampedAtClip.depthAt(cx, cy) == 1.f));
        }
        const float rawClipOpacity = static_cast<float>((79.125 - 15.625) / (125.0 - 15.625));
        BR_EXPECT_RGB(rawAtClip.pixel(cx, cy), expectedFoggedRgb(kGeomRgb, kStockDayFogColor, rawClipOpacity), 4,
                      "respect water d=79.125 preserves unclamped partial fog");
        BR_REQUIRE(static_cast<int>(clampedAtClip.pixel(cx, cy)[1]) >= static_cast<int>(rawAtClip.pixel(cx, cy)[1]) + 50);
        BR_REQUIRE(static_cast<int>(clampedAtClip.pixel(cx, cy)[2]) >= static_cast<int>(rawAtClip.pixel(cx, cy)[2]) + 70);

        for (float clippedDepth : std::array<float, 2>{{79.25f, 100.f}}) {
            const FrameReadback clipped = renderWaterQuad(
                unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                boundaryCam, clippedDepth, mode, 255u, kClearColor, "mandatory water boundary GPU clipped");
            BR_EXPECT_RGB(clipped.pixel(cx, cy), kClearRgb, 2,
                          "mandatory water preserves farClip at d=" + std::to_string(clippedDepth));
            if (clipped.hasDepth) {
                BR_REQUIRE(clipped.depthAt(cx, cy) == 1.f);
            }
        }
    }

    // 2. Partial-alpha water (ReadWrite two-pass translucent fringe, vertex alpha 128) over black:
    //    blends clamped full stock fog color without writing depth, and clips beyond farClip.
    {
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const std::array<float, 4> blackClear{0.f, 0.f, 0.f, 1.f};
        const FrameReadback translucentClamped = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 79.125f, pp::DepthMode::ReadWrite, 128u, blackClear,
            "mandatory translucent water boundary d=79.125");
        const FrameReadback translucentRaw = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            boundaryCam, 79.125f, pp::DepthMode::ReadWrite, 128u, blackClear,
            "respect translucent water boundary d=79.125");
        const Rgb8 expectedBlendedClamped{
            static_cast<std::uint8_t>(std::lround(static_cast<double>(solidStockDayRgb[0]) * 128.0 / 255.0)),
            static_cast<std::uint8_t>(std::lround(static_cast<double>(solidStockDayRgb[1]) * 128.0 / 255.0)),
            static_cast<std::uint8_t>(std::lround(static_cast<double>(solidStockDayRgb[2]) * 128.0 / 255.0)),
        };
        BR_EXPECT_RGB(translucentClamped.pixel(cx, cy), expectedBlendedClamped, 3,
                      "mandatory translucent water d=79.125 blends full stock fog color");
        BR_REQUIRE(static_cast<int>(translucentClamped.pixel(cx, cy)[1]) >=
                   static_cast<int>(translucentRaw.pixel(cx, cy)[1]) + 25);
        BR_REQUIRE(static_cast<int>(translucentClamped.pixel(cx, cy)[2]) >=
                   static_cast<int>(translucentRaw.pixel(cx, cy)[2]) + 35);
        if (translucentClamped.hasDepth) {
            BR_REQUIRE(translucentClamped.depthAt(cx, cy) == 1.f);
        }

        const FrameReadback translucentClipped = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            boundaryCam, 79.25f, pp::DepthMode::ReadWrite, 128u, blackClear,
            "mandatory translucent water boundary d=79.25");
        BR_EXPECT_RGB(translucentClipped.pixel(cx, cy), (Rgb8{0u, 0u, 0u}), 2,
                      "mandatory translucent water d=79.25 GPU-clipped");
        if (translucentClipped.hasDepth) {
            BR_REQUIRE(translucentClipped.depthAt(cx, cy) == 1.f);
        }
    }

    // 3. Pre-interpolation clamp in early transition, preserved valid custom interior, clamped
    //    unclamped custom range, and mandatory polygon wall opacity on submitWaterBatch.
    {
        const pp::BoundaryPoint2D earlyCam{0.f, -950.f};
        const FrameReadback earlyClamped = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            earlyCam, 120.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
            "mandatory water early transition d=120");
        const FrameReadback earlyRaw = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            earlyCam, 120.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
            "respect water early transition d=120");
        BR_EXPECT_RGB(earlyClamped.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory water early transition d=120 full stock fog");
        BR_REQUIRE(static_cast<int>(earlyClamped.pixel(cx, cy)[1]) >= static_cast<int>(earlyRaw.pixel(cx, cy)[1]) + 35);
        BR_REQUIRE(static_cast<int>(earlyClamped.pixel(cx, cy)[2]) >= static_cast<int>(earlyRaw.pixel(cx, cy)[2]) + 50);
        const FrameReadback earlyClipped = renderWaterQuad(
            unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            earlyCam, 145.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
            "mandatory water early transition d=145");
        BR_EXPECT_RGB(earlyClipped.pixel(cx, cy), kClearRgb, 2,
                      "mandatory water early transition d=145 GPU-clipped");

        const pp::BoundaryPoint2D deepCam{0.f, -800.f};
        BR_EXPECT_RGB(renderWaterQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 145.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
                          "mandatory water deep d=145").pixel(cx, cy),
                      kGeomRgb, 2, "mandatory water deep d=145 0% fog");
        BR_EXPECT_RGB(renderWaterQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 300.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
                          "mandatory water deep d=300").pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "mandatory water deep d=300 50% fog");
        BR_EXPECT_RGB(renderWaterQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 500.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
                          "mandatory water deep d=500").pixel(cx, cy),
                      solidStockDayRgb, 2, "mandatory water deep d=500 100% fog");
        BR_EXPECT_RGB(renderWaterQuad(
                          unclampedDay13, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 650.f, pp::DepthMode::ReadWrite, 255u, kClearColor,
                          "mandatory water deep d=650").pixel(cx, cy),
                      kClearRgb, 2, "mandatory water deep d=650 GPU-clipped");

        // Unclamped custom range {100, 300, 220} clamped to {100, 220, 220} on submitWaterBatch.
        const pp::BoundaryFogPolicy unclampedCustom = makeUnclampedStockPolicy(
            pp::BoundaryFogRange{15.625f, 125.f, 79.1875f},
            pp::BoundaryFogRange{100.f, 300.f, 220.f},
            kStockDayFogColor);
        const FrameReadback customAtClip = renderWaterQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
            deepCam, 219.5f, pp::DepthMode::ReadWrite, 255u, kClearColor,
            "mandatory water unclamped custom d=219.5");
        const FrameReadback customRawAtClip = renderWaterQuad(
            unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
            deepCam, 219.5f, pp::DepthMode::ReadWrite, 255u, kClearColor,
            "respect water unclamped custom d=219.5");
        BR_EXPECT_RGB(customAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "mandatory water unclamped custom d=219.5 full stock fog");
        BR_REQUIRE(static_cast<int>(customAtClip.pixel(cx, cy)[2]) >=
                   static_cast<int>(customRawAtClip.pixel(cx, cy)[2]) + 70);
        BR_EXPECT_RGB(renderWaterQuad(
                          unclampedCustom, pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
                          deepCam, 220.5f, pp::DepthMode::ReadWrite, 255u, kClearColor,
                          "mandatory water unclamped custom d=220.5").pixel(cx, cy),
                      kClearRgb, 2, "mandatory water unclamped custom d=220.5 GPU-clipped");

        // Mandatory polygon wall opacity still enforced on water quad crossing +X wall (x = 1000).
        const pp::Point wallEye{850.f, 0.f, -130.f};
        const pp::CameraMatrices wallCam = makeTestCamera(wallEye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::DrawBatch wallWater = makeCameraFacingQuad(
            wallEye, wallCam, 170.f, 170.f * 1.1f, 170.f * 1.1f, kGeomRgb, pp::FogParams{});
        harness.clear();
        pp::d3d11::OffscreenPassTarget wallTarget = harness.makeBaseTarget();
        wallTarget.boundaryFog = &unclampedDay13;
        wallTarget.cameraXZ = pp::BoundaryPoint2D{wallEye.x, wallEye.z};
        wallTarget.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
        BR_REQUIRE_HR(harness.submitWater(wallTarget, wallWater), "mandatory water +X polygon wall");
        const FrameReadback wallFrame = harness.readback();
        BR_EXPECT_RGB(wallFrame.pixel(32u, cy), kGeomRgb, 2, "mandatory water interior side un-fogged");
        BR_EXPECT_RGB(wallFrame.pixel(248u, cy), solidStockDayRgb, 2, "mandatory water exterior side full wall fog");
    }
}

void testMandatoryClampSkyBothOverloadsAndFullFrameComposition(WarpHarness& harness) {
    const pp::BoundaryFogPolicy unclampedDay13 = makeStockHighTransitionPolicy();
    const pp::BoundaryFogPolicy unclampedDuskLow = makeUnclampedStockPolicy(
        pp::BoundaryFogRange{31.25f, 125.f, 71.9375f},
        pp::BoundaryFogRange{200.f, 400.f, 600.f},
        kStockDuskFogColor);
    const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);
    const Rgb8 solidStockDuskRgb = expectedFoggedRgb(kGeomRgb, kStockDuskFogColor, 1.f);
    const float halfPiF = static_cast<float>(kPi * 0.5);
    const float atanHalfF = static_cast<float>(std::atan(0.5));
    const std::array<std::uint32_t, 6> sampleRows{{0u, 32u, 64u, 127u, 128u, 255u}};

    // 1. Both drawBoundarySky overloads (horizonY and pitch/FOV) with actual unclamped policies
    //    and EnforceMandatoryClamp preserve stock fog color, blendFactor progression, and depth.
    for (pp::BoundaryPoint2D camXZ : std::array<pp::BoundaryPoint2D, 2>{{{0.f, -1000.f}, {0.f, -1010.f}}}) {
        harness.clearWithDepth(kClearColor, 0.5f);
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &unclampedDay13;
        target.cameraXZ = camXZ;
        target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, 0.5f),
                      "mandatory drawBoundarySky(horizonY) boundary/exterior");
        const FrameReadback horizonFrame = harness.readback();
        for (std::uint32_t py : sampleRows) {
            BR_EXPECT_RGB(horizonFrame.pixel(128u, py), solidStockDayRgb, 2,
                          "mandatory sky(horizonY) boundary/exterior solid stock fog py=" + std::to_string(py));
            BR_REQUIRE(horizonFrame.pixel(128u, py)[3] == 255u);
            if (horizonFrame.hasDepth) {
                BR_REQUIRE(horizonFrame.depthAt(128u, py) == 0.5f);
            }
        }

        harness.clearWithDepth(kClearColor, 0.5f);
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, -atanHalfF, halfPiF),
                      "mandatory drawBoundarySky(pitch, fov) boundary/exterior");
        const FrameReadback pitchFrame = harness.readback();
        for (std::uint32_t py : sampleRows) {
            BR_EXPECT_RGB(pitchFrame.pixel(128u, py), solidStockDayRgb, 2,
                          "mandatory sky(pitch, fov) boundary/exterior solid stock fog py=" + std::to_string(py));
            BR_REQUIRE(pitchFrame.pixel(128u, py)[3] == 255u);
            if (pitchFrame.hasDepth) {
                BR_REQUIRE(pitchFrame.depthAt(128u, py) == 0.5f);
            }
        }
    }

    // Mid-transition (blendFactor = 0.5) and deep interior (blendFactor = 1.0) on both overloads
    // with shifted horizons 0.25 (-atan(0.5)) and 0.75 (+atan(0.5)).
    for (pp::BoundaryPoint2D camXZ : std::array<pp::BoundaryPoint2D, 2>{{{0.f, -900.f}, {0.f, -800.f}}}) {
        const float expectedBlend = unclampedDay13.evaluateViewFog(camXZ).blendFactor;
        BR_REQUIRE(expectedBlend == 0.5f || expectedBlend == 1.f);

        struct HorizonPair {
            float horizonY;
            float pitchRadians;
        };
        for (const HorizonPair& hp : std::array<HorizonPair, 2>{{{0.25f, -atanHalfF}, {0.75f, atanHalfF}}}) {
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &unclampedDay13;
            target.cameraXZ = camXZ;
            target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, hp.horizonY),
                          "mandatory drawBoundarySky(horizonY) interior/transition");
            const FrameReadback horizonFrame = harness.readback();

            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, hp.pitchRadians, halfPiF),
                          "mandatory drawBoundarySky(pitch, fov) interior/transition");
            const FrameReadback pitchFrame = harness.readback();

            for (std::uint32_t py : sampleRows) {
                const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
                const Rgb8 expected = expectedBoundarySkyRgb(
                    kStockDayFogColor, kSkyZenithColor, expectedBlend, normY, hp.horizonY);
                const Rgba8 hPx = horizonFrame.pixel(128u, py);
                const Rgba8 pPx = pitchFrame.pixel(128u, py);
                BR_EXPECT_RGB(hPx, expected, 3, "mandatory sky(horizonY) gradient py=" + std::to_string(py));
                BR_EXPECT_RGB(pPx, (Rgb8{hPx[0], hPx[1], hPx[2]}), 1,
                              "mandatory sky(pitch, fov) matches horizonY py=" + std::to_string(py));
                BR_REQUIRE(hPx[3] == 255u && pPx[3] == 255u);
            }
        }
    }

    // Stock dusk fog color preserved under EnforceMandatoryClamp on both sky overloads.
    {
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &unclampedDuskLow;
        target.cameraXZ = pp::BoundaryPoint2D{0.f, -1000.f};
        target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        harness.clear();
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor),
                      "mandatory drawBoundarySky(horizonY) dusk");
        BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), solidStockDuskRgb, 2,
                      "mandatory sky(horizonY) preserves stock dusk fog color");

        harness.clear();
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, 0.f, halfPiF),
                      "mandatory drawBoundarySky(pitch, fov) dusk");
        BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), solidStockDuskRgb, 2,
                      "mandatory sky(pitch, fov) preserves stock dusk fog color");
    }

    // 2. Full-frame composition at boundary {0, -1000}: drawBoundarySky(pitch, fov) + receding
    //    terrain (submitBatch, left half) + receding water (submitWaterBatch, right half) using
    //    the exact same actual unclamped policy.
    //    EnforceMandatoryClamp brings both terrain and water to full stock fog color at py=160
    //    (depth=78.77) to meet clipped sky scanline py=159 (depth=81.27) seamlessly, whereas
    //    RespectPolicyConstraint on the same renderer/policy leaves a large clip seam on both.
    {
        const pp::Point eye{0.f, 0.f, -1000.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const std::array<pp::Point, 4> leftTerrainCorners{{
            {-120.f, -20.f, eye.z + 18.f},
            {-2.f, -20.f, eye.z + 18.f},
            {-2.f, -20.f, eye.z + 950.f},
            {-120.f, -20.f, eye.z + 950.f},
        }};
        const std::array<pp::Point, 4> rightWaterCorners{{
            {2.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 18.f},
            {120.f, -20.f, eye.z + 950.f},
            {2.f, -20.f, eye.z + 950.f},
        }};
        const pp::DrawBatch terrainBatch =
            makeWorldQuadBatch(leftTerrainCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});
        const pp::DrawBatch waterBatch =
            makeWorldQuadBatch(rightWaterCorners, kAltGeomRgb, cam.viewProjection, pp::FogParams{});
        const std::uint32_t terrainPx = 64u;
        const std::uint32_t waterPx = 192u;
        auto groundDepthAtRow = [](std::uint32_t py) noexcept -> float {
            return static_cast<float>(2560.0 / (static_cast<double>(py) - 127.5));
        };

        // Pass A: EnforceMandatoryClamp -> seamless sky/terrain/water horizon at farClip = 79.1875.
        {
            harness.clear();
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &unclampedDay13;
            target.cameraXZ = camXZ;
            target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
            BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, 0.f, halfPiF),
                          "full-frame mandatory sky");
            BR_REQUIRE_HR(harness.submit(target, terrainBatch), "full-frame mandatory terrain");
            BR_REQUIRE_HR(harness.submitWater(target, waterBatch), "full-frame mandatory water");

            const FrameReadback frame = harness.readback();
            for (std::uint32_t py : std::array<std::uint32_t, 2>{{240u, 181u}}) {
                const float depth = groundDepthAtRow(py);
                const float clampedOpacity = static_cast<float>((depth - 15.625f) / (79.1875f - 15.625f));
                BR_REQUIRE(clampedOpacity > 0.f && clampedOpacity <= 0.52f);
                BR_EXPECT_RGB(frame.pixel(terrainPx, py),
                              expectedFoggedRgb(kGeomRgb, kStockDayFogColor, clampedOpacity), 4,
                              "full-frame mandatory terrain visible py=" + std::to_string(py));
                BR_EXPECT_RGB(frame.pixel(waterPx, py),
                              expectedFoggedRgb(kAltGeomRgb, kStockDayFogColor, clampedOpacity), 4,
                              "full-frame mandatory water visible py=" + std::to_string(py));
                if (frame.hasDepth) {
                    BR_REQUIRE(frame.depthAt(terrainPx, py) < 1.f);
                    BR_REQUIRE(frame.depthAt(waterPx, py) < 1.f);
                }
            }

            const Rgba8 terrainBeforeClip = frame.pixel(terrainPx, 160u);
            const Rgba8 terrainAfterClip = frame.pixel(terrainPx, 159u);
            const Rgba8 waterBeforeClip = frame.pixel(waterPx, 160u);
            const Rgba8 waterAfterClip = frame.pixel(waterPx, 159u);
            BR_EXPECT_RGB(terrainBeforeClip, solidStockDayRgb, 4,
                          "full-frame mandatory terrain before clip reaches solid stock fog");
            BR_EXPECT_RGB(terrainAfterClip, solidStockDayRgb, 2,
                          "full-frame mandatory terrain clipped scanline reveals solid stock sky");
            BR_EXPECT_RGB(waterBeforeClip, solidStockDayRgb, 4,
                          "full-frame mandatory water before clip reaches solid stock fog");
            BR_EXPECT_RGB(waterAfterClip, solidStockDayRgb, 2,
                          "full-frame mandatory water clipped scanline reveals solid stock sky");
            for (std::size_t c = 0u; c < 3u; ++c) {
                BR_REQUIRE(std::abs(static_cast<int>(terrainBeforeClip[c]) - static_cast<int>(terrainAfterClip[c])) <= 4);
                BR_REQUIRE(std::abs(static_cast<int>(waterBeforeClip[c]) - static_cast<int>(waterAfterClip[c])) <= 4);
            }
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(terrainPx, 160u) < 1.f);
                BR_REQUIRE(frame.depthAt(terrainPx, 159u) == 1.f);
                BR_REQUIRE(frame.depthAt(waterPx, 160u) < 1.f);
                BR_REQUIRE(frame.depthAt(waterPx, 159u) == 1.f);
            }
        }

        // Pass B: Same unclamped policy with RespectPolicyConstraint immediately restores
        // unclamped stock behavior (stateless, no leaked clamp state across passes).
        {
            harness.clear();
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &unclampedDay13;
            target.cameraXZ = camXZ;
            target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
            BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, 0.f, halfPiF),
                          "full-frame respect sky");
            BR_REQUIRE_HR(harness.submit(target, terrainBatch), "full-frame respect terrain");
            BR_REQUIRE_HR(harness.submitWater(target, waterBatch), "full-frame respect water");

            const FrameReadback frame = harness.readback();
            const float depth160 = groundDepthAtRow(160u);
            const float rawOpacity160 = static_cast<float>((depth160 - 15.625f) / (125.f - 15.625f));
            const Rgba8 terrainBeforeClip = frame.pixel(terrainPx, 160u);
            const Rgba8 terrainAfterClip = frame.pixel(terrainPx, 159u);
            const Rgba8 waterBeforeClip = frame.pixel(waterPx, 160u);
            const Rgba8 waterAfterClip = frame.pixel(waterPx, 159u);

            BR_EXPECT_RGB(terrainBeforeClip,
                          expectedFoggedRgb(kGeomRgb, kStockDayFogColor, rawOpacity160), 4,
                          "full-frame respect terrain before clip stays unclamped");
            BR_EXPECT_RGB(waterBeforeClip,
                          expectedFoggedRgb(kAltGeomRgb, kStockDayFogColor, rawOpacity160), 4,
                          "full-frame respect water before clip stays unclamped");
            BR_EXPECT_RGB(terrainAfterClip, solidStockDayRgb, 2,
                          "full-frame respect clipped terrain reveals solid stock sky");
            BR_EXPECT_RGB(waterAfterClip, solidStockDayRgb, 2,
                          "full-frame respect clipped water reveals solid stock sky");
            BR_REQUIRE(static_cast<int>(terrainAfterClip[2]) >= static_cast<int>(terrainBeforeClip[2]) + 70);
            BR_REQUIRE(static_cast<int>(waterAfterClip[2]) >= static_cast<int>(waterBeforeClip[2]) + 70);
        }

        // Pass C: Null reset after EnforceMandatoryClamp restores unclipped legacy terrain & water.
        {
            harness.clear();
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = nullptr;
            target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;
            BR_REQUIRE_HR(harness.submit(target, terrainBatch), "post-mandatory null-reset terrain");
            BR_REQUIRE_HR(harness.submitWater(target, waterBatch), "post-mandatory null-reset water");

            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(terrainPx, 159u), kGeomRgb, 2,
                          "post-mandatory null-reset terrain unclipped at py=159");
            BR_EXPECT_RGB(frame.pixel(waterPx, 159u), kAltGeomRgb, 2,
                          "post-mandatory null-reset water unclipped at py=159");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(terrainPx, 159u) < 1.f);
                BR_REQUIRE(frame.depthAt(waterPx, 159u) < 1.f);
            }
        }
    }
}

void testProductionD3D11SubmitterContractAndRendering(WarpHarness& harness) {
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const float halfPiF = static_cast<float>(kPi * 0.5);
    const float atanHalfF = static_cast<float>(std::atan(0.5));
    const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    const pp::BoundaryFogPolicy clampedDay13 = makeClampedStockTransitionPolicy(
        pp::BoundaryFogRange{15.625f, 125.f, 79.1875f}, kStockDayFogColor);
    const pp::BoundaryFogPolicy unclampedDay13 = makeStockHighTransitionPolicy();
    const pp::BoundaryFogPolicy allowBelowInRange = makeUnclampedStockPolicy(
        pp::BoundaryFogRange{0.f, 62.5f, 79.1875f},
        pp::BoundaryFogRange{200.f, 400.f, 600.f},
        kStockDay2FogColor);

    const pp::Point boundaryEye{0.f, 0.f, -1000.f};
    const pp::BoundaryPoint2D boundaryCam{boundaryEye.x, boundaryEye.z};
    const pp::CameraMatrices cam = makeTestCamera(boundaryEye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const pp::FogParams legacyFog{true, 1.f, 2.f, kLegacyFogColor};

    const pp::DrawBatch quadMid = makeCameraFacingQuad(
        boundaryEye, cam, 47.40625f, 47.40625f * 0.5f, 47.40625f * 0.5f, kGeomRgb, pp::FogParams{});
    const pp::DrawBatch quadMidLegacyFog = makeCameraFacingQuad(
        boundaryEye, cam, 47.40625f, 47.40625f * 0.5f, 47.40625f * 0.5f, kGeomRgb, legacyFog);
    const pp::DrawBatch quadAtClip = makeCameraFacingQuad(
        boundaryEye, cam, 79.125f, 79.125f * 0.5f, 79.125f * 0.5f, kGeomRgb, legacyFog);
    const pp::DrawBatch quadPastClip = makeCameraFacingQuad(
        boundaryEye, cam, 79.25f, 79.25f * 0.5f, 79.25f * 0.5f, kGeomRgb, pp::FogParams{});

    pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
    prodTarget.boundaryFog = &clampedDay13;
    prodTarget.cameraXZ = boundaryCam;
    prodTarget.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

    // 1. Uninitialized ProductionD3D11Submitter fails closed with E_UNEXPECTED on all 4 entry points.
    pp::d3d11::ProductionD3D11Submitter submitter;
    BR_REQUIRE(!submitter.isInitialized());
    BR_REQUIRE(submitter.submitBatch(prodTarget, quadMid, harness.whiteSrv()) == E_UNEXPECTED);
    BR_REQUIRE(submitter.submitWaterBatch(
                   prodTarget, quadMid, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f) == E_UNEXPECTED);
    BR_REQUIRE(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.5f) == E_UNEXPECTED);
    BR_REQUIRE(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.f, halfPiF) == E_UNEXPECTED);

    BR_REQUIRE_HR(submitter.initialize(harness.device(), harness.context()),
                  "ProductionD3D11Submitter::initialize");
    BR_REQUIRE(submitter.isInitialized());
    BR_REQUIRE(submitter.featureLevel() >= D3D_FEATURE_LEVEL_11_0);

    // 2. Null-policy legacy fog rejection & mandatory-clamp bypass prevention across all 4 calls.
    auto expectAllFourInvalid = [&](const pp::d3d11::OffscreenPassTarget& target,
                                    const pp::DrawBatch& batch) {
        BR_REQUIRE(submitter.submitBatch(target, batch, harness.whiteSrv()) == E_INVALIDARG);
        BR_REQUIRE(!submitter.lastError().empty());
        BR_REQUIRE(submitter.submitWaterBatch(
                       target, batch, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f) == E_INVALIDARG);
        BR_REQUIRE(!submitter.lastError().empty());
        BR_REQUIRE(submitter.drawBoundarySky(target, kSkyZenithColor) == E_INVALIDARG);
        BR_REQUIRE(!submitter.lastError().empty());
        BR_REQUIRE(submitter.drawBoundarySky(target, kSkyZenithColor, 0.f, halfPiF) == E_INVALIDARG);
        BR_REQUIRE(!submitter.lastError().empty());
    };

    harness.clear();
    // 2a. Null policy with legacy batch fog enabled rejected on submitBatch/submitWaterBatch + both skies.
    for (pp::d3d11::BoundaryFogRangePolicy rangePolicy : std::array<pp::d3d11::BoundaryFogRangePolicy, 2>{{
             pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint,
             pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp,
         }}) {
        pp::d3d11::OffscreenPassTarget nullTarget = harness.makeBaseTarget();
        nullTarget.boundaryFog = nullptr;
        nullTarget.boundaryFogRangePolicy = rangePolicy;
        expectAllFourInvalid(nullTarget, quadMidLegacyFog);
    }
    // 2b. Bypass via RespectPolicyConstraint (default) rejected even with valid clamped policy.
    {
        pp::d3d11::OffscreenPassTarget bypassRangePolicy = prodTarget;
        bypassRangePolicy.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
        expectAllFourInvalid(bypassRangePolicy, quadMid);
    }
    // 2c. Invalid BoundaryFogRangePolicy enum rejected for both non-null and null targets.
    for (const pp::BoundaryFogPolicy* policyPtr : std::array<const pp::BoundaryFogPolicy*, 2>{{&clampedDay13, nullptr}}) {
        pp::d3d11::OffscreenPassTarget badEnumTarget = prodTarget;
        badEnumTarget.boundaryFog = policyPtr;
        badEnumTarget.boundaryFogRangePolicy = static_cast<pp::d3d11::BoundaryFogRangePolicy>(2u);
        expectAllFourInvalid(badEnumTarget, quadMid);
    }
    // 2d. Bypass via AllowStockBelowFogEnd policy rejected even with EnforceMandatoryClamp
    //     (both when fogEnd > farClip and when fogEnd <= farClip).
    for (const pp::BoundaryFogPolicy* nonProdPolicy :
         std::array<const pp::BoundaryFogPolicy*, 2>{{&unclampedDay13, &allowBelowInRange}}) {
        pp::d3d11::OffscreenPassTarget bypassConstraint = prodTarget;
        bypassConstraint.boundaryFog = nonProdPolicy;
        expectAllFourInvalid(bypassConstraint, quadMid);
    }
    // 2e. Non-finite cameraXZ rejected across all 4 calls.
    {
        pp::d3d11::OffscreenPassTarget nanTarget = prodTarget;
        nanTarget.cameraXZ = pp::BoundaryPoint2D{std::numeric_limits<float>::quiet_NaN(), 0.f};
        expectAllFourInvalid(nanTarget, quadMid);

        pp::d3d11::OffscreenPassTarget infTarget = prodTarget;
        infTarget.cameraXZ = pp::BoundaryPoint2D{0.f, std::numeric_limits<float>::infinity()};
        expectAllFourInvalid(infTarget, quadMid);
    }
    {
        const FrameReadback untouched = harness.readback();
        BR_EXPECT_RGB(untouched.pixel(cx, cy), kClearRgb, 2,
                      "ProductionD3D11Submitter rejections leave color target untouched");
        BR_REQUIRE(untouched.pixel(cx, cy)[3] == 0u);
        if (untouched.hasDepth) {
            BR_REQUIRE(untouched.depthAt(cx, cy) == 1.f);
        }
    }

    // 3. Permitted unfogged overview draws (boundaryFog == nullptr && !batch.fog.enabled)
    //    succeed on submitBatch and submitWaterBatch while both sky calls still reject null policy.
    {
        pp::d3d11::OffscreenPassTarget overviewTarget = harness.makeBaseTarget();
        overviewTarget.boundaryFog = nullptr;
        BR_REQUIRE(submitter.drawBoundarySky(overviewTarget, kSkyZenithColor) == E_INVALIDARG);
        BR_REQUIRE(submitter.drawBoundarySky(overviewTarget, kSkyZenithColor, 0.f, halfPiF) == E_INVALIDARG);

        harness.clear();
        BR_REQUIRE_HR(submitter.submitBatch(overviewTarget, quadMid, harness.whiteSrv()),
                      "ProductionD3D11Submitter unfogged overview submitBatch");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback overviewTerrain = harness.readback();
        BR_EXPECT_RGB(overviewTerrain.pixel(cx, cy), kGeomRgb, 2,
                      "ProductionD3D11Submitter unfogged overview submitBatch renders un-fogged");
        if (overviewTerrain.hasDepth) {
            BR_REQUIRE(overviewTerrain.depthAt(cx, cy) < 1.f);
        }

        harness.clear();
        BR_REQUIRE_HR(submitter.submitWaterBatch(
                          overviewTarget, quadMid, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f),
                      "ProductionD3D11Submitter unfogged overview submitWaterBatch");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback overviewWater = harness.readback();
        BR_EXPECT_RGB(overviewWater.pixel(cx, cy), kGeomRgb, 2,
                      "ProductionD3D11Submitter unfogged overview submitWaterBatch renders un-fogged");
        if (overviewWater.hasDepth) {
            BR_REQUIRE(overviewWater.depthAt(cx, cy) < 1.f);
        }
    }

    // 4. Mandatory clamped production rendering across submitBatch, submitWaterBatch, and both
    //    drawBoundarySky overloads preserving stock fog color and clipping cleanly at farClip.
    {
        // submitBatch: overrides decoy legacy fog, reaches 50% at d=47.40625, 100% stock fog at
        // d=79.125, and GPU-clips at d=79.25.
        harness.clear();
        BR_REQUIRE_HR(submitter.submitBatch(prodTarget, quadMidLegacyFog, harness.whiteSrv()),
                      "ProductionD3D11Submitter submitBatch d=47.40625");
        BR_REQUIRE(submitter.lastError().empty());
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy),
                      expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 0.5f), 4,
                      "ProductionD3D11Submitter submitBatch 50% stock fog overrides legacy fog");

        harness.clear();
        BR_REQUIRE_HR(submitter.submitBatch(prodTarget, quadAtClip, harness.whiteSrv()),
                      "ProductionD3D11Submitter submitBatch d=79.125");
        const FrameReadback terrainAtClip = harness.readback();
        BR_EXPECT_RGB(terrainAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter submitBatch full stock fog ahead of farClip");
        if (terrainAtClip.hasDepth) {
            BR_REQUIRE(terrainAtClip.depthAt(cx, cy) < 1.f);
        }

        harness.clear();
        BR_REQUIRE_HR(submitter.submitBatch(prodTarget, quadPastClip, harness.whiteSrv()),
                      "ProductionD3D11Submitter submitBatch d=79.25");
        const FrameReadback terrainPastClip = harness.readback();
        BR_EXPECT_RGB(terrainPastClip.pixel(cx, cy), kClearRgb, 2,
                      "ProductionD3D11Submitter submitBatch GPU-clipped past farClip");
        if (terrainPastClip.hasDepth) {
            BR_REQUIRE(terrainPastClip.depthAt(cx, cy) == 1.f);
        }

        // submitWaterBatch: reaches full stock fog at d=79.125 and GPU-clips at d=79.25.
        harness.clear();
        BR_REQUIRE_HR(submitter.submitWaterBatch(
                          prodTarget, quadAtClip, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f),
                      "ProductionD3D11Submitter submitWaterBatch d=79.125");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback waterAtClip = harness.readback();
        BR_EXPECT_RGB(waterAtClip.pixel(cx, cy), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter submitWaterBatch full stock fog ahead of farClip");
        if (waterAtClip.hasDepth) {
            BR_REQUIRE(waterAtClip.depthAt(cx, cy) < 1.f);
        }

        harness.clear();
        BR_REQUIRE_HR(submitter.submitWaterBatch(
                          prodTarget, quadPastClip, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f),
                      "ProductionD3D11Submitter submitWaterBatch d=79.25");
        const FrameReadback waterPastClip = harness.readback();
        BR_EXPECT_RGB(waterPastClip.pixel(cx, cy), kClearRgb, 2,
                      "ProductionD3D11Submitter submitWaterBatch GPU-clipped past farClip");
        if (waterPastClip.hasDepth) {
            BR_REQUIRE(waterPastClip.depthAt(cx, cy) == 1.f);
        }

        // Both drawBoundarySky overloads: solid stock fog + preserved depth at boundary, and
        // matching zenith-to-stock-fog gradient at deep interior with shifted horizon.
        harness.clearWithDepth(kClearColor, 0.5f);
        BR_REQUIRE_HR(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.5f),
                      "ProductionD3D11Submitter sky(horizonY) boundary");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback bndSkyH = harness.readback();
        BR_EXPECT_RGB(bndSkyH.pixel(cx, 0u), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter sky(horizonY) boundary solid stock fog");
        if (bndSkyH.hasDepth) {
            BR_REQUIRE(bndSkyH.depthAt(cx, 0u) == 0.5f);
        }

        harness.clearWithDepth(kClearColor, 0.5f);
        BR_REQUIRE_HR(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, atanHalfF, halfPiF),
                      "ProductionD3D11Submitter sky(pitch, fov) boundary");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback bndSkyP = harness.readback();
        BR_EXPECT_RGB(bndSkyP.pixel(cx, 0u), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter sky(pitch, fov) boundary solid stock fog");
        if (bndSkyP.hasDepth) {
            BR_REQUIRE(bndSkyP.depthAt(cx, 0u) == 0.5f);
        }

        pp::d3d11::OffscreenPassTarget deepTarget = prodTarget;
        deepTarget.cameraXZ = pp::BoundaryPoint2D{0.f, -800.f};
        harness.clear();
        BR_REQUIRE_HR(submitter.drawBoundarySky(deepTarget, kSkyZenithColor, 0.75f),
                      "ProductionD3D11Submitter sky(horizonY) interior");
        const FrameReadback intSkyH = harness.readback();
        harness.clear();
        BR_REQUIRE_HR(submitter.drawBoundarySky(deepTarget, kSkyZenithColor, atanHalfF, halfPiF),
                      "ProductionD3D11Submitter sky(pitch, fov) interior");
        const FrameReadback intSkyP = harness.readback();
        for (std::uint32_t py : std::array<std::uint32_t, 3>{{0u, 128u, 255u}}) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(
                kStockDayFogColor, kSkyZenithColor, 1.f, normY, 0.75f);
            const Rgba8 hPx = intSkyH.pixel(cx, py);
            const Rgba8 pPx = intSkyP.pixel(cx, py);
            BR_EXPECT_RGB(hPx, expected, 3,
                          "ProductionD3D11Submitter sky(horizonY) interior gradient py=" + std::to_string(py));
            BR_EXPECT_RGB(pPx, (Rgb8{hPx[0], hPx[1], hPx[2]}), 1,
                          "ProductionD3D11Submitter sky(pitch, fov) matches horizonY py=" + std::to_string(py));
            BR_REQUIRE(hPx[3] == 255u && pPx[3] == 255u);
        }

        // Combined production frame (sky + receding terrain + receding water) at boundary:
        // seamless solid stock fog color across farClip scanline py=160 -> py=159.
        const std::array<pp::Point, 4> leftTerrainCorners{{
            {-120.f, -20.f, boundaryEye.z + 18.f},
            {-2.f, -20.f, boundaryEye.z + 18.f},
            {-2.f, -20.f, boundaryEye.z + 950.f},
            {-120.f, -20.f, boundaryEye.z + 950.f},
        }};
        const std::array<pp::Point, 4> rightWaterCorners{{
            {2.f, -20.f, boundaryEye.z + 18.f},
            {120.f, -20.f, boundaryEye.z + 18.f},
            {120.f, -20.f, boundaryEye.z + 950.f},
            {2.f, -20.f, boundaryEye.z + 950.f},
        }};
        const pp::DrawBatch terrainBatch =
            makeWorldQuadBatch(leftTerrainCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});
        const pp::DrawBatch waterBatch =
            makeWorldQuadBatch(rightWaterCorners, kAltGeomRgb, cam.viewProjection, pp::FogParams{});

        harness.clear();
        BR_REQUIRE_HR(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.f, halfPiF),
                      "ProductionD3D11Submitter full-frame sky");
        BR_REQUIRE_HR(submitter.submitBatch(prodTarget, terrainBatch, harness.whiteSrv()),
                      "ProductionD3D11Submitter full-frame terrain");
        BR_REQUIRE_HR(submitter.submitWaterBatch(
                          prodTarget, waterBatch, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f),
                      "ProductionD3D11Submitter full-frame water");
        const FrameReadback composed = harness.readback();
        BR_EXPECT_RGB(composed.pixel(64u, 160u), solidStockDayRgb, 4,
                      "ProductionD3D11Submitter full-frame terrain reaches solid stock fog at clip");
        BR_EXPECT_RGB(composed.pixel(64u, 159u), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter full-frame terrain clipped row matches stock sky");
        BR_EXPECT_RGB(composed.pixel(192u, 160u), solidStockDayRgb, 4,
                      "ProductionD3D11Submitter full-frame water reaches solid stock fog at clip");
        BR_EXPECT_RGB(composed.pixel(192u, 159u), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter full-frame water clipped row matches stock sky");
        if (composed.hasDepth) {
            BR_REQUIRE(composed.depthAt(64u, 160u) < 1.f && composed.depthAt(64u, 159u) == 1.f);
            BR_REQUIRE(composed.depthAt(192u, 160u) < 1.f && composed.depthAt(192u, 159u) == 1.f);
        }
    }

    // 5. reset() clears state and returns all 4 entry points to E_UNEXPECTED.
    submitter.reset();
    BR_REQUIRE(!submitter.isInitialized());
    BR_REQUIRE(submitter.lastError().empty());
    BR_REQUIRE(submitter.submitBatch(prodTarget, quadMid, harness.whiteSrv()) == E_UNEXPECTED);
    BR_REQUIRE(submitter.submitWaterBatch(
                   prodTarget, quadMid, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f) == E_UNEXPECTED);
    BR_REQUIRE(submitter.drawBoundarySky(prodTarget, kSkyZenithColor) == E_UNEXPECTED);
    BR_REQUIRE(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.f, halfPiF) == E_UNEXPECTED);
}

void testTightClipOpaqueWaterMatchesTerrainRgb(WarpHarness& harness) {
    const pp::BoundaryFogPolicy policy = makeClampedStockTransitionPolicy(
        pp::BoundaryFogRange{15.625f, 125.f, 79.1875f}, kStockDayFogColor);
    const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
    const pp::Point eye{boundaryCam.x, 0.f, boundaryCam.y};
    const pp::BoundaryViewFogResult view = policy.evaluateViewFog(boundaryCam);
    BR_REQUIRE(view.blendFactor == 0.f);
    BR_REQUIRE(view.fog.start == 15.625f && view.fog.end == 79.1875f && view.farClip == 79.1875f);

    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);

    pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    target.boundaryFog = &policy;
    target.cameraXZ = boundaryCam;
    target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

    // Depths strictly inside the tight-clip transition window (linear fog in (0.52, 0.99)),
    // where old terrain and water horizon fog paths diverged.
    for (float depth : std::array<float, 3>{{58.f, 64.f, 68.f}}) {
        const pp::Point centerWorld = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, cx, cy);
        const pp::BoundaryDistanceSample dist = policy.measureDistance({centerWorld.x, centerWorld.z});
        BR_REQUIRE(policy.evaluateWallOpacity({centerWorld.x, centerWorld.z}).opacity == 0.f);
        BR_REQUIRE(dist.boundaryDistance > depth * 0.16f + policy.wallFadeWidth());

        const float linearOpacity = policy.evaluateCombinedFogOpacity(
            boundaryCam, depth, {centerWorld.x, centerWorld.z});
        BR_REQUIRE(linearOpacity > 0.52f && linearOpacity < 0.99f);

        const pp::DrawBatch quad = makeCameraFacingQuad(
            eye, cam, depth, depth * 0.5f, depth * 0.5f, kGeomRgb, pp::FogParams{});
        BR_REQUIRE(quad.state.alpha == pp::AlphaMode::Opaque &&
                   quad.state.depth == pp::DepthMode::ReadWrite);

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, quad), "tight-clip parity terrain");
        const FrameReadback terrain = harness.readback();

        harness.clear();
        BR_REQUIRE_HR(harness.submitWater(target, quad), "tight-clip parity opaque water");
        const FrameReadback water = harness.readback();

        const Rgba8 terrainPx = terrain.pixel(cx, cy);
        const Rgba8 waterPx = water.pixel(cx, cy);
        BR_REQUIRE(terrainPx[3] == 255u && waterPx[3] == 255u);
        BR_REQUIRE(terrainPx[2] > kGeomRgb[2] + 100 && terrainPx[2] < solidStockDayRgb[2]);
        BR_EXPECT_RGB(waterPx, (Rgb8{terrainPx[0], terrainPx[1], terrainPx[2]}), 1,
                      "tight-clip opaque water matches terrain RGB at d=" + std::to_string(depth));
        if (terrain.hasDepth && water.hasDepth) {
            BR_REQUIRE(terrain.depthAt(cx, cy) < 1.f && water.depthAt(cx, cy) < 1.f);
            BR_REQUIRE(std::abs(terrain.depthAt(cx, cy) - water.depthAt(cx, cy)) <= 1e-6f);
        }
    }
}

void testTerrainTintRegression() {
    auto check = [](float r,
                    float g,
                    float b,
                    const std::array<std::uint8_t, 4>& authored,
                    const std::array<std::uint8_t, 4>& expected,
                    const char* label,
                    int line) {
        const std::array<std::uint8_t, 4> actual = pp::applyTerrainTint(r, g, b, authored);
        if (actual != expected) {
            std::ostringstream oss;
            oss << label << " RGBA mismatch: actual=("
                << static_cast<int>(actual[0]) << ","
                << static_cast<int>(actual[1]) << ","
                << static_cast<int>(actual[2]) << ","
                << static_cast<int>(actual[3]) << ") expected=("
                << static_cast<int>(expected[0]) << ","
                << static_cast<int>(expected[1]) << ","
                << static_cast<int>(expected[2]) << ","
                << static_cast<int>(expected[3]) << ")";
            failTest(oss.str(), line);
        }
    };

    // Identity white (1, 1, 1) preserves all RGB values and authored alpha across the byte range.
    check(1.f, 1.f, 1.f, {0u, 0u, 0u, 255u}, {0u, 0u, 0u, 255u}, "identity white black", __LINE__);
    check(1.f, 1.f, 1.f, {255u, 255u, 255u, 255u}, {255u, 255u, 255u, 255u}, "identity white max", __LINE__);
    check(1.f, 1.f, 1.f, {37u, 142u, 219u, 173u}, {37u, 142u, 219u, 173u}, "identity white mid", __LINE__);
    for (std::uint32_t v = 0u; v <= 255u; ++v) {
        const auto a = static_cast<std::uint8_t>(v);
        const auto b = static_cast<std::uint8_t>(255u - v);
        const std::array<std::uint8_t, 4> authored{a, b, a, b};
        check(1.f, 1.f, 1.f, authored, authored, "identity white sweep", __LINE__);
    }

    // Nonwhite component-wise tint preserves authored alpha.
    check(0.5f, 0.25f, 0.75f, {200u, 160u, 120u, 200u}, {100u, 40u, 90u, 200u}, "nonwhite fractional", __LINE__);
    check(0.2f, 0.6f, 0.8f, {255u, 255u, 255u, 255u}, {51u, 153u, 204u, 255u}, "nonwhite on white", __LINE__);
    check(0.f, 0.f, 0.f, {180u, 90u, 45u, 190u}, {0u, 0u, 0u, 190u}, "nonwhite zero tint", __LINE__);

    // Zero alpha stays 0 while RGB is still tinted component-wise.
    check(1.f, 1.f, 1.f, {120u, 80u, 40u, 0u}, {120u, 80u, 40u, 0u}, "zero alpha identity", __LINE__);
    check(0.5f, 0.75f, 0.25f, {200u, 120u, 80u, 0u}, {100u, 90u, 20u, 0u}, "zero alpha nonwhite", __LINE__);
    check(1.5f, 2.0f, 1.25f, {100u, 200u, 80u, 0u}, {150u, 255u, 100u, 0u}, "zero alpha overbright", __LINE__);

    // Colored layers preserve distinct authored alphas and keep RGB channels isolated.
    check(0.5f, 0.75f, 0.25f, {60u, 180u, 40u, 255u}, {30u, 135u, 10u, 255u}, "colored layer green", __LINE__);
    check(0.5f, 0.75f, 0.25f, {200u, 140u, 60u, 128u}, {100u, 105u, 15u, 128u}, "colored layer ochre", __LINE__);
    check(0.5f, 0.75f, 0.25f, {48u, 96u, 200u, 64u}, {24u, 72u, 50u, 64u}, "colored layer slate", __LINE__);
    check(0.25f, 0.5f, 0.75f, {200u, 0u, 0u, 210u}, {50u, 0u, 0u, 210u}, "colored layer red isolated", __LINE__);
    check(0.25f, 0.5f, 0.75f, {0u, 200u, 0u, 140u}, {0u, 100u, 0u, 140u}, "colored layer green isolated", __LINE__);
    check(0.25f, 0.5f, 0.75f, {0u, 0u, 200u, 70u}, {0u, 0u, 150u, 70u}, "colored layer blue isolated", __LINE__);

    // Overbright multiplies before clamping (lifting midtones, saturating overflow, clamping negative to 0).
    check(1.5f, 2.0f, 1.25f, {100u, 180u, 120u, 222u}, {150u, 255u, 150u, 222u}, "overbright multiply before clamp", __LINE__);
    check(4.0f, 10.0f, 255.0f, {0u, 128u, 255u, 99u}, {0u, 255u, 255u, 99u}, "overbright black and saturation", __LINE__);
    check(-0.5f, 1.5f, -2.0f, {100u, 100u, 255u, 50u}, {0u, 150u, 0u, 50u}, "overbright and negative clamp", __LINE__);

    // Round-to-nearest across sub-half, above-half, overbright fractional, endpoint, and .5 midpoint cases.
    check(0.25f, 0.375f, 0.75f, {9u, 10u, 11u, 180u}, {2u, 4u, 8u, 180u}, "rounding basic down and up", __LINE__);
    check(1.375f, 1.25f, 0.875f, {103u, 203u, 17u, 211u}, {142u, 254u, 15u, 211u}, "rounding overbright near 255", __LINE__);
    check(0.001f, 0.003f, 0.999f, {255u, 255u, 255u, 15u}, {0u, 1u, 255u, 15u}, "rounding endpoints", __LINE__);
    check(0.5f, 0.5f, 0.5f, {255u, 255u, 255u, 127u}, {128u, 128u, 128u, 127u}, "rounding half midpoint", __LINE__);
}

struct SyntheticSolidTexture {
    ComRef<ID3D11Texture2D> texture;
    ComRef<ID3D11ShaderResourceView> srv;
};

SyntheticSolidTexture createSolidRgba8Texture(ID3D11Device* device,
                                              const Rgb8& rgb,
                                              const char* label) {
    SyntheticSolidTexture out{};
    const std::array<std::uint8_t, 4> pixel{rgb[0], rgb[1], rgb[2], 255u};
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 1u;
    desc.Height = 1u;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixel.data();
    init.SysMemPitch = 4u;
    BR_REQUIRE_HR(device->CreateTexture2D(&desc, &init, out.texture.put()), label);

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1u;
    BR_REQUIRE_HR(device->CreateShaderResourceView(out.texture.get(), &srvDesc, out.srv.put()), label);
    return out;
}

void testFiveFaceSkyboxHeadingsBoundarySuppressionAndFallback(WarpHarness& harness) {
    BR_REQUIRE(pp::skyFaceIndex(pp::SkyFace::Front) == 0u);
    BR_REQUIRE(pp::skyFaceIndex(pp::SkyFace::Left) == 1u);
    BR_REQUIRE(pp::skyFaceIndex(pp::SkyFace::Back) == 2u);
    BR_REQUIRE(pp::skyFaceIndex(pp::SkyFace::Right) == 3u);
    BR_REQUIRE(pp::skyFaceIndex(pp::SkyFace::Top) == 4u);

    // High-separation synthetic face colors in stock load order (Front, Left, Back, Right, Top).
    // Every pair among these 5 faces, kClearRgb, kPolicyFogColor, kSkyZenithColor, and
    // kStockDayFogColor has >= 90 max-channel separation.
    constexpr std::array<Rgb8, pp::kSkyFaceCount> kFaceColors{{
        {235u, 40u, 35u},   // [0] Front (+Z): red
        {35u, 225u, 45u},   // [1] Left  (-X): green
        {245u, 225u, 30u},  // [2] Back  (-Z): yellow
        {95u, 45u, 235u},   // [3] Right (+X): indigo
        {235u, 130u, 30u},  // [4] Top   (+Y): orange
    }};

    std::array<SyntheticSolidTexture, pp::kSkyFaceCount> faceTextures{};
    std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> allFaceSrvs{};
    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        faceTextures[i] = createSolidRgba8Texture(
            harness.device(), kFaceColors[i], "CreateTexture2D/SRV(skybox face)");
        allFaceSrvs[i] = faceTextures[i].srv.get();
    }

    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const pp::BoundaryPoint2D deepCam{0.f, 0.f};
    const pp::BoundaryPoint2D midCam{0.f, -450.f};
    const pp::BoundaryPoint2D boundaryCam{0.f, -500.f};
    const pp::BoundaryPoint2D exteriorCam{0.f, -560.f};
    BR_REQUIRE(policy.evaluateViewFog(deepCam).blendFactor == 1.f);
    BR_REQUIRE(std::abs(policy.evaluateViewFog(midCam).blendFactor - 0.5f) < 1e-5f);
    BR_REQUIRE(policy.evaluateViewFog(boundaryCam).blendFactor == 0.f);
    BR_REQUIRE(policy.evaluateViewFog(exteriorCam).blendFactor == 0.f);

    const float halfPiF = static_cast<float>(kPi * 0.5);
    const float aspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);
    const Rgb8 solidFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);
    const Rgb8 solidZenithRgb = expectedFoggedRgb(kGeomRgb, kSkyZenithColor, 1.f);

    auto expectedSkyboxRgb = [](const Rgb8& faceRgb,
                                const std::array<float, 3>& fogColor,
                                float skyWeight) noexcept -> Rgb8 {
        return expectedFoggedRgb(faceRgb, fogColor, 1.f - std::clamp(skyWeight, 0.f, 1.f));
    };
    auto maxRgbChannelDiff = [](const Rgba8& a, const Rgb8& b) noexcept -> int {
        const int dr = std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0]));
        const int dg = std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1]));
        const int db = std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2]));
        return (std::max)(dr, (std::max)(dg, db));
    };
    auto makeBasis = [](pp::SkyVec3 lookDir, pp::SkyVec3 upHint) -> pp::SkyCameraBasis {
        const std::optional<pp::SkyCameraBasis> basis = pp::makeSkyCameraBasis(lookDir, upHint);
        BR_REQUIRE(basis.has_value());
        return *basis;
    };
    auto makeSkyboxParams = [&](const pp::SkyCameraBasis& basis,
                                const std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount>& srvs,
                                float horizonFadeSin = 0.08f,
                                pp::SkyUvBounds uvBounds = pp::kSkyUvUnit) {
        pp::d3d11::BoundarySkyboxParams params{};
        params.faceSrvs = srvs;
        params.cameraBasis = basis;
        params.verticalFovRadians = halfPiF;
        params.aspectRatio = aspect;
        params.fallbackZenith = kSkyZenithColor;
        params.uvBounds = uvBounds;
        params.horizonFadeSin = horizonFadeSin;
        return params;
    };

    struct HeadingCase {
        const char* name;
        pp::SkyFace face;
        pp::SkyVec3 lookDir;
        pp::SkyVec3 upHint;
        std::uint32_t sampleX;
        std::uint32_t sampleY;
        bool isHorizontal;
    };
    const std::array<HeadingCase, pp::kSkyFaceCount> headings{{
        {"Front (+Z)", pp::SkyFace::Front, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, 128u, 64u, true},
        {"Left (-X)", pp::SkyFace::Left, {-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 128u, 64u, true},
        {"Back (-Z)", pp::SkyFace::Back, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, 128u, 64u, true},
        {"Right (+X)", pp::SkyFace::Right, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 128u, 64u, true},
        {"Top (+Y)", pp::SkyFace::Top, {0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, 128u, 128u, false},
    }};

    // 1. Deep interior (blendFactor == 1.0): identifiable face colors at four cardinal headings
    //    and straight up, smooth horizon mist fade above y = 0, solid fog floor below horizon,
    //    depth buffer preservation, left-handed diagonal adjacency, and sharp horizonFadeSin = 0.
    for (const HeadingCase& hc : headings) {
        const std::size_t faceIdx = pp::skyFaceIndex(hc.face);
        const pp::SkyCameraBasis basis = makeBasis(hc.lookDir, hc.upHint);
        const pp::d3d11::BoundarySkyboxParams params = makeSkyboxParams(basis, allFaceSrvs);

        harness.clearWithDepth(kClearColor, 0.5f);
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, params), hc.name);

        const FrameReadback frame = harness.readback();
        const std::array<std::array<std::uint32_t, 2>, 3> facePoints = hc.isHorizontal
            ? std::array<std::array<std::uint32_t, 2>, 3>{{{64u, 64u}, {hc.sampleX, hc.sampleY}, {192u, 64u}}}
            : std::array<std::array<std::uint32_t, 2>, 3>{{{64u, 64u}, {hc.sampleX, hc.sampleY}, {192u, 192u}}};
        for (const auto& pt : facePoints) {
            const Rgba8 actual = frame.pixel(pt[0], pt[1]);
            BR_EXPECT_RGB(actual, kFaceColors[faceIdx], 2,
                          std::string("skybox interior ") + hc.name + " face match");
            BR_REQUIRE(actual[3] == 255u);
            for (std::size_t other = 0u; other < pp::kSkyFaceCount; ++other) {
                if (other != faceIdx) {
                    BR_REQUIRE(maxRgbChannelDiff(actual, kFaceColors[other]) >= 80);
                }
            }
            BR_REQUIRE(maxRgbChannelDiff(actual, solidFogRgb) >= 80);
            BR_REQUIRE(maxRgbChannelDiff(actual, solidZenithRgb) >= 80);
            BR_REQUIRE(maxRgbChannelDiff(actual, kClearRgb) >= 80);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(pt[0], pt[1]) == 0.5f);
            }
        }

        if (hc.isHorizontal) {
            // Smooth horizon mist band at py = 124 (0 < dirY < 0.08).
            const std::optional<pp::SkyVec3> fadeRay = pp::computeSkyViewRay(
                basis, halfPiF, aspect, 128.5f / static_cast<float>(kWidth),
                124.5f / static_cast<float>(kHeight));
            BR_REQUIRE(fadeRay.has_value());
            const float horizonFade = smoothstep01(fadeRay->y / 0.08f);
            BR_REQUIRE(horizonFade > 0.20f && horizonFade < 0.35f);
            BR_EXPECT_RGB(frame.pixel(128u, 124u),
                          expectedSkyboxRgb(kFaceColors[faceIdx], kPolicyFogColor, horizonFade), 4,
                          std::string("skybox interior ") + hc.name + " horizon mist fade");

            // At/below horizon matches policy fog seamlessly without touching depth.
            for (std::uint32_t py : std::array<std::uint32_t, 2>{{128u, 192u}}) {
                const Rgba8 below = frame.pixel(128u, py);
                BR_EXPECT_RGB(below, solidFogRgb, 2,
                              std::string("skybox interior ") + hc.name +
                                  " below-horizon fog py=" + std::to_string(py));
                BR_REQUIRE(below[3] == 255u);
                if (frame.hasDepth) {
                    BR_REQUIRE(frame.depthAt(128u, py) == 0.5f);
                }
            }
        }
    }

    // Diagonal (+X, +Z) heading with stock UV inset confirms left-handed yaw adjacency
    // (Front on left half, Right on right half).
    {
        const pp::SkyCameraBasis diagBasis = makeBasis({1.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::d3d11::BoundarySkyboxParams params =
            makeSkyboxParams(diagBasis, allFaceSrvs, 0.08f, pp::kStockSkyUvInset);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, params), "skybox diagonal (+X, +Z)");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(32u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)], 2,
                      "skybox diagonal left side shows Front (+Z)");
        BR_EXPECT_RGB(frame.pixel(224u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Right)], 2,
                      "skybox diagonal right side shows Right (+X)");
    }

    // horizonFadeSin == 0.0f switches sharply at dirY == 0 (py=127 full face, py=128 full fog).
    {
        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::d3d11::BoundarySkyboxParams params =
            makeSkyboxParams(frontBasis, allFaceSrvs, 0.f, pp::kSkyUvUnit);
        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, params), "skybox horizonFadeSin=0");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(128u, 127u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)], 2,
                      "skybox horizonFadeSin=0 row 127 full Front color");
        BR_EXPECT_RGB(frame.pixel(128u, 128u), solidFogRgb, 2,
                      "skybox horizonFadeSin=0 row 128 solid fog");
    }

    // 2. Boundary suppression: 50% fade in mid-transition, and complete suppression to solid
    //    policy fog on the boundary and outside it across all four headings and up.
    {
        const float midBlend = policy.evaluateViewFog(midCam).blendFactor;
        for (const HeadingCase& hc : std::array<HeadingCase, 2>{{headings[0], headings[4]}}) {
            const std::size_t faceIdx = pp::skyFaceIndex(hc.face);
            const pp::SkyCameraBasis basis = makeBasis(hc.lookDir, hc.upHint);
            harness.clear();
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &policy;
            target.cameraXZ = midCam;
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, allFaceSrvs)),
                          "skybox mid-transition");

            const Rgba8 actual = harness.readback().pixel(hc.sampleX, hc.sampleY);
            BR_EXPECT_RGB(actual, expectedSkyboxRgb(kFaceColors[faceIdx], kPolicyFogColor, midBlend), 4,
                          std::string("skybox mid-transition 50% ") + hc.name);
            BR_REQUIRE(actual[3] == 255u);
            BR_REQUIRE(maxRgbChannelDiff(actual, solidFogRgb) >= 40);
            BR_REQUIRE(maxRgbChannelDiff(actual, kFaceColors[faceIdx]) >= 40);
        }

        for (pp::BoundaryPoint2D suppressedCam : std::array<pp::BoundaryPoint2D, 2>{{boundaryCam, exteriorCam}}) {
            for (const HeadingCase& hc : headings) {
                const pp::SkyCameraBasis basis = makeBasis(hc.lookDir, hc.upHint);
                harness.clearWithDepth(kClearColor, 0.5f);
                pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
                target.boundaryFog = &policy;
                target.cameraXZ = suppressedCam;
                BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, allFaceSrvs)),
                              "skybox boundary/exterior suppression");

                const FrameReadback frame = harness.readback();
                for (std::uint32_t py : std::array<std::uint32_t, 3>{{64u, 128u, 192u}}) {
                    const Rgba8 actual = frame.pixel(128u, py);
                    BR_EXPECT_RGB(actual, solidFogRgb, 2,
                                  std::string("skybox suppressed to solid fog ") + hc.name +
                                      " py=" + std::to_string(py));
                    BR_REQUIRE(actual[3] == 255u);
                    if (frame.hasDepth) {
                        BR_REQUIRE(frame.depthAt(128u, py) == 0.5f);
                    }
                }
            }
        }
    }

    // 3. Fallback coverage:
    //    3a. All-null face SRVs fall back cleanly to the boundary sky gradient (matching
    //        drawBoundarySky) at level heading, solid zenith looking straight up, and solid
    //        policy fog at the boundary.
    {
        const std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> nullSrvs{};
        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::SkyCameraBasis topBasis = makeBasis({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f});

        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;

        harness.clear();
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor, 0.5f),
                      "reference drawBoundarySky(level)");
        const FrameReadback refSky = harness.readback();

        harness.clearWithDepth(kClearColor, 0.5f);
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(frontBasis, nullSrvs)),
                      "skybox all-null fallback level");
        const FrameReadback fallbackLevel = harness.readback();
        for (std::uint32_t py : std::array<std::uint32_t, 7>{{0u, 32u, 64u, 127u, 128u, 192u, 255u}}) {
            const float normY = (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight);
            const Rgb8 expected = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, normY, 0.5f);
            const Rgba8 actual = fallbackLevel.pixel(128u, py);
            const Rgba8 refPx = refSky.pixel(128u, py);
            BR_EXPECT_RGB(actual, expected, 3, "skybox all-null fallback gradient py=" + std::to_string(py));
            BR_EXPECT_RGB(actual, (Rgb8{refPx[0], refPx[1], refPx[2]}), 1,
                          "skybox all-null fallback matches drawBoundarySky py=" + std::to_string(py));
            BR_REQUIRE(actual[3] == 255u);
            if (fallbackLevel.hasDepth) {
                BR_REQUIRE(fallbackLevel.depthAt(128u, py) == 0.5f);
            }
        }

        harness.clearWithDepth(kClearColor, 0.5f);
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(topBasis, nullSrvs)),
                      "skybox all-null fallback up");
        const FrameReadback fallbackUp = harness.readback();
        for (std::uint32_t py : std::array<std::uint32_t, 3>{{64u, 128u, 192u}}) {
            const Rgba8 actual = fallbackUp.pixel(128u, py);
            BR_EXPECT_RGB(actual, solidZenithRgb, 2, "skybox all-null fallback up solid zenith");
            BR_REQUIRE(actual[3] == 255u);
            if (fallbackUp.hasDepth) {
                BR_REQUIRE(fallbackUp.depthAt(128u, py) == 0.5f);
            }
        }

        target.cameraXZ = boundaryCam;
        for (const pp::SkyCameraBasis& basis : std::array<pp::SkyCameraBasis, 2>{{frontBasis, topBasis}}) {
            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, nullSrvs)),
                          "skybox all-null fallback boundary suppression");
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), solidFogRgb, 2, "skybox all-null boundary upper fog");
            BR_EXPECT_RGB(frame.pixel(128u, 128u), solidFogRgb, 2, "skybox all-null boundary center fog");
        }
    }

    //    3b. Partial missing face SRVs (Front and Top null; Left, Back, Right bound): missing faces
    //        fall back to the sky gradient/zenith while present faces render their identifiable
    //        colors, including side-by-side within a single diagonal draw.
    {
        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> partialSrvs = allFaceSrvs;
        partialSrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = nullptr;
        partialSrvs[pp::skyFaceIndex(pp::SkyFace::Top)] = nullptr;

        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;

        const Rgb8 expectedFallbackRow64 = expectedBoundarySkyRgb(
            kPolicyFogColor, kSkyZenithColor, 1.f, 64.5f / static_cast<float>(kHeight), 0.5f);

        // Missing Front falls back to gradient above horizon and fog below.
        {
            const pp::SkyCameraBasis basis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, partialSrvs)),
                          "skybox partial missing Front");
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), expectedFallbackRow64, 3,
                          "skybox missing Front uses fallback gradient");
            BR_REQUIRE(maxRgbChannelDiff(frame.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)]) >= 80);
            BR_EXPECT_RGB(frame.pixel(128u, 192u), solidFogRgb, 2,
                          "skybox missing Front below horizon solid fog");
        }

        // Missing Top falls back to solid zenith.
        {
            const pp::SkyCameraBasis basis = makeBasis({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f});
            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, partialSrvs)),
                          "skybox partial missing Top");
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 128u), solidZenithRgb, 2,
                          "skybox missing Top uses fallback zenith");
            BR_REQUIRE(maxRgbChannelDiff(frame.pixel(128u, 128u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Top)]) >= 80);
        }

        // Remaining bound faces (Left, Back, Right) still render their exact face colors.
        for (std::size_t idx : std::array<std::size_t, 3>{{1u, 2u, 3u}}) {
            const HeadingCase& hc = headings[idx];
            const pp::SkyCameraBasis basis = makeBasis(hc.lookDir, hc.upHint);
            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(basis, partialSrvs)),
                          "skybox partial present side face");
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(hc.sampleX, hc.sampleY), kFaceColors[pp::skyFaceIndex(hc.face)], 2,
                          std::string("skybox partial present ") + hc.name);
        }

        // Single diagonal draw: missing Front on left shows fallback gradient; present Right on right shows Right face.
        {
            const pp::SkyCameraBasis diagBasis = makeBasis({1.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
            harness.clear();
            BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(diagBasis, partialSrvs)),
                          "skybox partial diagonal mixed fallback + face");
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(32u, 64u), expectedFallbackRow64, 3,
                          "skybox partial diagonal left falls back to gradient");
            BR_EXPECT_RGB(frame.pixel(224u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Right)], 2,
                          "skybox partial diagonal right renders Right (+X)");
        }
    }

    //    3c. Open -Y bottom hemisphere fallback with all 5 faces bound: looking straight down
    //        fills the viewport with solid policy fog and preserves depth (never leaks clear color).
    {
        const pp::SkyCameraBasis downBasis = makeBasis({0.f, -1.f, 0.f}, {0.f, 0.f, 1.f});
        harness.clearWithDepth(kClearColor, 0.5f);
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(downBasis, allFaceSrvs)),
                      "skybox open -Y bottom fallback");

        const FrameReadback frame = harness.readback();
        for (const auto& pt : std::array<std::array<std::uint32_t, 2>, 3>{{{64u, 64u}, {128u, 128u}, {192u, 192u}}}) {
            const Rgba8 actual = frame.pixel(pt[0], pt[1]);
            BR_EXPECT_RGB(actual, solidFogRgb, 2, "skybox open -Y bottom solid policy fog");
            BR_REQUIRE(actual[3] == 255u);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(pt[0], pt[1]) == 0.5f);
            }
        }
    }

    // 4. Subsequent terrain composition: drawBoundarySkybox leaves depth cleared at 1.0 so near
    //    terrain submitted afterward occludes the skybox while uncovered sky retains the face color.
    {
        const pp::Point eye{0.f, 0.f, -350.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 1.f);
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const std::array<pp::Point, 4> nearRidgeCorners{{
            {16.f, -64.f, -270.f},
            {64.f, -64.f, -270.f},
            {64.f, 24.f, -270.f},
            {16.f, 24.f, -270.f},
        }};
        const pp::DrawBatch nearRidge =
            makeWorldQuadBatch(nearRidgeCorners, kGeomRgb, cam.viewProjection, pp::FogParams{});

        harness.clear();
        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;
        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        BR_REQUIRE_HR(harness.drawBoundarySkybox(target, makeSkyboxParams(frontBasis, allFaceSrvs)),
                      "skybox before terrain");
        BR_REQUIRE_HR(harness.submit(target, nearRidge), "terrain after skybox");

        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(64u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)], 2,
                      "skybox uncovered left sky retains Front color");
        BR_EXPECT_RGB(frame.pixel(192u, 32u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)], 2,
                      "skybox uncovered sky above near ridge retains Front color");
        BR_EXPECT_RGB(frame.pixel(192u, 104u), kGeomRgb, 2,
                      "near terrain renders cleanly over skybox");
        if (frame.hasDepth) {
            BR_REQUIRE(frame.depthAt(64u, 64u) == 1.f);
            BR_REQUIRE(frame.depthAt(192u, 32u) == 1.f);
            BR_REQUIRE(frame.depthAt(192u, 104u) < 1.f);
        }
    }

    // 5. Fail-closed invalid-input rejection on D3D11Renderer::drawBoundarySkybox leaves target untouched.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::d3d11::BoundarySkyboxParams validParams = makeSkyboxParams(frontBasis, allFaceSrvs);
        pp::d3d11::OffscreenPassTarget validTarget = harness.makeBaseTarget();
        validTarget.boundaryFog = &policy;
        validTarget.cameraXZ = deepCam;

        pp::d3d11::D3D11Renderer uninit;
        BR_REQUIRE(uninit.drawBoundarySkybox(validTarget, validParams) == E_UNEXPECTED);

        harness.clear();
        {
            pp::d3d11::OffscreenPassTarget t = validTarget;
            t.boundaryFog = nullptr;
            BR_REQUIRE(harness.drawBoundarySkybox(t, validParams) == E_INVALIDARG);

            t = validTarget;
            t.colorTarget = nullptr;
            BR_REQUIRE(harness.drawBoundarySkybox(t, validParams) == E_INVALIDARG);

            t = validTarget;
            t.cameraXZ = pp::BoundaryPoint2D{nanVal, 0.f};
            BR_REQUIRE(harness.drawBoundarySkybox(t, validParams) == E_INVALIDARG);
        }
        {
            pp::d3d11::BoundarySkyboxParams p = validParams;
            p.cameraBasis = pp::SkyCameraBasis{};
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.verticalFovRadians = 0.f;
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.aspectRatio = 0.f;
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.fallbackZenith = {-0.1f, 0.5f, 0.5f};
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.uvBounds = pp::SkyUvBounds{0.8f, 0.2f};
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.horizonFadeSin = -0.01f;
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.horizonFadeSin = 1.01f;
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);

            p = validParams;
            p.horizonFadeSin = nanVal;
            BR_REQUIRE(harness.drawBoundarySkybox(validTarget, p) == E_INVALIDARG);
        }

        const FrameReadback untouched = harness.readback();
        BR_EXPECT_RGB(untouched.pixel(128u, 64u), kClearRgb, 2,
                      "invalid drawBoundarySkybox calls leave color target untouched");
        BR_REQUIRE(untouched.pixel(128u, 64u)[3] == 0u);
        if (untouched.hasDepth) {
            BR_REQUIRE(untouched.depthAt(128u, 64u) == 1.f);
        }
    }

    // 6. ProductionD3D11Submitter::drawBoundarySkybox enforces production boundary policy,
    //    renders interior face color, falls back when face SRV is null, and suppresses at boundary.
    {
        const pp::BoundaryFogPolicy clampedDay13 = makeClampedStockTransitionPolicy(
            pp::BoundaryFogRange{15.625f, 125.f, 79.1875f}, kStockDayFogColor);
        const pp::BoundaryFogPolicy unclampedDay13 = makeStockHighTransitionPolicy();
        const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);
        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::SkyCameraBasis topBasis = makeBasis({0.f, 1.f, 0.f}, {0.f, 0.f, -1.f});
        const pp::d3d11::BoundarySkyboxParams frontParams = makeSkyboxParams(frontBasis, allFaceSrvs);
        const pp::d3d11::BoundarySkyboxParams topParams = makeSkyboxParams(topBasis, allFaceSrvs);

        pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
        prodTarget.boundaryFog = &clampedDay13;
        prodTarget.cameraXZ = pp::BoundaryPoint2D{0.f, -800.f};
        prodTarget.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        pp::d3d11::ProductionD3D11Submitter submitter;
        BR_REQUIRE(submitter.drawBoundarySkybox(prodTarget, frontParams) == E_UNEXPECTED);
        BR_REQUIRE_HR(submitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(skybox)");

        // Reject null policy, RespectPolicyConstraint, and unclamped stock policy.
        harness.clear();
        {
            pp::d3d11::OffscreenPassTarget bad = prodTarget;
            bad.boundaryFog = nullptr;
            BR_REQUIRE(submitter.drawBoundarySkybox(bad, frontParams) == E_INVALIDARG);
            BR_REQUIRE(!submitter.lastError().empty());

            bad = prodTarget;
            bad.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
            BR_REQUIRE(submitter.drawBoundarySkybox(bad, frontParams) == E_INVALIDARG);
            BR_REQUIRE(!submitter.lastError().empty());

            bad = prodTarget;
            bad.boundaryFog = &unclampedDay13;
            BR_REQUIRE(submitter.drawBoundarySkybox(bad, frontParams) == E_INVALIDARG);
            BR_REQUIRE(!submitter.lastError().empty());
        }
        BR_EXPECT_RGB(harness.readback().pixel(128u, 64u), kClearRgb, 2,
                      "ProductionD3D11Submitter::drawBoundarySkybox rejections leave target untouched");

        // Deep interior: Front face color above horizon, stock fog below horizon.
        harness.clear();
        BR_REQUIRE_HR(submitter.drawBoundarySkybox(prodTarget, frontParams),
                      "ProductionD3D11Submitter::drawBoundarySkybox(interior Front)");
        BR_REQUIRE(submitter.lastError().empty());
        const FrameReadback prodInterior = harness.readback();
        BR_EXPECT_RGB(prodInterior.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Front)], 2,
                      "ProductionD3D11Submitter interior renders Front face color");
        BR_EXPECT_RGB(prodInterior.pixel(128u, 192u), solidStockDayRgb, 2,
                      "ProductionD3D11Submitter interior below horizon uses stock fog");

        // Deep interior with null Front SRV falls back to zenith-to-stock-fog gradient.
        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> missingFrontSrvs = allFaceSrvs;
        missingFrontSrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = nullptr;
        harness.clear();
        BR_REQUIRE_HR(submitter.drawBoundarySkybox(prodTarget, makeSkyboxParams(frontBasis, missingFrontSrvs)),
                      "ProductionD3D11Submitter::drawBoundarySkybox(interior fallback)");
        BR_EXPECT_RGB(harness.readback().pixel(128u, 64u),
                      expectedBoundarySkyRgb(kStockDayFogColor, kSkyZenithColor, 1.f,
                                             64.5f / static_cast<float>(kHeight), 0.5f),
                      3,
                      "ProductionD3D11Submitter missing Front falls back to stock sky gradient");

        // Boundary ({0, -1000}): suppresses both Front and Top faces to solid stock fog without writing depth.
        pp::d3d11::OffscreenPassTarget prodBoundary = prodTarget;
        prodBoundary.cameraXZ = pp::BoundaryPoint2D{0.f, -1000.f};
        for (const pp::d3d11::BoundarySkyboxParams& p :
             std::array<pp::d3d11::BoundarySkyboxParams, 2>{{frontParams, topParams}}) {
            harness.clearWithDepth(kClearColor, 0.5f);
            BR_REQUIRE_HR(submitter.drawBoundarySkybox(prodBoundary, p),
                          "ProductionD3D11Submitter::drawBoundarySkybox(boundary suppression)");
            const FrameReadback bndFrame = harness.readback();
            BR_EXPECT_RGB(bndFrame.pixel(128u, 64u), solidStockDayRgb, 2,
                          "ProductionD3D11Submitter boundary suppresses upper sky to stock fog");
            BR_EXPECT_RGB(bndFrame.pixel(128u, 128u), solidStockDayRgb, 2,
                          "ProductionD3D11Submitter boundary suppresses center sky to stock fog");
            if (bndFrame.hasDepth) {
                BR_REQUIRE(bndFrame.depthAt(128u, 64u) == 0.5f);
                BR_REQUIRE(bndFrame.depthAt(128u, 128u) == 0.5f);
            }
        }

        submitter.reset();
        BR_REQUIRE(submitter.drawBoundarySkybox(prodTarget, frontParams) == E_UNEXPECTED);
    }

    // 7. UV orientation coverage across all 5 faces using synthetic asymmetric 8x8 quadrant
    //    textures (four distinct 4x4 texel quadrants per face: TL, TR, BL, BR) so any U/V flip,
    //    90/180/270-degree rotation, or transpose fails immediately.
    {
        auto createQuadrantRgba8Texture = [](ID3D11Device* device,
                                             const std::array<Rgb8, 4u>& quadrants,
                                             const char* label) -> SyntheticSolidTexture {
            constexpr std::uint32_t kQuadTexSize = 8u;
            constexpr std::uint32_t kQuadHalf = kQuadTexSize / 2u;
            SyntheticSolidTexture out{};
            std::array<std::uint8_t, kQuadTexSize * kQuadTexSize * 4u> pixels{};
            for (std::uint32_t y = 0u; y < kQuadTexSize; ++y) {
                for (std::uint32_t x = 0u; x < kQuadTexSize; ++x) {
                    const std::size_t qIdx = (y < kQuadHalf ? 0u : 2u) + (x < kQuadHalf ? 0u : 1u);
                    const std::size_t off = (static_cast<std::size_t>(y) * kQuadTexSize + x) * 4u;
                    pixels[off + 0u] = quadrants[qIdx][0];
                    pixels[off + 1u] = quadrants[qIdx][1];
                    pixels[off + 2u] = quadrants[qIdx][2];
                    pixels[off + 3u] = 255u;
                }
            }

            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = kQuadTexSize;
            desc.Height = kQuadTexSize;
            desc.MipLevels = 1u;
            desc.ArraySize = 1u;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1u;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = pixels.data();
            init.SysMemPitch = kQuadTexSize * 4u;
            BR_REQUIRE_HR(device->CreateTexture2D(&desc, &init, out.texture.put()), label);

            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = desc.Format;
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1u;
            BR_REQUIRE_HR(device->CreateShaderResourceView(out.texture.get(), &srvDesc, out.srv.put()), label);
            return out;
        };

        // High-separation palette (>= 95 max-channel diff among all 6 colors, solidFogRgb,
        // solidZenithRgb, and kClearRgb), permuted across faces in stock load order.
        constexpr std::array<Rgb8, 6u> kQuadPalette{{
            {235u, 35u, 35u},   // 0: red
            {35u, 225u, 45u},   // 1: green
            {45u, 65u, 235u},   // 2: blue
            {245u, 225u, 30u},  // 3: yellow
            {240u, 240u, 240u}, // 4: white
            {35u, 35u, 35u},    // 5: charcoal
        }};
        constexpr std::array<std::array<Rgb8, 4u>, pp::kSkyFaceCount> kFaceQuadrants{{
            {{kQuadPalette[0], kQuadPalette[1], kQuadPalette[2], kQuadPalette[3]}}, // [0] Front (+Z)
            {{kQuadPalette[1], kQuadPalette[2], kQuadPalette[3], kQuadPalette[4]}}, // [1] Left  (-X)
            {{kQuadPalette[2], kQuadPalette[3], kQuadPalette[4], kQuadPalette[5]}}, // [2] Back  (-Z)
            {{kQuadPalette[3], kQuadPalette[4], kQuadPalette[5], kQuadPalette[0]}}, // [3] Right (+X)
            {{kQuadPalette[4], kQuadPalette[5], kQuadPalette[0], kQuadPalette[1]}}, // [4] Top   (+Y)
        }};

        std::array<SyntheticSolidTexture, pp::kSkyFaceCount> quadFaceTextures{};
        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> quadFaceSrvs{};
        for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
            quadFaceTextures[i] = createQuadrantRgba8Texture(
                harness.device(), kFaceQuadrants[i], "CreateTexture2D/SRV(skybox quadrant face)");
            quadFaceSrvs[i] = quadFaceTextures[i].srv.get();
        }

        auto verifyQuadrantSample = [&](const FrameReadback& frame,
                                        const pp::SkyCameraBasis& basis,
                                        pp::SkyUvBounds uvBounds,
                                        std::uint32_t px,
                                        std::uint32_t py,
                                        pp::SkyFace expectedFace,
                                        std::size_t expectedQuad,
                                        const std::string& label) {
            const std::size_t faceIdx = pp::skyFaceIndex(expectedFace);
            const std::optional<pp::SkyVec3> ray = pp::computeSkyViewRay(
                basis,
                halfPiF,
                aspect,
                (static_cast<float>(px) + 0.5f) / static_cast<float>(kWidth),
                (static_cast<float>(py) + 0.5f) / static_cast<float>(kHeight));
            BR_REQUIRE(ray.has_value());
            const pp::SkyDirectionSample mapped =
                pp::mapDirectionToSkyFace(*ray, pp::SkyBottomPolicy::RejectOpenBottom, uvBounds);
            BR_REQUIRE(mapped.valid && !mapped.hitOpenBottom);
            BR_REQUIRE(mapped.face == expectedFace);
            const std::size_t mappedQuad = (mapped.v < 0.5f ? 0u : 2u) + (mapped.u < 0.5f ? 0u : 1u);
            BR_REQUIRE(mappedQuad == expectedQuad);

            const Rgba8 actual = frame.pixel(px, py);
            BR_EXPECT_RGB(actual, kFaceQuadrants[faceIdx][expectedQuad], 2, label);
            BR_REQUIRE(actual[3] == 255u);
            for (std::size_t otherQ = 0u; otherQ < 4u; ++otherQ) {
                if (otherQ != expectedQuad) {
                    BR_REQUIRE(maxRgbChannelDiff(actual, kFaceQuadrants[faceIdx][otherQ]) >= 80);
                }
            }
            BR_REQUIRE(maxRgbChannelDiff(actual, solidFogRgb) >= 80);
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(px, py) == 0.5f);
            }
        };

        // 7a. Direct heading checks on all 5 faces: side faces sample TL and TR above horizon
        //     (catching all 7 non-identity D4 flips/rotations/transposes because BL/BR differ)
        //     and keep below-horizon pixels suppressed to fog; Top samples all 4 quadrants.
        for (const HeadingCase& hc : headings) {
            const pp::SkyCameraBasis basis = makeBasis(hc.lookDir, hc.upHint);
            harness.clearWithDepth(kClearColor, 0.5f);
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &policy;
            target.cameraXZ = deepCam;
            BR_REQUIRE_HR(
                harness.drawBoundarySkybox(target, makeSkyboxParams(basis, quadFaceSrvs)),
                (std::string("skybox quadrant orientation ") + hc.name).c_str());

            const FrameReadback frame = harness.readback();
            verifyQuadrantSample(frame, basis, pp::kSkyUvUnit, 64u, 64u, hc.face, 0u,
                                 std::string("skybox quadrant ") + hc.name + " TL");
            verifyQuadrantSample(frame, basis, pp::kSkyUvUnit, 192u, 64u, hc.face, 1u,
                                 std::string("skybox quadrant ") + hc.name + " TR");
            if (hc.isHorizontal) {
                for (std::uint32_t px : std::array<std::uint32_t, 2>{{64u, 192u}}) {
                    const Rgba8 below = frame.pixel(px, 192u);
                    BR_EXPECT_RGB(below, solidFogRgb, 2,
                                  std::string("skybox quadrant ") + hc.name +
                                      " below-horizon fog px=" + std::to_string(px));
                    BR_REQUIRE(below[3] == 255u);
                }
            } else {
                verifyQuadrantSample(frame, basis, pp::kSkyUvUnit, 64u, 192u, hc.face, 2u,
                                     std::string("skybox quadrant ") + hc.name + " BL");
                verifyQuadrantSample(frame, basis, pp::kSkyUvUnit, 192u, 192u, hc.face, 3u,
                                     std::string("skybox quadrant ") + hc.name + " BR");
            }
        }

        // 7b. Cross-seam orientation with stock UV inset: Front TR meets Right TL across the
        //     (+X, +Z) vertical seam, and Top BL/BR meets Front TL/TR across the (+Y, +Z) top seam.
        {
            const pp::SkyCameraBasis diagBasis = makeBasis({1.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
            harness.clearWithDepth(kClearColor, 0.5f);
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &policy;
            target.cameraXZ = deepCam;
            BR_REQUIRE_HR(
                harness.drawBoundarySkybox(
                    target, makeSkyboxParams(diagBasis, quadFaceSrvs, 0.08f, pp::kStockSkyUvInset)),
                "skybox quadrant seam Front-Right");
            const FrameReadback frame = harness.readback();
            verifyQuadrantSample(frame, diagBasis, pp::kStockSkyUvInset, 48u, 64u,
                                 pp::SkyFace::Front, 1u, "skybox seam (+X,+Z) left shows Front TR");
            verifyQuadrantSample(frame, diagBasis, pp::kStockSkyUvInset, 208u, 64u,
                                 pp::SkyFace::Right, 0u, "skybox seam (+X,+Z) right shows Right TL");
        }
        {
            const pp::SkyCameraBasis pitchUpBasis = makeBasis({0.f, 1.f, 1.f}, {0.f, 1.f, 0.f});
            harness.clearWithDepth(kClearColor, 0.5f);
            pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
            target.boundaryFog = &policy;
            target.cameraXZ = deepCam;
            BR_REQUIRE_HR(
                harness.drawBoundarySkybox(
                    target, makeSkyboxParams(pitchUpBasis, quadFaceSrvs, 0.08f, pp::kStockSkyUvInset)),
                "skybox quadrant seam Top-Front");
            const FrameReadback frame = harness.readback();
            verifyQuadrantSample(frame, pitchUpBasis, pp::kStockSkyUvInset, 64u, 48u,
                                 pp::SkyFace::Top, 2u, "skybox seam (+Y,+Z) upper-left shows Top BL");
            verifyQuadrantSample(frame, pitchUpBasis, pp::kStockSkyUvInset, 192u, 48u,
                                 pp::SkyFace::Top, 3u, "skybox seam (+Y,+Z) upper-right shows Top BR");
            verifyQuadrantSample(frame, pitchUpBasis, pp::kStockSkyUvInset, 64u, 208u,
                                 pp::SkyFace::Front, 0u, "skybox seam (+Y,+Z) lower-left shows Front TL");
            verifyQuadrantSample(frame, pitchUpBasis, pp::kStockSkyUvInset, 192u, 208u,
                                 pp::SkyFace::Front, 1u, "skybox seam (+Y,+Z) lower-right shows Front TR");
        }
    }

    // 8. Dedicated sky geometry cache upload accounting and pixel verification:
    //    first textured draw uploads, repeated draws with the same face mask and UV bounds
    //    (across camera changes and an intervening scene submitBatch) add zero upload bytes,
    //    and changed UV bounds or a different same-count face mask refresh GPU geometry.
    {
        auto createSplitHorizontalRgba8Texture = [](ID3D11Device* device,
                                                    const Rgb8& leftRgb,
                                                    const Rgb8& rightRgb,
                                                    const char* label) -> SyntheticSolidTexture {
            constexpr std::uint32_t kSplitTexSize = 4u;
            SyntheticSolidTexture out{};
            std::array<std::uint8_t, kSplitTexSize * kSplitTexSize * 4u> pixels{};
            for (std::uint32_t y = 0u; y < kSplitTexSize; ++y) {
                for (std::uint32_t x = 0u; x < kSplitTexSize; ++x) {
                    const Rgb8& rgb = (x < kSplitTexSize / 2u) ? leftRgb : rightRgb;
                    const std::size_t off = (static_cast<std::size_t>(y) * kSplitTexSize + x) * 4u;
                    pixels[off + 0u] = rgb[0];
                    pixels[off + 1u] = rgb[1];
                    pixels[off + 2u] = rgb[2];
                    pixels[off + 3u] = 255u;
                }
            }

            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = kSplitTexSize;
            desc.Height = kSplitTexSize;
            desc.MipLevels = 1u;
            desc.ArraySize = 1u;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1u;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = pixels.data();
            init.SysMemPitch = kSplitTexSize * 4u;
            BR_REQUIRE_HR(device->CreateTexture2D(&desc, &init, out.texture.put()), label);

            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = desc.Format;
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1u;
            BR_REQUIRE_HR(device->CreateShaderResourceView(out.texture.get(), &srvDesc, out.srv.put()), label);
            return out;
        };

        constexpr Rgb8 kSplitLeftRgb{235u, 40u, 35u};
        constexpr Rgb8 kSplitRightRgb{240u, 235u, 40u};
        const SyntheticSolidTexture splitFrontTex = createSplitHorizontalRgba8Texture(
            harness.device(), kSplitLeftRgb, kSplitRightRgb, "CreateTexture2D/SRV(skybox cache split Front)");

        pp::d3d11::D3D11Renderer cacheRenderer;
        BR_REQUIRE_HR(cacheRenderer.initialize(harness.device(), harness.context()),
                      "D3D11Renderer::initialize(skybox geometry cache)");
        cacheRenderer.setUploadTiming(true);
        BR_REQUIRE(cacheRenderer.uploadBytes() == 0u);

        const pp::SkyCameraBasis frontBasis = makeBasis({0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
        const pp::SkyCameraBasis rightBasis = makeBasis({1.f, 0.f, 0.f}, {0.f, 1.f, 0.f});
        const pp::SkyCameraBasis leftBasis = makeBasis({-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f});
        const pp::SkyCameraBasis backBasis = makeBasis({0.f, 0.f, -1.f}, {0.f, 1.f, 0.f});

        // Two distinct 2-face masks (same active face count == 2):
        //   maskASrvs = {Front, Right}
        //   maskBSrvs = {Left, Back}
        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> maskASrvs{};
        maskASrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = splitFrontTex.srv.get();
        maskASrvs[pp::skyFaceIndex(pp::SkyFace::Right)] = allFaceSrvs[pp::skyFaceIndex(pp::SkyFace::Right)];

        std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> maskBSrvs{};
        maskBSrvs[pp::skyFaceIndex(pp::SkyFace::Left)] = allFaceSrvs[pp::skyFaceIndex(pp::SkyFace::Left)];
        maskBSrvs[pp::skyFaceIndex(pp::SkyFace::Back)] = allFaceSrvs[pp::skyFaceIndex(pp::SkyFace::Back)];

        const pp::BoundaryPoint2D shiftedCam{120.f, -80.f};
        BR_REQUIRE(policy.evaluateViewFog(shiftedCam).blendFactor == 1.f);

        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = deepCam;

        // 8a. First textured skybox draw uploads geometry.
        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(frontBasis, maskASrvs, 0.08f, pp::kSkyUvUnit)),
            "skybox cache first textured draw");
        const std::uint64_t bytesAfterFirst = cacheRenderer.uploadBytes();
        BR_REQUIRE(bytesAfterFirst > 0u);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(64u, 64u), kSplitLeftRgb, 2,
                          "skybox cache first draw renders Front left half");
            BR_EXPECT_RGB(frame.pixel(192u, 64u), kSplitRightRgb, 2,
                          "skybox cache first draw renders Front right half");
        }

        // 8b. Repeated draw with identical face mask and UV bounds adds zero bytes even when
        //     camera heading and position change.
        target.cameraXZ = shiftedCam;
        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(rightBasis, maskASrvs, 0.08f, pp::kSkyUvUnit)),
            "skybox cache repeat same mask/uv with camera change");
        BR_REQUIRE(cacheRenderer.uploadBytes() == bytesAfterFirst);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Right)], 2,
                          "skybox cache camera-change hit renders Right (+X)");
        }

        // 8c. An intervening scene submitBatch must not clobber or invalidate the dedicated sky cache.
        target.cameraXZ = deepCam;
        {
            const pp::Point eye{0.f, 0.f, 0.f};
            const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 500.f);
            const pp::DrawBatch interveningQuad =
                makeCameraFacingQuad(eye, cam, 50.f, 40.f, 40.f, kGeomRgb, pp::FogParams{});
            harness.clear();
            BR_REQUIRE_HR(cacheRenderer.submitBatch(target, interveningQuad, harness.whiteSrv()),
                          "skybox cache intervening submitBatch");
        }
        const std::uint64_t bytesAfterSceneBatch = cacheRenderer.uploadBytes();
        BR_REQUIRE(bytesAfterSceneBatch > bytesAfterFirst);

        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(frontBasis, maskASrvs, 0.08f, pp::kSkyUvUnit)),
            "skybox cache repeat after intervening submitBatch");
        BR_REQUIRE(cacheRenderer.uploadBytes() == bytesAfterSceneBatch);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(64u, 64u), kSplitLeftRgb, 2,
                          "skybox cache repeat after submitBatch preserves Front left half");
            BR_EXPECT_RGB(frame.pixel(192u, 64u), kSplitRightRgb, 2,
                          "skybox cache repeat after submitBatch preserves Front right half");
        }

        // 8d. Changed UV bounds with the same face mask refreshes geometry and shifts sampled UVs
        //     into the right texel half across the whole Front face; repeating adds zero bytes.
        constexpr pp::SkyUvBounds rightHalfUv{0.625f, 0.875f};
        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(frontBasis, maskASrvs, 0.08f, rightHalfUv)),
            "skybox cache changed uvBounds refresh");
        const std::uint64_t bytesAfterUvChange = cacheRenderer.uploadBytes();
        BR_REQUIRE(bytesAfterUvChange > bytesAfterSceneBatch);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(64u, 64u), kSplitRightRgb, 2,
                          "skybox cache changed UV shifts Front left sample into right half");
            BR_EXPECT_RGB(frame.pixel(192u, 64u), kSplitRightRgb, 2,
                          "skybox cache changed UV keeps Front right sample in right half");
        }

        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(rightBasis, maskASrvs, 0.08f, rightHalfUv)),
            "skybox cache repeat after uvBounds refresh");
        BR_REQUIRE(cacheRenderer.uploadBytes() == bytesAfterUvChange);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Right)], 2,
                          "skybox cache repeat after UV refresh renders Right (+X)");
        }

        // 8e. Different face mask with the same active face count (2 -> 2) and unchanged UV bounds
        //     refreshes geometry, renders newly bound faces, and falls back on evicted faces.
        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(leftBasis, maskBSrvs, 0.08f, rightHalfUv)),
            "skybox cache different same-count face mask refresh");
        const std::uint64_t bytesAfterMaskChange = cacheRenderer.uploadBytes();
        BR_REQUIRE(bytesAfterMaskChange > bytesAfterUvChange);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Left)], 2,
                          "skybox cache same-count mask refresh renders Left (-X)");
        }

        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(backBasis, maskBSrvs, 0.08f, rightHalfUv)),
            "skybox cache repeat after same-count mask refresh");
        BR_REQUIRE(cacheRenderer.uploadBytes() == bytesAfterMaskChange);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), kFaceColors[pp::skyFaceIndex(pp::SkyFace::Back)], 2,
                          "skybox cache same-count mask hit renders Back (-Z)");
        }

        const Rgb8 expectedFallbackRow64 = expectedBoundarySkyRgb(
            kPolicyFogColor, kSkyZenithColor, 1.f, 64.5f / static_cast<float>(kHeight), 0.5f);
        harness.clear();
        BR_REQUIRE_HR(
            cacheRenderer.drawBoundarySkybox(
                target, makeSkyboxParams(frontBasis, maskBSrvs, 0.08f, rightHalfUv)),
            "skybox cache evicted Front face fallback");
        BR_REQUIRE(cacheRenderer.uploadBytes() == bytesAfterMaskChange);
        {
            const FrameReadback frame = harness.readback();
            BR_EXPECT_RGB(frame.pixel(128u, 64u), expectedFallbackRow64, 3,
                          "skybox cache evicted Front face falls back to sky gradient");
        }

        cacheRenderer.setUploadTiming(false);
    }
}

struct SyntheticBinaryBuilder {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void patchU32(std::size_t offset, std::uint32_t v) {
        data.at(offset + 0u) = static_cast<char>(v & 0xFFu);
        data.at(offset + 1u) = static_cast<char>((v >> 8u) & 0xFFu);
        data.at(offset + 2u) = static_cast<char>((v >> 16u) & 0xFFu);
        data.at(offset + 3u) = static_cast<char>((v >> 24u) & 0xFFu);
    }
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void fill(std::size_t n, std::uint8_t val = 0u) {
        data.insert(data.end(), n, static_cast<char>(val));
    }
    void ascii(std::string_view s) {
        data.insert(data.end(), s.begin(), s.end());
    }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
};

class ScopedTempDir {
public:
    explicit ScopedTempDir(std::string_view tag) {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const auto stamp = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        const auto salt = reinterpret_cast<std::uintptr_t>(this);
        for (std::uint32_t attempt = 0u; attempt < 1024u; ++attempt) {
            const std::string name =
                "pp_blend_warp_" + std::string(tag) + "_" +
                std::to_string(stamp) + "_" +
                std::to_string(salt) + "_" +
                std::to_string(attempt);
            const std::filesystem::path candidate = base / name;
            std::error_code ec;
            if (std::filesystem::create_directory(candidate, ec) && !ec) {
                path_ = candidate;
                return;
            }
        }
        failTest("failed to create unique temporary directory for blend WARP test", __LINE__);
    }

    ~ScopedTempDir() noexcept {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path_, ec);
        }
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

void writeSyntheticFile(const std::filesystem::path& filePath, const std::vector<char>& bytes) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(filePath.parent_path(), ec);
        BR_REQUIRE(!ec);
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    BR_REQUIRE(static_cast<bool>(out));
    if (!bytes.empty()) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        BR_REQUIRE(static_cast<bool>(out));
    }
}

std::vector<char> makeSyntheticQuadSsmBytes(std::string_view textureRef, float halfExtent = 8.f) {
    SyntheticBinaryBuilder b;
    b.ascii("SSMO");
    b.u32(1u);
    // 4 vertices, 2 triangles, 1 material, 1 frame, 0 clips, 1 group, 0 modelTags.
    for (std::uint16_t n : std::array<std::uint16_t, 7>{4u, 2u, 1u, 1u, 0u, 1u, 0u}) {
        b.u16(n);
    }

    struct TriSpec {
        std::array<std::uint16_t, 3> idx;
        std::array<float, 6> uv;
    };
    const std::array<TriSpec, 2> tris{{
        {{0u, 1u, 2u}, {0.f, 1.f, 1.f, 1.f, 1.f, 0.f}},
        {{0u, 2u, 3u}, {0.f, 1.f, 1.f, 0.f, 0.f, 0.f}},
    }};
    for (const TriSpec& tri : tris) {
        b.u16(tri.idx[0]);
        b.u16(tri.idx[1]);
        b.u16(tri.idx[2]);
        b.fill(2u);
        for (float uv : tri.uv) {
            b.f32(uv);
        }
        b.u16(0u);
        b.fill(2u);
    }

    b.fill(4u);
    b.str(textureRef);

    // Frame 0: groupByte = 1, 4 corners in XY plane at z = 0.
    b.fill(8u);
    b.str("Frame-0");
    b.u8(1u);
    const std::array<pp::Point, 4> pts{{
        {-halfExtent, -halfExtent, 0.f},
        {+halfExtent, -halfExtent, 0.f},
        {+halfExtent, +halfExtent, 0.f},
        {-halfExtent, +halfExtent, 0.f},
    }};
    for (const pp::Point& p : pts) {
        b.f32(p.x);
        b.f32(p.y);
        b.f32(p.z);
    }

    // Group 0: visible flag 0x02, 1 skin -> material 0, 0 tags.
    b.u32(0x02u);
    b.u32(0u);
    b.str("quad");
    b.u16(1u);
    b.u16(0u);
    b.str("NewSkin");
    b.u16(0u);
    return b.data;
}

std::vector<char> makeSyntheticSplitStex4x4Bytes(
    std::string_view format,
    const std::vector<std::pair<std::string, std::string>>& headerTags,
    const Rgb8& leftRgb,
    std::uint8_t leftAlpha,
    const Rgb8& rightRgb,
    std::uint8_t rightAlpha) {
    const bool hasAlpha = (format == "8888");
    BR_REQUIRE(format == "888" || format == "8888");
    constexpr std::uint32_t kTexW = 4u;
    constexpr std::uint32_t kTexH = 4u;
    constexpr std::uint32_t kRowStride = kTexW * 3u;

    SyntheticBinaryBuilder b;
    b.ascii("STEX");
    b.u32(1u);
    b.fill(8u);
    b.u32(kTexW);
    b.u32(kTexH);
    b.u32(1u);
    b.fill(4u);
    b.u32(static_cast<std::uint32_t>(headerTags.size()));
    b.u32(0u);
    b.ascii("STEX");

    for (const auto& kv : headerTags) {
        b.str(kv.first);
        b.str(kv.second);
    }

    b.str(format);
    b.u32(kTexW);
    b.u32(kTexH);
    b.fill(1104u);
    b.u16(0u); // 0 descriptor tags

    const std::size_t mipEntryOffset = b.data.size();
    b.u32(kTexW);
    b.u32(kTexH);
    b.u32(kRowStride);
    b.fill(16u);
    b.u32(0u);
    b.u32(0u);

    // STEX 888/8888 stores 24-bit color rows in BGR byte order.
    const std::uint32_t colorOffset = static_cast<std::uint32_t>(b.data.size());
    for (std::uint32_t y = 0u; y < kTexH; ++y) {
        for (std::uint32_t x = 0u; x < kTexW; ++x) {
            const Rgb8& rgb = (x < 2u) ? leftRgb : rightRgb;
            b.u8(rgb[2]);
            b.u8(rgb[1]);
            b.u8(rgb[0]);
        }
    }

    std::uint32_t alphaOffset = 0u;
    if (hasAlpha) {
        alphaOffset = static_cast<std::uint32_t>(b.data.size());
        for (std::uint32_t y = 0u; y < kTexH; ++y) {
            for (std::uint32_t x = 0u; x < kTexW; ++x) {
                b.u8((x < 2u) ? leftAlpha : rightAlpha);
            }
        }
    }

    b.patchU32(mipEntryOffset + 28u, colorOffset);
    b.patchU32(mipEntryOffset + 32u, alphaOffset);
    return b.data;
}

ComRef<ID3D11ShaderResourceView> createSplitRgba4x4Srv(ID3D11Device* device,
                                                        const Rgba8& leftRgba,
                                                        const Rgba8& rightRgba) {
    constexpr std::uint32_t kTexW = 4u;
    constexpr std::uint32_t kTexH = 4u;
    std::array<std::uint8_t, kTexW * kTexH * 4u> pixels{};
    for (std::uint32_t y = 0u; y < kTexH; ++y) {
        for (std::uint32_t x = 0u; x < kTexW; ++x) {
            const Rgba8& c = (x < 2u) ? leftRgba : rightRgba;
            const std::size_t dst = (static_cast<std::size_t>(y) * kTexW + x) * 4u;
            pixels[dst + 0u] = c[0];
            pixels[dst + 1u] = c[1];
            pixels[dst + 2u] = c[2];
            pixels[dst + 3u] = c[3];
        }
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = kTexW;
    desc.Height = kTexH;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = pixels.data();
    initData.SysMemPitch = kTexW * 4u;

    ComRef<ID3D11Texture2D> tex;
    BR_REQUIRE_HR(device->CreateTexture2D(&desc, &initData, tex.put()),
                  "CreateTexture2D(splitRgba4x4)");

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1u;

    ComRef<ID3D11ShaderResourceView> srv;
    BR_REQUIRE_HR(device->CreateShaderResourceView(tex.get(), &srvDesc, srv.put()),
                  "CreateShaderResourceView(splitRgba4x4)");
    return srv;
}

void testAdditiveBlendAndMaterialRoutingWarp(WarpHarness& harness) {
    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const pp::FogParams noFog{};
    const Rgb8 bgRgb{60u, 80u, 100u};

    const pp::DrawBatch bgQuad =
        makeCameraFacingQuad(eye, cam, 80.f, 90.f, 90.f, bgRgb, noFog);

    // 1. Direct D3D11Renderer WARP check: Standard SrcAlpha/InvSrcAlpha vs Additive One/One
    //    (including saturation clamping, alpha independence, black additive no-op, and ReadOnly depth).
    {
        const Rgb8 fgRgb{100u, 120u, 200u};
        pp::DrawBatch blendQuad =
            makeCameraFacingQuad(eye, cam, 50.f, 40.f, 40.f, fgRgb, noFog);
        blendQuad.state.alpha = pp::AlphaMode::AlphaBlend;
        blendQuad.state.depth = pp::DepthMode::ReadOnly;
        blendQuad.state.vertexColor = pp::VertexColorMode::ModulateRgba;
        for (pp::SceneVertex& v : blendQuad.vertices) {
            v.alpha = 128u;
        }

        const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

        // Capture reference background depth.
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(blend test bg reference)");
        const FrameReadback bgRef = harness.readback();
        const float bgDepth = bgRef.hasDepth ? bgRef.depthAt(128u, 128u) : 1.f;
        BR_EXPECT_RGB(bgRef.pixel(128u, 128u), bgRgb, 1, "blend test background reference");

        // 1a. Default BlendMode::Standard uses SrcAlpha / InvSrcAlpha:
        //     (100,120,200)*(128/255) + (60,80,100)*(127/255) = (80,100,150).
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(standard blend bg)");
        BR_REQUIRE_HR(harness.submit(target, blendQuad), "submit(standard blend default)");
        const FrameReadback stdFrame = harness.readback();
        BR_EXPECT_RGB(stdFrame.pixel(128u, 128u), (Rgb8{80u, 100u, 150u}), 2,
                      "Standard AlphaBlend must remain SrcAlpha/InvSrcAlpha");
        BR_EXPECT_RGB(stdFrame.pixel(16u, 16u), bgRgb, 1,
                      "Standard AlphaBlend outside quad preserves background");
        if (stdFrame.hasDepth) {
            BR_REQUIRE(stdFrame.depthAt(128u, 128u) == bgDepth);
        }

        // 1b. Explicit BlendMode::Additive uses One / One (ignores src alpha 128, saturates B):
        //     clamp((60,80,100) + (100,120,200), 255) = (160,200,255).
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(additive blend bg)");
        BR_REQUIRE_HR(harness.submit(target, blendQuad, pp::d3d11::BlendMode::Additive),
                      "submit(additive blend fg)");
        const FrameReadback addFrame = harness.readback();
        BR_EXPECT_RGB(addFrame.pixel(128u, 128u), (Rgb8{160u, 200u, 255u}), 2,
                      "Additive AlphaBlend must add One/One and saturate at 255");
        BR_EXPECT_RGB(addFrame.pixel(16u, 16u), bgRgb, 1,
                      "Additive AlphaBlend outside quad preserves background");
        if (addFrame.hasDepth) {
            BR_REQUIRE(addFrame.depthAt(128u, 128u) == bgDepth);
        }

        // 1c. Black (0,0,0,255) quad: Additive leaves background unchanged; Standard overwrites to black.
        pp::DrawBatch blackQuad =
            makeCameraFacingQuad(eye, cam, 50.f, 40.f, 40.f, Rgb8{0u, 0u, 0u}, noFog);
        blackQuad.state.alpha = pp::AlphaMode::AlphaBlend;
        blackQuad.state.depth = pp::DepthMode::ReadOnly;
        blackQuad.state.vertexColor = pp::VertexColorMode::ModulateRgba;

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(black additive bg)");
        BR_REQUIRE_HR(harness.submit(target, blackQuad, pp::d3d11::BlendMode::Additive),
                      "submit(black additive fg)");
        BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), bgRgb, 1,
                      "Black additive quad must leave background untouched");

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(black standard bg)");
        BR_REQUIRE_HR(harness.submit(target, blackQuad, pp::d3d11::BlendMode::Standard),
                      "submit(black standard fg)");
        BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), (Rgb8{0u, 0u, 0u}), 1,
                      "Black opaque-alpha Standard blend must overwrite background to black");
    }

    // 2. Alpha-test preservation across AlphaTest, AlphaTestAndBlend(Standard), and
    //    AlphaTestAndBlend(Additive) using a split 4x4 RGBA8 texture (left a=64 clipped, right a=192 passes).
    {
        const ComRef<ID3D11ShaderResourceView> splitSrv =
            createSplitRgba4x4Srv(harness.device(), Rgba8{80u, 100u, 60u, 64u}, Rgba8{80u, 100u, 60u, 192u});
        const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(alpha test bg ref)");
        const FrameReadback bgRef = harness.readback();
        const float bgDepth = bgRef.hasDepth ? bgRef.depthAt(128u, 128u) : 1.f;

        pp::DrawBatch splitQuad =
            makeCameraFacingQuad(eye, cam, 50.f, 40.f, 40.f, Rgb8{255u, 255u, 255u}, noFog);
        splitQuad.state.alphaReference = 128.5f / 255.f;
        splitQuad.state.vertexColor = pp::VertexColorMode::Ignore;

        // 2a. AlphaMode::AlphaTest (Standard): left clipped (bg + bgDepth), right opaque (new depth).
        splitQuad.state.alpha = pp::AlphaMode::AlphaTest;
        splitQuad.state.depth = pp::DepthMode::ReadWrite;
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(AlphaTest bg)");
        BR_REQUIRE_HR(harness.submitWithSrv(target, splitQuad, splitSrv.get(), pp::d3d11::BlendMode::Standard),
                      "submit(AlphaTest split)");
        const FrameReadback atFrame = harness.readback();
        BR_EXPECT_RGB(atFrame.pixel(80u, 128u), bgRgb, 1, "AlphaTest left half must be clipped");
        BR_EXPECT_RGB(atFrame.pixel(176u, 128u), (Rgb8{80u, 100u, 60u}), 1,
                      "AlphaTest right half must write opaque color");
        if (atFrame.hasDepth) {
            BR_REQUIRE(atFrame.depthAt(80u, 128u) == bgDepth);
            BR_REQUIRE(atFrame.depthAt(176u, 128u) < bgDepth);
        }

        // 2b. AlphaMode::AlphaTestAndBlend + BlendMode::Standard: left clipped, right SrcAlpha/InvSrcAlpha.
        splitQuad.state.alpha = pp::AlphaMode::AlphaTestAndBlend;
        splitQuad.state.depth = pp::DepthMode::ReadOnly;
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(AlphaTestAndBlend std bg)");
        BR_REQUIRE_HR(harness.submitWithSrv(target, splitQuad, splitSrv.get(), pp::d3d11::BlendMode::Standard),
                      "submit(AlphaTestAndBlend std split)");
        const FrameReadback atStdFrame = harness.readback();
        BR_EXPECT_RGB(atStdFrame.pixel(80u, 128u), bgRgb, 1,
                      "AlphaTestAndBlend(Standard) left half must be clipped");
        BR_EXPECT_RGB(atStdFrame.pixel(176u, 128u), (Rgb8{75u, 95u, 70u}), 2,
                      "AlphaTestAndBlend(Standard) right half must use SrcAlpha/InvSrcAlpha");
        if (atStdFrame.hasDepth) {
            BR_REQUIRE(atStdFrame.depthAt(80u, 128u) == bgDepth);
            BR_REQUIRE(atStdFrame.depthAt(176u, 128u) == bgDepth);
        }

        // 2c. AlphaMode::AlphaTestAndBlend + BlendMode::Additive: left clipped, right One/One additive.
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(AlphaTestAndBlend add bg)");
        BR_REQUIRE_HR(harness.submitWithSrv(target, splitQuad, splitSrv.get(), pp::d3d11::BlendMode::Additive),
                      "submit(AlphaTestAndBlend add split)");
        const FrameReadback atAddFrame = harness.readback();
        BR_EXPECT_RGB(atAddFrame.pixel(80u, 128u), bgRgb, 1,
                      "AlphaTestAndBlend(Additive) left half must remain clipped");
        BR_EXPECT_RGB(atAddFrame.pixel(176u, 128u), (Rgb8{140u, 180u, 160u}), 2,
                      "AlphaTestAndBlend(Additive) right half must blend additively One/One");
        if (atAddFrame.hasDepth) {
            BR_REQUIRE(atAddFrame.depthAt(80u, 128u) == bgDepth);
            BR_REQUIRE(atAddFrame.depthAt(176u, 128u) == bgDepth);
        }
    }

    // 3. Fail-closed invalid BlendMode rejection on D3D11Renderer and ProductionD3D11Submitter.
    {
        const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        pp::DrawBatch opaqueQuad =
            makeCameraFacingQuad(eye, cam, 50.f, 40.f, 40.f, Rgb8{200u, 50u, 50u}, noFog);
        opaqueQuad.state.alpha = pp::AlphaMode::Opaque;

        pp::DrawBatch alphaTestQuad = opaqueQuad;
        alphaTestQuad.state.alpha = pp::AlphaMode::AlphaTest;

        pp::DrawBatch alphaBlendQuad = opaqueQuad;
        alphaBlendQuad.state.alpha = pp::AlphaMode::AlphaBlend;

        const auto invalidMode = static_cast<pp::d3d11::BlendMode>(2u);
        BR_REQUIRE(!pp::d3d11::isValidBlendMode(invalidMode));
        BR_REQUIRE(pp::d3d11::isValidBlendMode(pp::d3d11::BlendMode::Standard));
        BR_REQUIRE(pp::d3d11::isValidBlendMode(pp::d3d11::BlendMode::Additive));

        harness.clear();
        BR_REQUIRE(harness.submit(target, opaqueQuad, pp::d3d11::BlendMode::Additive) == E_INVALIDARG);
        BR_REQUIRE(harness.submit(target, alphaTestQuad, pp::d3d11::BlendMode::Additive) == E_INVALIDARG);
        BR_REQUIRE(harness.submit(target, alphaBlendQuad, invalidMode) == E_INVALIDARG);

        pp::d3d11::ProductionD3D11Submitter prodSubmitter;
        BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(blend rejection)");
        BR_REQUIRE(prodSubmitter.submitBatch(target, opaqueQuad, harness.whiteSrv(),
                                             pp::d3d11::BlendMode::Additive) == E_INVALIDARG);
        BR_REQUIRE(!prodSubmitter.lastError().empty());
        BR_REQUIRE(prodSubmitter.submitBatch(target, alphaTestQuad, harness.whiteSrv(),
                                             pp::d3d11::BlendMode::Additive) == E_INVALIDARG);
        BR_REQUIRE(!prodSubmitter.lastError().empty());
        BR_REQUIRE(prodSubmitter.submitBatch(target, alphaBlendQuad, harness.whiteSrv(),
                                             invalidMode) == E_INVALIDARG);
        BR_REQUIRE(!prodSubmitter.lastError().empty());

        const FrameReadback untouched = harness.readback();
        BR_EXPECT_RGB(untouched.pixel(128u, 128u), kClearRgb, 1,
                      "Rejected invalid BlendMode calls must leave color target untouched");
        BR_REQUIRE(untouched.pixel(128u, 128u)[3] == 0u);
        if (untouched.hasDepth) {
            BR_REQUIRE(untouched.depthAt(128u, 128u) == 1.f);
        }
    }

    // 4. Placed-model STEX metadata rules: additive is active ONLY when RSAlphaBlend is enabled
    //    AND both TXT-RSSrcBlend="One" and TXT-RSDstBlend="One" are explicitly specified.
    {
        auto inspectFromTags = [](std::string_view fmt,
                                  const std::vector<std::pair<std::string, std::string>>& tags) {
            const std::vector<char> bytes = makeSyntheticSplitStex4x4Bytes(
                fmt, tags, Rgb8{100u, 100u, 100u}, 40u, Rgb8{100u, 100u, 100u}, 200u);
            pp::Reader reader(bytes);
            pp::StexTexture stex(reader);
            return pp::inspectStexMaterialMetadata(stex, true);
        };

        // Explicit One/One with RSAlphaBlend=Yes (including mixed case / whitespace).
        const pp::StexMaterialMetadata holoMeta = inspectFromTags("888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSSrcBlend", " ONE "},
            {"TXT-RSDstBlend", "one"},
            {"TXT-RSZWrite", "No"},
            {"TXT-RSFog", "No"},
        });
        BR_REQUIRE(holoMeta.effectiveAlphaBlend && holoMeta.srcBlendIsOne && holoMeta.dstBlendIsOne);
        BR_REQUIRE(holoMeta.additiveBlend && holoMeta.usesNonStandardBlendFactors);

        // RSAlphaBlend=No or omitted must NOT enable additive even if SrcBlend=One, DstBlend=One.
        const pp::StexMaterialMetadata disabledMeta = inspectFromTags("888", {
            {"TXT-RSAlphaBlend", "No"},
            {"TXT-RSSrcBlend", "One"},
            {"TXT-RSDstBlend", "One"},
        });
        BR_REQUIRE(!disabledMeta.effectiveAlphaBlend && !disabledMeta.additiveBlend);

        const pp::StexMaterialMetadata omittedBlendEnable = inspectFromTags("888", {
            {"TXT-RSSrcBlend", "One"},
            {"TXT-RSDstBlend", "One"},
        });
        BR_REQUIRE(!omittedBlendEnable.effectiveAlphaBlend && !omittedBlendEnable.additiveBlend);

        // Partial / non-One-One blend factors must NOT speculatively enable additive.
        const pp::StexMaterialMetadata partialSrcOnly = inspectFromTags("888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSSrcBlend", "One"},
        });
        BR_REQUIRE(partialSrcOnly.effectiveAlphaBlend && !partialSrcOnly.additiveBlend &&
                   partialSrcOnly.usesNonStandardBlendFactors);

        const pp::StexMaterialMetadata srcAlphaOne = inspectFromTags("8888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSSrcBlend", "SrcAlpha"},
            {"TXT-RSDstBlend", "One"},
        });
        BR_REQUIRE(srcAlphaOne.effectiveAlphaBlend && !srcAlphaOne.additiveBlend &&
                   srcAlphaOne.usesNonStandardBlendFactors);

        const pp::StexMaterialMetadata multiplyMeta = inspectFromTags("888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSSrcBlend", "Zero"},
            {"TXT-RSDstBlend", "SrcColor"},
        });
        BR_REQUIRE(multiplyMeta.effectiveAlphaBlend && !multiplyMeta.additiveBlend &&
                   multiplyMeta.usesNonStandardBlendFactors);

        // Cutout foliage (One/Zero) stays non-blended AlphaTest.
        const pp::StexMaterialMetadata cutoutMeta = inspectFromTags("8888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSSrcBlend", "One"},
            {"TXT-RSDstBlend", "Zero"},
            {"TXT-RSAlphaTest", "Yes"},
            {"TXT-RSAlphaFunc", "Greater"},
            {"TXT-RSAlphaRef", "128"},
            {"TXT-RSZWrite", "Yes"},
        });
        BR_REQUIRE(!cutoutMeta.effectiveAlphaBlend && !cutoutMeta.additiveBlend &&
                   !cutoutMeta.usesNonStandardBlendFactors);

        // Dinosaur 8888 alpha skin (omitted SrcBlend/DstBlend) stays standard AlphaTestAndBlend.
        const pp::StexMaterialMetadata dinoMeta = inspectFromTags("8888", {
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSAlphaTest", "Yes"},
            {"TXT-RSAlphaFunc", "Greater"},
            {"TXT-RSAlphaRef", "128"},
            {"TXT-RSZWrite", "No"},
            {"TXT-RSCull", "None"},
        });
        BR_REQUIRE(dinoMeta.effectiveAlphaBlend && !dinoMeta.additiveBlend &&
                   !dinoMeta.usesNonStandardBlendFactors);
    }

    // 5. End-to-end placed_models.hpp assembly -> mergeStaticPlacedModelBatches ->
    //    PlacedModelGpuCache -> submitPlacedModelPass on WARP (both D3D11Renderer and
    //    ProductionD3D11Submitter).
    {
        ScopedTempDir tmp("placed_models");
        const std::filesystem::path modelsDir = tmp.path() / "models";
        const std::filesystem::path stxDir = tmp.path() / "stx";

        writeSyntheticFile(modelsDir / "holo_add.ssm",
                           makeSyntheticQuadSsmBytes("file;holo_add.stx"));
        writeSyntheticFile(modelsDir / "holo_add_cutout.ssm",
                           makeSyntheticQuadSsmBytes("file;holo_add_cutout.stx"));
        writeSyntheticFile(modelsDir / "dino_std_alpha.ssm",
                           makeSyntheticQuadSsmBytes("file;dino_std_alpha.stx"));
        writeSyntheticFile(modelsDir / "foliage_cutout.ssm",
                           makeSyntheticQuadSsmBytes("file;foliage_cutout.stx"));

        writeSyntheticFile(
            stxDir / "0001-holo_add.stx",
            makeSyntheticSplitStex4x4Bytes(
                "888",
                {
                    {"TXT-RSAlphaBlend", "Yes"},
                    {"TXT-RSSrcBlend", "One"},
                    {"TXT-RSDstBlend", "One"},
                    {"TXT-RSAlphaTest", "No"},
                    {"TXT-RSZTest", "Yes"},
                    {"TXT-RSZWrite", "No"},
                    {"TXT-RSCull", "None"},
                    {"TXT-RSFog", "No"},
                },
                Rgb8{90u, 110u, 210u}, 255u,
                Rgb8{90u, 110u, 210u}, 255u));

        writeSyntheticFile(
            stxDir / "0002-holo_add_cutout.stx",
            makeSyntheticSplitStex4x4Bytes(
                "8888",
                {
                    {"TXT-RSAlphaBlend", "Yes"},
                    {"TXT-RSSrcBlend", "One"},
                    {"TXT-RSDstBlend", "One"},
                    {"TXT-RSAlphaTest", "Yes"},
                    {"TXT-RSAlphaFunc", "Greater"},
                    {"TXT-RSAlphaRef", "128"},
                    {"TXT-RSZTest", "Yes"},
                    {"TXT-RSZWrite", "No"},
                    {"TXT-RSCull", "None"},
                    {"TXT-RSFog", "No"},
                },
                Rgb8{80u, 100u, 60u}, 40u,
                Rgb8{80u, 100u, 60u}, 200u));

        writeSyntheticFile(
            stxDir / "0003-dino_std_alpha.stx",
            makeSyntheticSplitStex4x4Bytes(
                "8888",
                {
                    {"TXT-RSAlphaBlend", "Yes"},
                    {"TXT-RSAlphaTest", "Yes"},
                    {"TXT-RSAlphaFunc", "Greater"},
                    {"TXT-RSAlphaRef", "128"},
                    {"TXT-RSZTest", "Yes"},
                    {"TXT-RSZWrite", "No"},
                    {"TXT-RSCull", "None"},
                },
                Rgb8{80u, 100u, 60u}, 40u,
                Rgb8{80u, 100u, 60u}, 192u));

        writeSyntheticFile(
            stxDir / "0004-foliage_cutout.stx",
            makeSyntheticSplitStex4x4Bytes(
                "8888",
                {
                    {"TXT-RSAlphaBlend", "Yes"},
                    {"TXT-RSSrcBlend", "One"},
                    {"TXT-RSDstBlend", "Zero"},
                    {"TXT-RSAlphaTest", "Yes"},
                    {"TXT-RSAlphaFunc", "Greater"},
                    {"TXT-RSAlphaRef", "128"},
                    {"TXT-RSZTest", "Yes"},
                    {"TXT-RSZWrite", "Yes"},
                    {"TXT-RSCull", "None"},
                },
                Rgb8{80u, 100u, 60u}, 40u,
                Rgb8{80u, 100u, 60u}, 200u));

        const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsDir);
        const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

        pp::PlacedModelAssemblyOptions opts{};
        opts.viewProjection = cam.viewProjection;
        opts.fog = noFog;
        opts.transform.axisConvention = pp::ModelAxisConvention::YUpIdentity;
        opts.transform.applyNormalAnchorTransform = false;
        opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.defaultState.filter = pp::FilterMode::Point;
        opts.defaultState.vertexColor = pp::VertexColorMode::Ignore;

        // 5a. Combined scene verifies assembly + sort + mergeStaticPlacedModelBatches accounting.
        {
            const std::vector<pp::PlacedModelSpec> allSpecs = {
                pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 0.f, 0.f, 10.f, 0.f, 1.f},
                pp::PlacedModelSpec{"holo_add_cutout.ssm", {}, "dinosaur", 0.f, 0.f, 12.f, 0.f, 1.f},
                pp::PlacedModelSpec{"dino_std_alpha.ssm", {}, "dinosaur", 0.f, 0.f, 14.f, 0.f, 1.f},
                pp::PlacedModelSpec{"foliage_cutout.ssm", {}, "prop", 0.f, 0.f, 16.f, 0.f, 1.f},
            };
            pp::PlacedModelScene combined =
                pp::assemblePlacedModels(allSpecs, modelCorpus, stxCorpus, opts);
            BR_REQUIRE(combined.stats.batchesTotal == 4u);
            BR_REQUIRE(combined.stats.batchesOpaque == 0u);
            BR_REQUIRE(combined.stats.batchesAlphaTest == 1u);
            BR_REQUIRE(combined.stats.batchesAlphaBlend == 3u);
            BR_REQUIRE(combined.stats.batchesAdditiveBlend == 2u);

            pp::sortPlacedModelBatchesForDraw(combined, eye);
            const pp::PlacedModelScene merged = pp::mergeStaticPlacedModelBatches(combined);
            BR_REQUIRE(merged.stats.batchesTotal == 4u);
            BR_REQUIRE(merged.stats.batchesAlphaTest == 1u);
            BR_REQUIRE(merged.stats.batchesAlphaBlend == 3u);
            BR_REQUIRE(merged.stats.batchesAdditiveBlend == 2u);
            BR_REQUIRE(merged.batches[0].pass == pp::ModelRenderPass::AlphaTest &&
                       !merged.batches[0].usesAdditiveBlend);
            std::size_t additiveInTail = 0u;
            for (std::size_t i = 1u; i < merged.batches.size(); ++i) {
                BR_REQUIRE(merged.batches[i].pass == pp::ModelRenderPass::AlphaBlend);
                if (merged.batches[i].usesAdditiveBlend) {
                    ++additiveInTail;
                }
            }
            BR_REQUIRE(additiveInTail == 2u);
        }

        const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        auto renderSingleModel = [&](const char* modelFile,
                                     pp::ModelPassFilter filter,
                                     pp::d3d11::PlacedModelSubmitStats& outStats) -> FrameReadback {
            const std::vector<pp::PlacedModelSpec> one = {
                pp::PlacedModelSpec{modelFile, {}, "dinosaur", 0.f, 0.f, 10.f, 0.f, 1.f},
            };
            const pp::PlacedModelScene scene =
                pp::assemblePlacedModels(one, modelCorpus, stxCorpus, opts);
            pp::d3d11::PlacedModelGpuCache cache;
            const pp::d3d11::PlacedModelUploadStats up =
                cache.uploadSceneTextures(harness.device(), scene);
            BR_REQUIRE(up.failed == 0u && up.requested == 1u);

            harness.clear();
            BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(placed model bg)");
            BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                              harness.renderer(), target, scene, cache, filter, &outStats, false),
                          "submitPlacedModelPass");
            return harness.readback();
        };

        // 5b. Explicit additive hologram STEX -> (60,80,100) + (90,110,210) = (150,190,255).
        {
            pp::d3d11::PlacedModelSubmitStats st{};
            const FrameReadback frame =
                renderSingleModel("holo_add.ssm", pp::ModelPassFilter::AlphaBlendOnly, st);
            BR_REQUIRE(st.batchesSubmitted == 1u && st.batchesSubmittedAdditive == 1u);
            BR_EXPECT_RGB(frame.pixel(128u, 128u), (Rgb8{150u, 190u, 255u}), 2,
                          "PlacedModel holo_add must render additively One/One");
        }

        // 5c. Explicit additive + alpha-test STEX -> left clipped, right additive (140,180,160).
        {
            pp::d3d11::PlacedModelSubmitStats st{};
            const FrameReadback frame =
                renderSingleModel("holo_add_cutout.ssm", pp::ModelPassFilter::AlphaBlendOnly, st);
            BR_REQUIRE(st.batchesSubmitted == 1u && st.batchesSubmittedAdditive == 1u);
            BR_EXPECT_RGB(frame.pixel(80u, 128u), bgRgb, 1,
                          "PlacedModel holo_add_cutout left half must be clipped");
            BR_EXPECT_RGB(frame.pixel(176u, 128u), (Rgb8{140u, 180u, 160u}), 2,
                          "PlacedModel holo_add_cutout right half must blend additively One/One");
        }

        // 5d. Standard dinosaur 8888 alpha skin -> left clipped, right SrcAlpha/InvSrcAlpha (75,95,70).
        {
            pp::d3d11::PlacedModelSubmitStats st{};
            const FrameReadback frame =
                renderSingleModel("dino_std_alpha.ssm", pp::ModelPassFilter::AlphaBlendOnly, st);
            BR_REQUIRE(st.batchesSubmitted == 1u && st.batchesSubmittedAdditive == 0u);
            BR_EXPECT_RGB(frame.pixel(80u, 128u), bgRgb, 1,
                          "PlacedModel dino_std_alpha left half must be clipped");
            BR_EXPECT_RGB(frame.pixel(176u, 128u), (Rgb8{75u, 95u, 70u}), 2,
                          "PlacedModel dino_std_alpha right half must preserve SrcAlpha/InvSrcAlpha");
        }

        // 5e. Foliage One/Zero cutout -> OpaqueAndAlphaTest pass, left clipped, right opaque + depth write.
        {
            harness.clear();
            BR_REQUIRE_HR(harness.submit(target, bgQuad), "submit(foliage bg ref)");
            const FrameReadback bgRef = harness.readback();
            const float bgDepth = bgRef.hasDepth ? bgRef.depthAt(128u, 128u) : 1.f;

            pp::d3d11::PlacedModelSubmitStats st{};
            const FrameReadback frame =
                renderSingleModel("foliage_cutout.ssm", pp::ModelPassFilter::OpaqueAndAlphaTest, st);
            BR_REQUIRE(st.batchesSubmitted == 1u && st.batchesSubmittedAdditive == 0u);
            BR_EXPECT_RGB(frame.pixel(80u, 128u), bgRgb, 1,
                          "PlacedModel foliage_cutout left half must be clipped");
            BR_EXPECT_RGB(frame.pixel(176u, 128u), (Rgb8{80u, 100u, 60u}), 1,
                          "PlacedModel foliage_cutout right half must stay opaque cutout");
            if (frame.hasDepth) {
                BR_REQUIRE(frame.depthAt(80u, 128u) == bgDepth);
                BR_REQUIRE(frame.depthAt(176u, 128u) < bgDepth);
            }
        }

        // 5f. ProductionD3D11Submitter + submitPlacedModelPass forwards BlendMode::Additive cleanly
        //     under mandatory clamped boundary fog policy.
        {
            const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
            pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
            prodTarget.boundaryFog = &policy;
            prodTarget.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};
            prodTarget.boundaryFogRangePolicy =
                pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

            pp::d3d11::ProductionD3D11Submitter prodSubmitter;
            BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                          "ProductionD3D11Submitter::initialize(placed model additive)");

            const std::vector<pp::PlacedModelSpec> one = {
                pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 0.f, 0.f, 10.f, 0.f, 1.f},
            };
            const pp::PlacedModelScene scene =
                pp::assemblePlacedModels(one, modelCorpus, stxCorpus, opts);
            pp::d3d11::PlacedModelGpuCache cache;
            const pp::d3d11::PlacedModelUploadStats up =
                cache.uploadSceneTextures(harness.device(), scene);
            BR_REQUIRE(up.failed == 0u && up.requested == 1u);

            harness.clear();
            BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, bgQuad, harness.whiteSrv()),
                          "ProductionD3D11Submitter::submitBatch(bg)");
            pp::d3d11::PlacedModelSubmitStats prodStats{};
            BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                              prodSubmitter, prodTarget, scene, cache,
                              pp::ModelPassFilter::AlphaBlendOnly, &prodStats, false),
                          "submitPlacedModelPass(ProductionD3D11Submitter additive)");
            BR_REQUIRE(prodStats.batchesSubmitted == 1u && prodStats.batchesSubmittedAdditive == 1u);
            BR_REQUIRE(prodSubmitter.lastError().empty());
            BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), (Rgb8{150u, 190u, 255u}), 2,
                          "ProductionD3D11Submitter must render explicit additive placed model as One/One");

            // 5g. Placed additive model with TXT-RSFog="No" still honors mandatory boundary fog
            //     override and attenuates source RGB toward black at mid-fog and full boundary fog.
            pp::PlacedModelAssemblyOptions fogOpts = opts;
            fogOpts.respectStexFogTag = true;
            fogOpts.fog = pp::FogParams{true, 1.f, 2.f, kLegacyFogColor};

            constexpr std::array<float, 4> kDarkClear{51.f / 255.f, 64.f / 255.f, 77.f / 255.f, 1.f};
            constexpr Rgb8 kDarkClearRgb{51u, 64u, 77u};
            const Rgb8 solidPolicyFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);

            // Mid-fog (z = 280, midpoint of custom [200, 360] -> f = 0.5):
            // (51,64,77) + 0.5 * (90,110,210) = (96,119,182).
            {
                const std::vector<pp::PlacedModelSpec> midSpec = {
                    pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 0.f, 0.f, 280.f, 0.f, 20.f},
                };
                const pp::PlacedModelScene midScene =
                    pp::assemblePlacedModels(midSpec, modelCorpus, stxCorpus, fogOpts);
                BR_REQUIRE(midScene.batches.size() == 1u);
                BR_REQUIRE(midScene.batches[0].usesAdditiveBlend);
                BR_REQUIRE(!midScene.batches[0].batch.fog.enabled);

                pp::d3d11::PlacedModelGpuCache midCache;
                const pp::d3d11::PlacedModelUploadStats midUp =
                    midCache.uploadSceneTextures(harness.device(), midScene);
                BR_REQUIRE(midUp.failed == 0u && midUp.requested == 1u);

                harness.clear(kDarkClear);
                pp::d3d11::PlacedModelSubmitStats midStats{};
                BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                                  prodSubmitter, prodTarget, midScene, midCache,
                                  pp::ModelPassFilter::AlphaBlendOnly, &midStats, false),
                              "submitPlacedModelPass(ProductionD3D11Submitter additive mid-fog)");
                BR_REQUIRE(midStats.batchesSubmitted == 1u && midStats.batchesSubmittedAdditive == 1u);
                BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), (Rgb8{96u, 119u, 182u}), 3,
                              "PlacedModel holo_add at 50% boundary fog must attenuate source toward black");
            }

            // Full boundary fog (z = 400, fogEnd = 360 <= 400 < farClip = 440 -> f = 1.0):
            // source attenuates to black (0,0,0), leaving both dark background and solid fogged
            // background untouched with zero double-brightening ghost.
            {
                const std::vector<pp::PlacedModelSpec> fullSpec = {
                    pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 0.f, 0.f, 400.f, 0.f, 30.f},
                };
                const pp::PlacedModelScene fullScene =
                    pp::assemblePlacedModels(fullSpec, modelCorpus, stxCorpus, fogOpts);
                BR_REQUIRE(fullScene.batches.size() == 1u);
                BR_REQUIRE(fullScene.batches[0].usesAdditiveBlend);
                BR_REQUIRE(!fullScene.batches[0].batch.fog.enabled);

                pp::d3d11::PlacedModelGpuCache fullCache;
                const pp::d3d11::PlacedModelUploadStats fullUp =
                    fullCache.uploadSceneTextures(harness.device(), fullScene);
                BR_REQUIRE(fullUp.failed == 0u && fullUp.requested == 1u);

                harness.clear(kDarkClear);
                pp::d3d11::PlacedModelSubmitStats fullStats{};
                BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                                  prodSubmitter, prodTarget, fullScene, fullCache,
                                  pp::ModelPassFilter::AlphaBlendOnly, &fullStats, false),
                              "submitPlacedModelPass(ProductionD3D11Submitter additive full-fog dark)");
                BR_REQUIRE(fullStats.batchesSubmitted == 1u && fullStats.batchesSubmittedAdditive == 1u);
                BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), kDarkClearRgb, 1,
                              "PlacedModel holo_add at full boundary fog must attenuate to black over dark bg");

                const pp::DrawBatch farFoggedBg =
                    makeCameraFacingQuad(eye, cam, 420.f, 500.f, 500.f, kGeomRgb, noFog);
                harness.clear();
                BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, farFoggedBg, harness.whiteSrv()),
                              "submitBatch(farFoggedBg)");
                fullStats = {};
                BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                                  prodSubmitter, prodTarget, fullScene, fullCache,
                                  pp::ModelPassFilter::AlphaBlendOnly, &fullStats, false),
                              "submitPlacedModelPass(ProductionD3D11Submitter additive full-fog over fog bg)");
                BR_REQUIRE(fullStats.batchesSubmitted == 1u && fullStats.batchesSubmittedAdditive == 1u);
                BR_EXPECT_RGB(harness.readback().pixel(128u, 128u), solidPolicyFogRgb, 2,
                              "PlacedModel holo_add at full boundary fog must not double-brighten fogged bg");
            }
        }
    }
}

void testAdditiveFogAttenuationWarp(WarpHarness& harness) {
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const pp::FogParams noFog{};

    auto expectedAdditiveFoggedRgb = [](const Rgb8& bg,
                                        const Rgb8& src,
                                        float opacity) noexcept -> Rgb8 {
        const float atten = 1.f - std::clamp(opacity, 0.f, 1.f);
        Rgb8 out{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const float sum = static_cast<float>(bg[c]) + static_cast<float>(src[c]) * atten;
            out[c] = static_cast<std::uint8_t>(std::lround(std::clamp(sum, 0.f, 255.f)));
        }
        return out;
    };

    // 1. Legacy PSMain (boundaryFog == nullptr) with batch.fog.enabled = true:
    //    additive attenuates toward black (no fog-color bleed on black or lit texels), while
    //    BlendMode::Standard still fogs toward fog.color.
    {
        const pp::Point eye{0.f, 0.f, 0.f};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const Rgb8 bgRgb{40u, 50u, 60u};
        const Rgb8 litRgb{200u, 80u, 0u};
        const Rgb8 blackRgb{0u, 0u, 0u};
        const pp::FogParams legacyFog{true, 100.f, 200.f, kPolicyFogColor};
        const Rgb8 solidPolicyFogRgb = expectedFoggedRgb(litRgb, kPolicyFogColor, 1.f);

        const pp::DrawBatch bgQuad =
            makeCameraFacingQuad(eye, cam, 250.f, 300.f, 300.f, bgRgb, noFog);
        const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

        auto makeLegacyBlendQuad = [&](float depth, const Rgb8& rgb) {
            pp::DrawBatch q = makeCameraFacingQuad(eye, cam, depth, depth * 0.8f, depth * 0.8f, rgb, legacyFog);
            q.state.alpha = pp::AlphaMode::AlphaBlend;
            q.state.depth = pp::DepthMode::ReadOnly;
            q.state.vertexColor = pp::VertexColorMode::ModulateRgba;
            return q;
        };

        // 1a. Before fogStart (z = 50 -> f = 0): full additive (240, 130, 60).
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain additive bg (z=50)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(50.f, litRgb),
                                     pp::d3d11::BlendMode::Additive),
                      "PSMain additive lit z=50");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), (Rgb8{240u, 130u, 60u}), 2,
                      "PSMain additive before fogStart adds full source RGB");

        // 1b. Mid-fog (z = 150 -> f = 0.5): lit adds half (100,40,0) -> (140,90,60); black adds 0.
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain additive bg (z=150 lit)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(150.f, litRgb),
                                     pp::d3d11::BlendMode::Additive),
                      "PSMain additive lit z=150");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), (Rgb8{140u, 90u, 60u}), 3,
                      "PSMain additive at 50% fog attenuates toward black with zero fog-color bleed");

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain additive bg (z=150 black)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(150.f, blackRgb),
                                     pp::d3d11::BlendMode::Additive),
                      "PSMain additive black z=150");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), bgRgb, 1,
                      "PSMain black additive quad at 50% fog adds zero (no fog rectangle)");

        // 1c. Full fog (z = 220 >= fogEnd 200 -> f = 1.0): lit and black both add 0;
        //     Standard blend still fogs toward kPolicyFogColor.
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain additive bg (z=220 lit)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(220.f, litRgb),
                                     pp::d3d11::BlendMode::Additive),
                      "PSMain additive lit z=220");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), bgRgb, 1,
                      "PSMain additive at full fog attenuates completely to black");

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain additive bg (z=220 black)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(220.f, blackRgb),
                                     pp::d3d11::BlendMode::Additive),
                      "PSMain additive black z=220");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), bgRgb, 1,
                      "PSMain black additive quad at full fog adds zero");

        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, bgQuad), "PSMain standard bg (z=220)");
        BR_REQUIRE_HR(harness.submit(target, makeLegacyBlendQuad(220.f, litRgb),
                                     pp::d3d11::BlendMode::Standard),
                      "PSMain standard lit z=220");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), solidPolicyFogRgb, 2,
                      "PSMain Standard AlphaBlend preserves ordinary fog toward fog.color");
    }

    // 2. Boundary distance fog (PSBoundaryScene via ProductionD3D11Submitter) with mandatory fog
    //    override (batch.fog.enabled = false), AlphaTestAndBlend + Additive, full-fog no-ghost,
    //    and farClip clipping.
    {
        const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
        const pp::Point eye{0.f, 0.f, 0.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(camXZ);
        BR_REQUIRE(view.fog.start == 200.f && view.fog.end == 360.f && view.farClip == 440.f);

        pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
        prodTarget.boundaryFog = &policy;
        prodTarget.cameraXZ = camXZ;
        prodTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        pp::d3d11::ProductionD3D11Submitter prodSubmitter;
        BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(additive fog)");

        constexpr std::array<float, 4> kDarkClear{51.f / 255.f, 64.f / 255.f, 77.f / 255.f, 1.f};
        constexpr Rgb8 kDarkClearRgb{51u, 64u, 77u};
        const Rgb8 addRgb{160u, 60u, 20u};
        const Rgb8 blackRgb{0u, 0u, 0u};
        const Rgb8 solidPolicyFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);

        auto makeBoundaryAdditiveQuad = [&](float depth, const Rgb8& rgb) {
            pp::DrawBatch q = makeCameraFacingQuad(eye, cam, depth, depth * 0.6f, depth * 0.6f, rgb, noFog);
            q.state.alpha = pp::AlphaMode::AlphaBlend;
            q.state.depth = pp::DepthMode::ReadOnly;
            q.state.vertexColor = pp::VertexColorMode::ModulateRgba;
            return q;
        };

        // 2a. Near (z = 100 -> f = 0): full additive (211, 124, 97).
        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(100.f, addRgb),
                                                harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive z=100");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), (Rgb8{211u, 124u, 97u}), 2,
                      "PSBoundaryScene additive before fogStart adds full source RGB");

        // 2b. Mid-fog (z = 280 -> f = 0.5): mandatory fog override active, attenuates to (131, 94, 87).
        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(280.f, addRgb),
                                                harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive z=280");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), (Rgb8{131u, 94u, 87u}), 3,
                      "PSBoundaryScene additive at 50% fog attenuates source toward black");

        // 2c. Full boundary fog (z = 400, fogEnd 360 <= 400 < farClip 440 -> f = 1.0):
        //     attenuates to black over both dark clear and solid fogged opaque geometry.
        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(400.f, addRgb),
                                                harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive z=400 dark");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kDarkClearRgb, 1,
                      "PSBoundaryScene additive at full boundary fog attenuates to black");

        const pp::DrawBatch farFoggedBg =
            makeCameraFacingQuad(eye, cam, 420.f, 500.f, 500.f, kGeomRgb, noFog);
        harness.clear();
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, farFoggedBg, harness.whiteSrv()),
                      "PSBoundaryScene farFoggedBg");
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(400.f, addRgb),
                                                harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive z=400 over fogged bg");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), solidPolicyFogRgb, 2,
                      "PSBoundaryScene additive at full boundary fog must not double-brighten fogged bg");

        // 2d. Black additive quad at z = 280 and z = 400 leaves dark background untouched.
        for (float d : std::array<float, 2>{{280.f, 400.f}}) {
            harness.clear(kDarkClear);
            BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(d, blackRgb),
                                                    harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                          "PSBoundaryScene black additive");
            BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kDarkClearRgb, 1,
                          "PSBoundaryScene black additive quad must add zero at d=" + std::to_string(d));
        }

        // 2e. Past farClip (z = 460 > 440): GPU-clipped cleanly.
        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeBoundaryAdditiveQuad(460.f, addRgb),
                                                harness.whiteSrv(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive past farClip");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kDarkClearRgb, 1,
                      "PSBoundaryScene additive past farClip must remain clipped");

        // 2f. AlphaTestAndBlend + Additive under boundary fog: left clipped, right attenuated.
        const ComRef<ID3D11ShaderResourceView> splitSrv =
            createSplitRgba4x4Srv(harness.device(), Rgba8{180u, 60u, 0u, 64u}, Rgba8{180u, 60u, 0u, 200u});
        auto makeSplitBoundaryAdditive = [&](float depth) {
            pp::DrawBatch q = makeCameraFacingQuad(
                eye, cam, depth, depth * 0.8f, depth * 0.8f, Rgb8{255u, 255u, 255u}, noFog);
            q.state.alpha = pp::AlphaMode::AlphaTestAndBlend;
            q.state.alphaReference = 128.5f / 255.f;
            q.state.depth = pp::DepthMode::ReadOnly;
            q.state.vertexColor = pp::VertexColorMode::Ignore;
            return q;
        };

        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeSplitBoundaryAdditive(280.f),
                                                splitSrv.get(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene AlphaTestAndBlend additive z=280");
        const FrameReadback splitMid = harness.readback();
        BR_EXPECT_RGB(splitMid.pixel(80u, cy), kDarkClearRgb, 1,
                      "AlphaTestAndBlend additive left half remains clipped under boundary fog");
        BR_EXPECT_RGB(splitMid.pixel(176u, cy), (Rgb8{141u, 94u, 77u}), 3,
                      "AlphaTestAndBlend additive right half attenuates toward black at 50% boundary fog");

        harness.clear(kDarkClear);
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, makeSplitBoundaryAdditive(400.f),
                                                splitSrv.get(), pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene AlphaTestAndBlend additive z=400");
        const FrameReadback splitFull = harness.readback();
        BR_EXPECT_RGB(splitFull.pixel(80u, cy), kDarkClearRgb, 1,
                      "AlphaTestAndBlend additive left half clipped at full boundary fog");
        BR_EXPECT_RGB(splitFull.pixel(176u, cy), kDarkClearRgb, 1,
                      "AlphaTestAndBlend additive right half attenuates to black at full boundary fog");
    }

    // 3. Boundary wall opacity (PSBoundaryScene crossing +X wall at x = 500 with distanceFog == 0):
    //    lit additive attenuates monotonically from full interior contribution to 0 at/outside wall,
    //    and black additive remains invisible across the entire wall ramp.
    {
        const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
        const pp::Point eye{395.f, 0.f, -130.f};
        const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
        BR_REQUIRE(policy.evaluateViewFog(camXZ).blendFactor == 1.f);

        const float depth = 130.f;
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        constexpr std::array<float, 4> kWallBg{30.f / 255.f, 40.f / 255.f, 50.f / 255.f, 1.f};
        constexpr Rgb8 kWallBgRgb{30u, 40u, 50u};
        constexpr Rgb8 kWallAddRgb{180u, 90u, 0u};

        pp::DrawBatch wallAddQuad = makeCameraFacingQuad(
            eye, cam, depth, depth * 1.1f, depth * 1.1f, kWallAddRgb, noFog);
        wallAddQuad.state.alpha = pp::AlphaMode::AlphaBlend;
        wallAddQuad.state.depth = pp::DepthMode::ReadOnly;
        wallAddQuad.state.vertexColor = pp::VertexColorMode::ModulateRgba;

        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = camXZ;

        harness.clear(kWallBg);
        BR_REQUIRE_HR(harness.submit(target, wallAddQuad, pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene additive +X wall quad");
        const FrameReadback wallFrame = harness.readback();

        std::uint8_t prevRed = 255u;
        bool sawInterior = false;
        bool sawMidRamp = false;
        bool sawExterior = false;
        for (std::uint32_t px = 16u; px <= 248u; px += 2u) {
            const pp::Point wp = pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, px, cy);
            const float expectedOpacity = policy.evaluateCombinedFogOpacity(camXZ, depth, {wp.x, wp.z});
            const Rgb8 expected = expectedAdditiveFoggedRgb(kWallBgRgb, kWallAddRgb, expectedOpacity);
            const Rgba8 actual = wallFrame.pixel(px, cy);

            const int tol = (expectedOpacity == 0.f || expectedOpacity == 1.f) ? 2 : 4;
            BR_EXPECT_RGB(actual, expected, tol,
                          "Additive +X wall px=" + std::to_string(px) +
                              " x=" + std::to_string(wp.x));
            BR_REQUIRE(std::abs(static_cast<int>(actual[2]) - static_cast<int>(kWallBgRgb[2])) <= 1);
            if (px > 16u) {
                BR_REQUIRE(static_cast<int>(actual[0]) <= static_cast<int>(prevRed) + 1);
            }
            prevRed = actual[0];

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

        pp::DrawBatch blackWallQuad = makeCameraFacingQuad(
            eye, cam, depth, depth * 1.1f, depth * 1.1f, Rgb8{0u, 0u, 0u}, noFog);
        blackWallQuad.state.alpha = pp::AlphaMode::AlphaBlend;
        blackWallQuad.state.depth = pp::DepthMode::ReadOnly;
        blackWallQuad.state.vertexColor = pp::VertexColorMode::ModulateRgba;

        harness.clear(kWallBg);
        BR_REQUIRE_HR(harness.submit(target, blackWallQuad, pp::d3d11::BlendMode::Additive),
                      "PSBoundaryScene black additive +X wall quad");
        const FrameReadback blackWallFrame = harness.readback();
        for (std::uint32_t px = 16u; px <= 248u; px += 4u) {
            BR_EXPECT_RGB(blackWallFrame.pixel(px, cy), kWallBgRgb, 1,
                          "Black additive +X wall px=" + std::to_string(px));
        }
    }

    // 4. Tight-clip horizon transition (perceptualHorizonBlend > 0 under clamped stock day
    //    {15.625, 79.1875, 79.1875}): additive bypasses perceptualHorizonBlend and attenuates
    //    cleanly to black by farClip, while ordinary opaque rendering preserves parked stock fog.
    {
        const pp::BoundaryFogPolicy policy = makeClampedStockTransitionPolicy(
            pp::BoundaryFogRange{15.625f, 125.f, 79.1875f}, kStockDayFogColor);
        const pp::BoundaryPoint2D boundaryCam{0.f, -1000.f};
        const pp::Point eye{boundaryCam.x, 0.f, boundaryCam.y};
        const pp::BoundaryViewFogResult view = policy.evaluateViewFog(boundaryCam);
        BR_REQUIRE(view.blendFactor == 0.f);
        BR_REQUIRE(view.fog.start == 15.625f && view.fog.end == 79.1875f && view.farClip == 79.1875f);

        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const Rgb8 solidStockDayRgb = expectedFoggedRgb(kGeomRgb, kStockDayFogColor, 1.f);
        constexpr std::array<float, 4> kTightBg{30.f / 255.f, 40.f / 255.f, 50.f / 255.f, 1.f};
        constexpr Rgb8 kTightBgRgb{30u, 40u, 50u};
        constexpr Rgb8 kPureRed{200u, 0u, 0u};

        pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
        target.boundaryFog = &policy;
        target.cameraXZ = boundaryCam;
        target.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        auto makeTightAddQuad = [&](float depth, const Rgb8& rgb) {
            pp::DrawBatch q = makeCameraFacingQuad(eye, cam, depth, depth * 0.5f, depth * 0.5f, rgb, noFog);
            q.state.alpha = pp::AlphaMode::AlphaBlend;
            q.state.depth = pp::DepthMode::ReadOnly;
            q.state.vertexColor = pp::VertexColorMode::ModulateRgba;
            return q;
        };

        // Black additive stays exact background at d=58, d=64 (perceptualHorizonBlend > 0), and d=79.125.
        for (float d : std::array<float, 3>{{58.f, 64.f, 79.125f}}) {
            harness.clear(kTightBg);
            BR_REQUIRE_HR(harness.submit(target, makeTightAddQuad(d, Rgb8{0u, 0u, 0u}),
                                         pp::d3d11::BlendMode::Additive),
                          "tight-clip black additive");
            BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kTightBgRgb, 1,
                          "tight-clip black additive bypasses perceptualHorizonBlend at d=" + std::to_string(d));
        }

        // Pure-red additive attenuates monotonically on R while G and B gain zero stock-day fog tint.
        std::array<std::uint8_t, 3> tightReds{};
        const std::array<float, 3> tightDepths{{58.f, 64.f, 79.125f}};
        for (std::size_t i = 0u; i < tightDepths.size(); ++i) {
            const float d = tightDepths[i];
            harness.clear(kTightBg);
            BR_REQUIRE_HR(harness.submit(target, makeTightAddQuad(d, kPureRed),
                                         pp::d3d11::BlendMode::Additive),
                          "tight-clip red additive");
            const Rgba8 px = harness.readback().pixel(cx, cy);
            tightReds[i] = px[0];
            BR_REQUIRE(std::abs(static_cast<int>(px[1]) - static_cast<int>(kTightBgRgb[1])) <= 1);
            BR_REQUIRE(std::abs(static_cast<int>(px[2]) - static_cast<int>(kTightBgRgb[2])) <= 1);
        }
        BR_REQUIRE(tightReds[0] < 230u && tightReds[0] > tightReds[1] && tightReds[1] > kTightBgRgb[0]);
        BR_REQUIRE(std::abs(static_cast<int>(tightReds[2]) - static_cast<int>(kTightBgRgb[0])) <= 1);

        // Full tight-clip fog over boundary sky: additive adds zero (no ghost over solid stock fog sky).
        harness.clear();
        BR_REQUIRE_HR(harness.drawBoundarySky(target, kSkyZenithColor), "tight-clip sky for additive");
        BR_REQUIRE_HR(harness.submit(target, makeTightAddQuad(79.125f, kPureRed),
                                     pp::d3d11::BlendMode::Additive),
                      "tight-clip red additive over sky at full fog");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), solidStockDayRgb, 2,
                      "tight-clip additive at full fog leaves boundary sky untouched");

        // Ordinary opaque rendering at d = 79.125 still matches solid stock day fog.
        const pp::DrawBatch opaqueAtClip = makeCameraFacingQuad(
            eye, cam, 79.125f, 40.f, 40.f, kGeomRgb, noFog);
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, opaqueAtClip), "tight-clip ordinary opaque control");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), solidStockDayRgb, 2,
                      "tight-clip ordinary opaque quad preserves parked stock day fog");
    }
}

void testWaterModelDepthOcclusionWithTerrainDepthSnapshotWarp(WarpHarness& harness) {
    // Regression test for water vs wading-model depth ordering (PreyZoneCapture pass order):
    // When waterDepthSnapshotTex captures opaque terrain depth BEFORE OpaqueAndAlphaTest models
    // (honoring D3D11Renderer::submitWaterBatch's opaque-terrain depth SRV contract), opaque water
    // cleanly occludes submerged model pixels right up to the exact Z-intersection waterline (even
    // 1 px below the waterline, inside evaluateWaterShorelineAlpha's 1.90 px shore radius) and
    // writes water depth so subsequent AlphaBlendOnly models behind the water surface are also
    // occluded. Conversely, copying depth AFTER opaque models causes evaluateWaterShorelineAlpha
    // to mistake the emergent model for a terrain shoreline bank, clipping water Pass 1 (no depth
    // write) and leaking both the submerged opaque model and subsequent AlphaBlendOnly models.
    const std::uint32_t cx = kWidth / 2u;
    const pp::Point eye{0.f, 20.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
    const pp::FogParams noFog{};

    constexpr Rgb8 kBedRgb{90u, 70u, 50u};
    constexpr Rgb8 kModelRgb{230u, 50u, 40u};
    constexpr Rgb8 kWaterRgb{30u, 110u, 220u};
    constexpr Rgb8 kAlphaRgb{40u, 235u, 50u};
    constexpr std::uint8_t kAlphaByte = 192u;
    constexpr float kFadeDepth = 2.0f;

    // Horizontal lakebed at y = -12 and water plane at y = 0.
    // Vertical wading opaque model at z = 100 (waterline projects to py = 153.1):
    //   py = 152 (z_water = 104.49 > 100.0): emergent model above water
    //   py = 153 (z_water = 100.39 > 100.0): emergent model immediately above waterline
    //   py = 154 (z_water =  96.60 < 100.0): submerged model 1 px below waterline
    //   py = 155 (z_water =  93.09 < 100.0): submerged model 2 px below waterline
    //   py = 160 (z_water =  78.77 < 100.0): deep submerged model 7 px below waterline
    const pp::DrawBatch lakebedBatch = makeWorldQuadBatch(
        std::array<pp::Point, 4>{{
            {-120.f, -12.f, 25.f},
            {120.f, -12.f, 25.f},
            {120.f, -12.f, 250.f},
            {-120.f, -12.f, 250.f},
        }},
        kBedRgb,
        cam.viewProjection,
        noFog);

    const pp::DrawBatch waterBatch = makeWorldQuadBatch(
        std::array<pp::Point, 4>{{
            {-120.f, 0.f, 25.f},
            {120.f, 0.f, 25.f},
            {120.f, 0.f, 250.f},
            {-120.f, 0.f, 250.f},
        }},
        kWaterRgb,
        cam.viewProjection,
        noFog);

    const pp::DrawBatch wadingOpaqueModel = makeWorldQuadBatch(
        std::array<pp::Point, 4>{{
            {-12.f, -8.f, 100.f},
            {12.f, -8.f, 100.f},
            {12.f, 12.f, 100.f},
            {-12.f, 12.f, 100.f},
        }},
        kModelRgb,
        cam.viewProjection,
        noFog);

    // AlphaBlendOnly quad at z = 98.5 (strictly behind water z = 96.60 at py = 154, strictly
    // in front of wadingOpaqueModel z = 100.0 at py = 152 and py = 154).
    pp::DrawBatch wadingAlphaModel = makeWorldQuadBatch(
        std::array<pp::Point, 4>{{
            {-10.f, -6.f, 98.5f},
            {10.f, -6.f, 98.5f},
            {10.f, 10.f, 98.5f},
            {-10.f, 10.f, 98.5f},
        }},
        kAlphaRgb,
        cam.viewProjection,
        noFog);
    wadingAlphaModel.state.alpha = pp::AlphaMode::AlphaBlend;
    wadingAlphaModel.state.depth = pp::DepthMode::ReadOnly;
    wadingAlphaModel.state.vertexColor = pp::VertexColorMode::ModulateRgba;
    for (pp::SceneVertex& v : wadingAlphaModel.vertices) {
        v.alpha = kAlphaByte;
    }

    // Expected SrcAlpha/InvSrcAlpha blend of kAlphaRgb(alpha=192) over kModelRgb at emergent py=152.
    Rgb8 expectedEmergentAlphaBlend{};
    {
        const float a = static_cast<float>(kAlphaByte) / 255.f;
        for (std::size_t c = 0u; c < 3u; ++c) {
            const float blended =
                static_cast<float>(kAlphaRgb[c]) * a + static_cast<float>(kModelRgb[c]) * (1.f - a);
            expectedEmergentAlphaBlend[c] =
                static_cast<std::uint8_t>(std::lround(std::clamp(blended, 0.f, 255.f)));
        }
    }

    // Caller-owned R32_TYPELESS depth snapshot texture + R32_FLOAT SRV (matching zone_capture.cpp).
    D3D11_TEXTURE2D_DESC snapDesc{};
    snapDesc.Width = kWidth;
    snapDesc.Height = kHeight;
    snapDesc.MipLevels = 1u;
    snapDesc.ArraySize = 1u;
    snapDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    snapDesc.SampleDesc.Count = 1u;
    snapDesc.Usage = D3D11_USAGE_DEFAULT;
    snapDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

    ComRef<ID3D11Texture2D> depthSnapshotTex;
    BR_REQUIRE_HR(harness.device()->CreateTexture2D(&snapDesc, nullptr, depthSnapshotTex.put()),
                  "CreateTexture2D(waterModelOcclusionDepthSnapshot)");

    D3D11_SHADER_RESOURCE_VIEW_DESC snapSrvDesc{};
    snapSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    snapSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    snapSrvDesc.Texture2D.MostDetailedMip = 0u;
    snapSrvDesc.Texture2D.MipLevels = 1u;

    ComRef<ID3D11ShaderResourceView> depthSnapshotSrv;
    BR_REQUIRE_HR(harness.device()->CreateShaderResourceView(
                      depthSnapshotTex.get(), &snapSrvDesc, depthSnapshotSrv.put()),
                  "CreateShaderResourceView(waterModelOcclusionDepthSnapshot)");

    const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();

    // Capture reference depths for the model at z = 100 and unobstructed water at py = 154.
    harness.clear();
    BR_REQUIRE_HR(harness.submit(baseTarget, lakebedBatch), "water occlusion ref lakebed");
    BR_REQUIRE_HR(harness.submit(baseTarget, wadingOpaqueModel), "water occlusion ref model");
    const FrameReadback refModelFrame = harness.readback();
    BR_REQUIRE(refModelFrame.hasDepth);
    const float refModelDepth153 = refModelFrame.depthAt(cx, 153u);
    const float refModelDepth154 = refModelFrame.depthAt(cx, 154u);

    harness.clear();
    BR_REQUIRE_HR(harness.submit(baseTarget, lakebedBatch), "water occlusion ref water lakebed");
    harness.context()->CopyResource(depthSnapshotTex.get(), harness.depthTex());
    BR_REQUIRE_HR(harness.renderer().submitWaterBatch(
                      baseTarget, waterBatch, harness.whiteSrv(), depthSnapshotSrv.get(), kFadeDepth),
                  "water occlusion ref water");
    const FrameReadback refWaterFrame = harness.readback();
    BR_REQUIRE(refWaterFrame.hasDepth);
    const float refWaterDepth154 = refWaterFrame.depthAt(cx, 154u);
    BR_REQUIRE(refWaterDepth154 < refModelDepth154 - 1e-4f);

    // 1. Fixed terrain-only depth snapshot (opaque terrain -> snapshot -> opaque model -> water -> alpha model):
    //    water cleanly occludes submerged model pixels at py=154/155/160 (both color and depth)
    //    and blocks submerged AlphaBlendOnly pixels behind water while preserving emergent pixels.
    {
        harness.clear();
        BR_REQUIRE_HR(harness.submit(baseTarget, lakebedBatch), "fixed pass lakebed");
        harness.context()->CopyResource(depthSnapshotTex.get(), harness.depthTex());
        BR_REQUIRE_HR(harness.submit(baseTarget, wadingOpaqueModel), "fixed pass opaque model");
        BR_REQUIRE_HR(harness.renderer().submitWaterBatch(
                          baseTarget, waterBatch, harness.whiteSrv(), depthSnapshotSrv.get(), kFadeDepth),
                      "fixed pass water");

        const FrameReadback postWater = harness.readback();
        BR_EXPECT_RGB(postWater.pixel(cx, 152u), kModelRgb, 2,
                      "fixed pass emergent model py=152 remains visible above water");
        BR_EXPECT_RGB(postWater.pixel(cx, 153u), kModelRgb, 2,
                      "fixed pass emergent model py=153 immediately above waterline remains visible");
        BR_EXPECT_RGB(postWater.pixel(cx, 154u), kWaterRgb, 2,
                      "fixed pass submerged model py=154 (1 px below waterline) is fully occluded by opaque water");
        BR_EXPECT_RGB(postWater.pixel(cx, 155u), kWaterRgb, 2,
                      "fixed pass submerged model py=155 (2 px below waterline) is fully occluded by opaque water");
        BR_EXPECT_RGB(postWater.pixel(cx, 160u), kWaterRgb, 2,
                      "fixed pass deep submerged model py=160 is fully occluded by opaque water");
        if (postWater.hasDepth) {
            BR_REQUIRE(std::abs(postWater.depthAt(cx, 153u) - refModelDepth153) <= 1e-5f);
            BR_REQUIRE(std::abs(postWater.depthAt(cx, 154u) - refWaterDepth154) <= 1e-5f);
            BR_REQUIRE(postWater.depthAt(cx, 154u) < refModelDepth154 - 1e-4f);
        }

        BR_REQUIRE_HR(harness.submit(baseTarget, wadingAlphaModel), "fixed pass alpha model");
        const FrameReadback postAlpha = harness.readback();
        BR_EXPECT_RGB(postAlpha.pixel(cx, 152u), expectedEmergentAlphaBlend, 3,
                      "fixed pass emergent AlphaBlendOnly py=152 blends cleanly over model above water");
        BR_EXPECT_RGB(postAlpha.pixel(cx, 154u), kWaterRgb, 2,
                      "fixed pass submerged AlphaBlendOnly py=154 is occluded by water depth");
        if (postAlpha.hasDepth) {
            BR_REQUIRE(std::abs(postAlpha.depthAt(cx, 154u) - refWaterDepth154) <= 1e-5f);
        }
    }

    // 2. Non-vacuous contrast control (buggy post-model depth snapshot):
    //    copying depthTex AFTER opaque model causes evaluateWaterShorelineAlpha to treat py=153 as
    //    a shoreline bank, clipping water Pass 1 at py=154 (leaving model depth + leaking both the
    //    submerged opaque model and the subsequent AlphaBlendOnly quad through the water).
    {
        harness.clear();
        BR_REQUIRE_HR(harness.submit(baseTarget, lakebedBatch), "buggy control lakebed");
        BR_REQUIRE_HR(harness.submit(baseTarget, wadingOpaqueModel), "buggy control opaque model");
        harness.context()->CopyResource(depthSnapshotTex.get(), harness.depthTex());
        BR_REQUIRE_HR(harness.renderer().submitWaterBatch(
                          baseTarget, waterBatch, harness.whiteSrv(), depthSnapshotSrv.get(), kFadeDepth),
                      "buggy control water");

        const FrameReadback postWaterBuggy = harness.readback();
        const Rgba8 leakySubmerged = postWaterBuggy.pixel(cx, 154u);
        BR_REQUIRE(static_cast<int>(leakySubmerged[0]) >= static_cast<int>(kWaterRgb[0]) + 40);
        if (postWaterBuggy.hasDepth) {
            BR_REQUIRE(std::abs(postWaterBuggy.depthAt(cx, 154u) - refModelDepth154) <= 1e-5f);
        }

        BR_REQUIRE_HR(harness.submit(baseTarget, wadingAlphaModel), "buggy control alpha model");
        const FrameReadback postAlphaBuggy = harness.readback();
        const Rgba8 leakyAlpha = postAlphaBuggy.pixel(cx, 154u);
        BR_REQUIRE(static_cast<int>(leakyAlpha[1]) >= static_cast<int>(leakySubmerged[1]) + 50);
    }

    // 3. ProductionD3D11Submitter + mandatory clamped boundary fog (PSBoundaryWaterScene):
    //    same terrain-only snapshot order occludes submerged opaque and AlphaBlendOnly pixels at py=154.
    {
        const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
        pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
        prodTarget.boundaryFog = &policy;
        prodTarget.cameraXZ = pp::BoundaryPoint2D{eye.x, eye.z};
        prodTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        pp::d3d11::ProductionD3D11Submitter prodSubmitter;
        BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(water model depth occlusion)");

        harness.clear();
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, lakebedBatch, harness.whiteSrv()),
                      "prod fixed pass lakebed");
        harness.context()->CopyResource(depthSnapshotTex.get(), harness.depthTex());
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, wadingOpaqueModel, harness.whiteSrv()),
                      "prod fixed pass opaque model");
        BR_REQUIRE_HR(prodSubmitter.submitWaterBatch(
                          prodTarget, waterBatch, harness.whiteSrv(), depthSnapshotSrv.get(), kFadeDepth),
                      "prod fixed pass water");

        const FrameReadback prodPostWater = harness.readback();
        BR_EXPECT_RGB(prodPostWater.pixel(cx, 153u), kModelRgb, 2,
                      "prod fixed pass emergent model py=153 remains visible above water");
        BR_EXPECT_RGB(prodPostWater.pixel(cx, 154u), kWaterRgb, 2,
                      "prod fixed pass submerged opaque model py=154 is fully occluded by water");
        if (prodPostWater.hasDepth) {
            BR_REQUIRE(std::abs(prodPostWater.depthAt(cx, 153u) - refModelDepth153) <= 1e-5f);
            BR_REQUIRE(std::abs(prodPostWater.depthAt(cx, 154u) - refWaterDepth154) <= 1e-5f);
        }

        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, wadingAlphaModel, harness.whiteSrv()),
                      "prod fixed pass alpha model");
        const FrameReadback prodPostAlpha = harness.readback();
        BR_EXPECT_RGB(prodPostAlpha.pixel(cx, 152u), expectedEmergentAlphaBlend, 3,
                      "prod fixed pass emergent AlphaBlendOnly py=152 blends cleanly over model");
        BR_EXPECT_RGB(prodPostAlpha.pixel(cx, 153u), expectedEmergentAlphaBlend, 3,
                      "prod fixed pass emergent AlphaBlendOnly py=153 blends cleanly over model");
        BR_EXPECT_RGB(prodPostAlpha.pixel(cx, 154u), kWaterRgb, 2,
                      "prod fixed pass submerged AlphaBlendOnly py=154 is occluded by water depth");
        if (prodPostAlpha.hasDepth) {
            BR_REQUIRE(std::abs(prodPostAlpha.depthAt(cx, 154u) - refWaterDepth154) <= 1e-5f);
        }
    }
}

void testPlacedModelAlphaSortingFreeFlyTreesAndWaterWarp(WarpHarness& harness) {
    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const pp::FogParams noFog{};

    auto blendOverRgb = [](const Rgb8& src, std::uint8_t srcAlpha, const Rgb8& dst) noexcept -> Rgb8 {
        const float a = static_cast<float>(srcAlpha) / 255.f;
        Rgb8 out{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const float blended =
                static_cast<float>(src[c]) * a + static_cast<float>(dst[c]) * (1.f - a);
            out[c] = static_cast<std::uint8_t>(std::lround(std::clamp(blended, 0.f, 255.f)));
        }
        return out;
    };

    auto makeTwoQuadTransparentBatch = [&](pp::BatchSourceKind source,
                                           float zFirst,
                                           const Rgb8& rgbFirst,
                                           float zSecond,
                                           const Rgb8& rgbSecond,
                                           float halfX,
                                           float minY,
                                           float maxY,
                                           std::uint8_t alphaByte,
                                           const pp::Matrix& viewProjection) {
        pp::DrawBatch batch{};
        batch.source = source;
        batch.texture = pp::TextureRef{1u, true, "synthetic_model_alpha"};
        batch.world = pp::identityMatrix();
        batch.viewProjection = viewProjection;
        batch.fog = noFog;

        batch.state.addressU = pp::AddressMode::Clamp;
        batch.state.addressV = pp::AddressMode::Clamp;
        batch.state.filter = pp::FilterMode::Point;
        batch.state.alpha = pp::AlphaMode::AlphaBlend;
        batch.state.depth = pp::DepthMode::ReadOnly;
        batch.state.cull = pp::CullMode::None;
        batch.state.frontCounterClockwise = false;
        batch.state.colorOrder = pp::ColorChannelOrder::Rgb;
        batch.state.vertexColor = pp::VertexColorMode::ModulateRgba;

        auto appendQuad = [&](float z, const Rgb8& rgb) {
            const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
            const std::array<pp::Point, 4> corners{{
                {-halfX, minY, z},
                {+halfX, minY, z},
                {+halfX, maxY, z},
                {-halfX, maxY, z},
            }};
            const std::array<std::array<float, 2>, 4> uvs{{
                {0.f, 1.f},
                {1.f, 1.f},
                {1.f, 0.f},
                {0.f, 0.f},
            }};
            for (std::size_t i = 0u; i < 4u; ++i) {
                pp::SceneVertex v{};
                v.position = corners[i];
                v.u = uvs[i][0];
                v.v = uvs[i][1];
                v.color = rgb;
                v.alpha = alphaByte;
                batch.vertices.push_back(v);
            }
            batch.indices.push_back(base + 0u);
            batch.indices.push_back(base + 1u);
            batch.indices.push_back(base + 2u);
            batch.indices.push_back(base + 0u);
            batch.indices.push_back(base + 2u);
            batch.indices.push_back(base + 3u);
        };

        appendQuad(zFirst, rgbFirst);
        appendQuad(zSecond, rgbSecond);
        return batch;
    };

    // 1. Free-fly 180-degree orbit + non-identity world rotation on a single multi-triangle
    //    BatchSourceKind::Model (AlphaBlend + ReadOnly) with fixed front-to-back file index order.
    {
        constexpr std::array<float, 4> kBgClear{40.f / 255.f, 40.f / 255.f, 40.f / 255.f, 1.f};
        constexpr Rgb8 kBgRgb{40u, 40u, 40u};
        constexpr Rgb8 kRedRgb{220u, 30u, 30u};
        constexpr Rgb8 kBlueRgb{30u, 60u, 230u};
        constexpr std::uint8_t kAlphaByte = 192u;

        const Rgb8 expectedAOverB =
            blendOverRgb(kRedRgb, kAlphaByte, blendOverRgb(kBlueRgb, kAlphaByte, kBgRgb));
        const Rgb8 expectedBOverA =
            blendOverRgb(kBlueRgb, kAlphaByte, blendOverRgb(kRedRgb, kAlphaByte, kBgRgb));

        const pp::CameraMatrices camFront =
            makeTestCamera(pp::Point{0.f, 0.f, 80.f}, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::CameraMatrices camRear =
            makeTestCamera(pp::Point{4.f, 6.f, 124.f}, pp::Point{-4.f, -6.f, -22.f}, 1.f, 1000.f);

        pp::DrawBatch modelBatch = makeTwoQuadTransparentBatch(
            pp::BatchSourceKind::Model,
            100.f, kRedRgb,
            104.f, kBlueRgb,
            12.f, -12.f, 12.f,
            kAlphaByte,
            camFront.viewProjection);
        const std::vector<std::uint32_t> originalIndices = modelBatch.indices;
        const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();

        // 1a. Front view: static index order [A(z=100), B(z=104)] is front-to-back;
        //     BatchSourceKind::Model must sort back-to-front to [B, A] -> A over B.
        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submit(baseTarget, modelBatch), "alpha model front view");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), expectedAOverB, 3,
                      "BatchSourceKind::Model must sort intra-batch AlphaBlend triangles back-to-front");
        BR_REQUIRE(modelBatch.indices == originalIndices);

        // Non-vacuous unsorted contrast control: BatchSourceKind::Custom preserves raw order [A, B]
        // and reproduces the inverted B-over-A compositing error.
        pp::DrawBatch customControl = modelBatch;
        customControl.source = pp::BatchSourceKind::Custom;
        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submit(baseTarget, customControl), "alpha custom unsorted control");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), expectedBOverA, 3,
                      "Unsorted Custom contrast control must preserve raw index order (inverted blend)");

        // 1b. Free-fly 180-degree opposite pitched/yawed camera pose (same vertices/indices, only
        //     viewProjection updated): B(z=104) is now nearer than A(z=100) -> B over A.
        modelBatch.viewProjection = camRear.viewProjection;
        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submit(baseTarget, modelBatch), "alpha model free-fly rear orbit");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), expectedBOverA, 3,
                      "Free-fly opposite camera orbit must dynamically flip intra-batch sort to B over A");

        // 1c. Non-identity batch.world (180-degree Y rotation about z=102) from front camera:
        //     moves B to world z=100 (near) and A to world z=104 (far) -> B over A.
        modelBatch.viewProjection = camFront.viewProjection;
        modelBatch.world = pp::Matrix{{
            {-1.f, 0.f,  0.f, 0.f},
            { 0.f, 1.f,  0.f, 0.f},
            { 0.f, 0.f, -1.f, 0.f},
            { 0.f, 0.f, 204.f, 1.f},
        }};
        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submit(baseTarget, modelBatch), "alpha model rotated world matrix");
        BR_EXPECT_RGB(harness.readback().pixel(cx, cy), expectedBOverA, 3,
                      "Non-identity world matrix rotation must sort via world * viewProjection");
    }

    // 2. AlphaTestAndBlend + DepthMode::ReadWrite self-occlusion protection + alpha-test clip:
    //    without back-to-front sorting, front quad A writes depth at z=100 and Z-culls rear quad B
    //    behind A's semi-transparent right half; sorted Model draws B then A and keeps clip on left.
    {
        constexpr std::array<float, 4> kBgClear{40.f / 255.f, 40.f / 255.f, 40.f / 255.f, 1.f};
        constexpr Rgb8 kBgRgb{40u, 40u, 40u};
        constexpr Rgb8 kRedRgb{220u, 30u, 30u};
        constexpr Rgb8 kBlueRgb{30u, 60u, 230u};
        constexpr std::uint8_t kPassAlpha = 192u;

        const Rgb8 expectedAOverB =
            blendOverRgb(kRedRgb, kPassAlpha, blendOverRgb(kBlueRgb, kPassAlpha, kBgRgb));
        const Rgb8 expectedAOnlyOverBg = blendOverRgb(kRedRgb, kPassAlpha, kBgRgb);

        const ComRef<ID3D11ShaderResourceView> splitAlphaSrv = createSplitRgba4x4Srv(
            harness.device(), Rgba8{255u, 255u, 255u, 64u}, Rgba8{255u, 255u, 255u, kPassAlpha});
        const pp::CameraMatrices camFront =
            makeTestCamera(pp::Point{0.f, 0.f, 80.f}, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();

        pp::DrawBatch atbModel = makeTwoQuadTransparentBatch(
            pp::BatchSourceKind::Model,
            100.f, kRedRgb,
            104.f, kBlueRgb,
            12.f, -12.f, 12.f,
            255u,
            camFront.viewProjection);
        atbModel.state.alpha = pp::AlphaMode::AlphaTestAndBlend;
        atbModel.state.alphaReference = 128.5f / 255.f;
        atbModel.state.depth = pp::DepthMode::ReadWrite;
        atbModel.state.vertexColor = pp::VertexColorMode::ModulateRgb;

        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submitWithSrv(baseTarget, atbModel, splitAlphaSrv.get()),
                      "AlphaTestAndBlend ReadWrite sorted model");
        const FrameReadback sortedFrame = harness.readback();
        BR_EXPECT_RGB(sortedFrame.pixel(96u, cy), kBgRgb, 1,
                      "AlphaTestAndBlend left half (alpha=64) must remain clipped");
        BR_EXPECT_RGB(sortedFrame.pixel(160u, cy), expectedAOverB, 3,
                      "AlphaTestAndBlend ReadWrite Model must sort back-to-front without Z-culling rear quad");
        if (sortedFrame.hasDepth) {
            BR_REQUIRE(sortedFrame.depthAt(96u, cy) == 1.f);
            BR_REQUIRE(sortedFrame.depthAt(160u, cy) < 1.f);
        }

        // Non-vacuous contrast control: unsorted Custom draws A(z=100) first, writing depth and
        // Z-culling B(z=104) behind A's semi-transparent right half.
        pp::DrawBatch atbCustom = atbModel;
        atbCustom.source = pp::BatchSourceKind::Custom;
        harness.clear(kBgClear);
        BR_REQUIRE_HR(harness.submitWithSrv(baseTarget, atbCustom, splitAlphaSrv.get()),
                      "AlphaTestAndBlend ReadWrite unsorted control");
        BR_EXPECT_RGB(harness.readback().pixel(160u, cy), expectedAOnlyOverBg, 3,
                      "Unsorted ReadWrite contrast control must show Z-cull of rear quad B");
    }

    // 3. Full ProductionD3D11Submitter scene: lakebed -> terrain depth snapshot -> AlphaTest cutout
    //    tree -> submitWaterBatch -> AlphaBlend multi-triangle placed model straddling waterline
    //    and tree, plus submitWaterBatch writable-DSV/SRV aliasing rejection under DepthMode::ReadOnly.
    {
        const pp::Point eye{0.f, 20.f, 0.f};
        const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 1000.f);
        const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);

        constexpr Rgb8 kBedRgb{90u, 70u, 50u};
        constexpr Rgb8 kTreeRgb{35u, 165u, 45u};
        constexpr Rgb8 kWaterRgb{30u, 110u, 220u};
        constexpr Rgb8 kModelFrontRgb{220u, 30u, 30u};
        constexpr Rgb8 kModelBackRgb{235u, 220u, 30u};
        constexpr std::uint8_t kAlphaByte = 192u;
        constexpr float kFadeDepth = 2.0f;

        const Rgb8 expectedSortedOverWater =
            blendOverRgb(kModelFrontRgb, kAlphaByte,
                         blendOverRgb(kModelBackRgb, kAlphaByte, kWaterRgb));

        const pp::DrawBatch lakebedBatch = makeWorldQuadBatch(
            std::array<pp::Point, 4>{{
                {-120.f, -12.f, 25.f},
                {120.f, -12.f, 25.f},
                {120.f, -12.f, 250.f},
                {-120.f, -12.f, 250.f},
            }},
            kBedRgb,
            cam.viewProjection,
            noFog);

        const pp::DrawBatch waterBatch = makeWorldQuadBatch(
            std::array<pp::Point, 4>{{
                {-120.f, 0.f, 25.f},
                {120.f, 0.f, 25.f},
                {120.f, 0.f, 250.f},
                {-120.f, 0.f, 250.f},
            }},
            kWaterRgb,
            cam.viewProjection,
            noFog);

        // AlphaTest cutout tree at z = 90 (left half clipped gap, right half opaque foliage).
        const ComRef<ID3D11ShaderResourceView> treeCutoutSrv = createSplitRgba4x4Srv(
            harness.device(),
            Rgba8{0u, 0u, 0u, 0u},
            Rgba8{kTreeRgb[0], kTreeRgb[1], kTreeRgb[2], 255u});
        pp::DrawBatch cutoutTree = makeWorldQuadBatch(
            std::array<pp::Point, 4>{{
                {-12.f, -4.f, 90.f},
                {12.f, -4.f, 90.f},
                {12.f, 24.f, 90.f},
                {-12.f, 24.f, 90.f},
            }},
            Rgb8{255u, 255u, 255u},
            cam.viewProjection,
            noFog);
        cutoutTree.source = pp::BatchSourceKind::Model;
        cutoutTree.state.alpha = pp::AlphaMode::AlphaTest;
        cutoutTree.state.alphaReference = 128.5f / 255.f;
        cutoutTree.state.depth = pp::DepthMode::ReadWrite;
        cutoutTree.state.vertexColor = pp::VertexColorMode::Ignore;

        // Multi-triangle AlphaBlend placed model straddling waterline (z=98 front, z=102 back,
        // emitted in front-to-back index order).
        const pp::DrawBatch wadingAlphaModel = makeTwoQuadTransparentBatch(
            pp::BatchSourceKind::Model,
            98.f, kModelFrontRgb,
            102.f, kModelBackRgb,
            14.f, -8.f, 16.f,
            kAlphaByte,
            cam.viewProjection);

        D3D11_TEXTURE2D_DESC snapDesc{};
        snapDesc.Width = kWidth;
        snapDesc.Height = kHeight;
        snapDesc.MipLevels = 1u;
        snapDesc.ArraySize = 1u;
        snapDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        snapDesc.SampleDesc.Count = 1u;
        snapDesc.Usage = D3D11_USAGE_DEFAULT;
        snapDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

        ComRef<ID3D11Texture2D> depthSnapshotTex;
        BR_REQUIRE_HR(harness.device()->CreateTexture2D(&snapDesc, nullptr, depthSnapshotTex.put()),
                      "CreateTexture2D(alphaSortTreeWaterDepthSnapshot)");

        D3D11_SHADER_RESOURCE_VIEW_DESC snapSrvDesc{};
        snapSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        snapSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        snapSrvDesc.Texture2D.MostDetailedMip = 0u;
        snapSrvDesc.Texture2D.MipLevels = 1u;

        ComRef<ID3D11ShaderResourceView> depthSnapshotSrv;
        BR_REQUIRE_HR(harness.device()->CreateShaderResourceView(
                          depthSnapshotTex.get(), &snapSrvDesc, depthSnapshotSrv.put()),
                      "CreateShaderResourceView(alphaSortTreeWaterDepthSnapshot)");

        pp::d3d11::ProductionD3D11Submitter prodSubmitter;
        BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(placed model alpha sorting)");

        pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
        prodTarget.boundaryFog = &policy;
        prodTarget.cameraXZ = pp::BoundaryPoint2D{eye.x, eye.z};
        prodTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

        harness.clear();
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, lakebedBatch, harness.whiteSrv()),
                      "prod tree/water/model lakebed");
        harness.context()->CopyResource(depthSnapshotTex.get(), harness.depthTex());
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, cutoutTree, treeCutoutSrv.get()),
                      "prod tree/water/model cutout tree");
        BR_REQUIRE_HR(prodSubmitter.submitWaterBatch(
                          prodTarget, waterBatch, harness.whiteSrv(), depthSnapshotSrv.get(), kFadeDepth),
                      "prod tree/water/model water");
        BR_REQUIRE_HR(prodSubmitter.submitBatch(prodTarget, wadingAlphaModel, harness.whiteSrv()),
                      "prod tree/water/model alpha model");

        const FrameReadback frame = harness.readback();
        // (120, 148): emergent above water, visible through left cutout gap of tree -> sorted A over B over water.
        BR_EXPECT_RGB(frame.pixel(120u, 148u), expectedSortedOverWater, 3,
                      "Emergent AlphaBlend model through cutout tree gap must composite sorted A over B over water");
        // (136, 148): emergent above water, behind opaque right half of cutout tree -> occluded by tree.
        BR_EXPECT_RGB(frame.pixel(136u, 148u), kTreeRgb, 2,
                      "AlphaBlend model behind opaque cutout tree foliage must stay depth-occluded by tree");
        // (120, 158): submerged behind opaque water Pass 1 -> occluded by water depth.
        BR_EXPECT_RGB(frame.pixel(120u, 158u), kWaterRgb, 2,
                      "Submerged AlphaBlend model below waterline must stay depth-occluded by opaque water");

        // 3b. submitWaterBatch D3D11 SRV/DSV aliasing guard under DepthMode::ReadOnly:
        //     aliasing the same texture as a writable DSV (Flags == 0) and sceneDepthSrv must fail
        //     with E_INVALIDARG, while D3D11_DSV_READ_ONLY_DEPTH succeeds.
        D3D11_DEPTH_STENCIL_VIEW_DESC writableDsvDesc{};
        writableDsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        writableDsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        writableDsvDesc.Flags = 0u;
        ComRef<ID3D11DepthStencilView> writableSnapDsv;
        BR_REQUIRE_HR(harness.device()->CreateDepthStencilView(
                          depthSnapshotTex.get(), &writableDsvDesc, writableSnapDsv.put()),
                      "CreateDepthStencilView(writableSnapDsv)");

        D3D11_DEPTH_STENCIL_VIEW_DESC roDsvDesc = writableDsvDesc;
        roDsvDesc.Flags = D3D11_DSV_READ_ONLY_DEPTH;
        ComRef<ID3D11DepthStencilView> readOnlySnapDsv;
        BR_REQUIRE_HR(harness.device()->CreateDepthStencilView(
                          depthSnapshotTex.get(), &roDsvDesc, readOnlySnapDsv.put()),
                      "CreateDepthStencilView(readOnlySnapDsv)");

        pp::DrawBatch readOnlyWater = waterBatch;
        readOnlyWater.state.depth = pp::DepthMode::ReadOnly;

        pp::d3d11::OffscreenPassTarget aliasedWritableTarget = prodTarget;
        aliasedWritableTarget.depthTarget = writableSnapDsv.get();
        BR_REQUIRE(harness.renderer().submitWaterBatch(
                       aliasedWritableTarget, readOnlyWater, harness.whiteSrv(),
                       depthSnapshotSrv.get(), kFadeDepth) == E_INVALIDARG);
        BR_REQUIRE(prodSubmitter.submitWaterBatch(
                       aliasedWritableTarget, readOnlyWater, harness.whiteSrv(),
                       depthSnapshotSrv.get(), kFadeDepth) == E_INVALIDARG);

        pp::d3d11::OffscreenPassTarget aliasedReadOnlyTarget = prodTarget;
        aliasedReadOnlyTarget.depthTarget = readOnlySnapDsv.get();
        BR_REQUIRE_HR(prodSubmitter.submitWaterBatch(
                          aliasedReadOnlyTarget, readOnlyWater, harness.whiteSrv(),
                          depthSnapshotSrv.get(), kFadeDepth),
                      "submitWaterBatch ReadOnly with D3D11_DSV_READ_ONLY_DEPTH aliased SRV");
    }
}

void testPlacedModelVisibilityCacheAndCulledPassWarp(WarpHarness& harness) {
    constexpr std::array<float, 4> kBgClear{40.f / 255.f, 50.f / 255.f, 60.f / 255.f, 1.f};
    constexpr Rgb8 kBgRgb{40u, 50u, 60u};
    constexpr Rgb8 kOpaqueRgb{190u, 90u, 50u};
    constexpr Rgb8 kUnfogRgb{220u, 200u, 40u};
    constexpr Rgb8 kCutoutRgb{40u, 180u, 70u};
    constexpr Rgb8 kAlphaRedRgb{220u, 40u, 40u};
    constexpr Rgb8 kAlphaBlueRgb{40u, 80u, 230u};
    constexpr Rgb8 kHoloRgb{80u, 110u, 180u};
    constexpr std::uint8_t kAlphaByte = 192u;
    const std::uint32_t cy = kHeight / 2u;

    auto blendOverRgb = [](const Rgb8& src, std::uint8_t srcAlpha, const Rgb8& dst) noexcept -> Rgb8 {
        const float a = static_cast<float>(srcAlpha) / 255.f;
        Rgb8 out{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const float blended =
                static_cast<float>(src[c]) * a + static_cast<float>(dst[c]) * (1.f - a);
            out[c] = static_cast<std::uint8_t>(std::lround(std::clamp(blended, 0.f, 255.f)));
        }
        return out;
    };

    auto expectFramesMatch = [](const FrameReadback& actual,
                                const FrameReadback& expected,
                                int maxChannelDiff,
                                float maxDepthDiff,
                                const std::string& label) {
        BR_REQUIRE(actual.color.size() == expected.color.size());
        BR_REQUIRE(actual.hasDepth == expected.hasDepth);
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8& a = actual.pixel(x, y);
                const Rgba8& e = expected.pixel(x, y);
                const int dr = std::abs(static_cast<int>(a[0]) - static_cast<int>(e[0]));
                const int dg = std::abs(static_cast<int>(a[1]) - static_cast<int>(e[1]));
                const int db = std::abs(static_cast<int>(a[2]) - static_cast<int>(e[2]));
                const int da = std::abs(static_cast<int>(a[3]) - static_cast<int>(e[3]));
                if (dr > maxChannelDiff || dg > maxChannelDiff ||
                    db > maxChannelDiff || da > maxChannelDiff) {
                    std::ostringstream oss;
                    oss << label << " pixel mismatch at (" << x << "," << y << "): actual=("
                        << static_cast<int>(a[0]) << "," << static_cast<int>(a[1]) << ","
                        << static_cast<int>(a[2]) << "," << static_cast<int>(a[3]) << ") expected=("
                        << static_cast<int>(e[0]) << "," << static_cast<int>(e[1]) << ","
                        << static_cast<int>(e[2]) << "," << static_cast<int>(e[3])
                        << ") maxDiff=" << maxChannelDiff;
                    failTest(oss.str(), __LINE__);
                }
                if (actual.hasDepth) {
                    const float dd = std::abs(actual.depthAt(x, y) - expected.depthAt(x, y));
                    if (dd > maxDepthDiff) {
                        std::ostringstream oss;
                        oss << label << " depth mismatch at (" << x << "," << y << "): actual="
                            << actual.depthAt(x, y) << " expected=" << expected.depthAt(x, y)
                            << " diff=" << dd << " maxDiff=" << maxDepthDiff;
                        failTest(oss.str(), __LINE__);
                    }
                }
            }
        }
    };

    auto countColorDiffPixels = [](const FrameReadback& a, const FrameReadback& b) -> std::size_t {
        BR_REQUIRE(a.color.size() == b.color.size());
        std::size_t diffCount = 0u;
        for (std::size_t i = 0u; i < a.color.size(); ++i) {
            if (a.color[i] != b.color[i]) {
                ++diffCount;
            }
        }
        return diffCount;
    };

    ScopedTempDir tmp("visibility_cache");
    const std::filesystem::path modelsDir = tmp.path() / "models";
    const std::filesystem::path stxDir = tmp.path() / "stx";

    writeSyntheticFile(modelsDir / "opaque_bark.ssm",
                       makeSyntheticQuadSsmBytes("file;opaque_bark.stx", 6.f));
    writeSyntheticFile(modelsDir / "opaque_unfog.ssm",
                       makeSyntheticQuadSsmBytes("file;opaque_unfog.stx", 6.f));
    writeSyntheticFile(modelsDir / "cutout_leaf.ssm",
                       makeSyntheticQuadSsmBytes("file;cutout_leaf.stx", 6.f));
    writeSyntheticFile(modelsDir / "alpha_red.ssm",
                       makeSyntheticQuadSsmBytes("file;alpha_red.stx", 10.f));
    writeSyntheticFile(modelsDir / "alpha_blue.ssm",
                       makeSyntheticQuadSsmBytes("file;alpha_blue.stx", 10.f));
    writeSyntheticFile(modelsDir / "holo_add.ssm",
                       makeSyntheticQuadSsmBytes("file;holo_add.stx", 6.f));

    writeSyntheticFile(
        stxDir / "0001-opaque_bark.stx",
        makeSyntheticSplitStex4x4Bytes(
            "888",
            {
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "Yes"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "Yes"},
            },
            kOpaqueRgb, 255u,
            kOpaqueRgb, 255u));

    writeSyntheticFile(
        stxDir / "0002-opaque_unfog.stx",
        makeSyntheticSplitStex4x4Bytes(
            "888",
            {
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "Yes"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "No"},
            },
            kUnfogRgb, 255u,
            kUnfogRgb, 255u));

    writeSyntheticFile(
        stxDir / "0003-cutout_leaf.stx",
        makeSyntheticSplitStex4x4Bytes(
            "8888",
            {
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSSrcBlend", "One"},
                {"TXT-RSDstBlend", "Zero"},
                {"TXT-RSAlphaTest", "Yes"},
                {"TXT-RSAlphaFunc", "Greater"},
                {"TXT-RSAlphaRef", "128"},
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "Yes"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "Yes"},
            },
            kCutoutRgb, 40u,
            kCutoutRgb, 220u));

    writeSyntheticFile(
        stxDir / "0004-alpha_red.stx",
        makeSyntheticSplitStex4x4Bytes(
            "8888",
            {
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSAlphaTest", "Yes"},
                {"TXT-RSAlphaFunc", "Greater"},
                {"TXT-RSAlphaRef", "128"},
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "No"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "Yes"},
            },
            kAlphaRedRgb, 40u,
            kAlphaRedRgb, kAlphaByte));

    writeSyntheticFile(
        stxDir / "0005-alpha_blue.stx",
        makeSyntheticSplitStex4x4Bytes(
            "8888",
            {
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSAlphaTest", "Yes"},
                {"TXT-RSAlphaFunc", "Greater"},
                {"TXT-RSAlphaRef", "128"},
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "No"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "Yes"},
            },
            kAlphaBlueRgb, 40u,
            kAlphaBlueRgb, kAlphaByte));

    writeSyntheticFile(
        stxDir / "0006-holo_add.stx",
        makeSyntheticSplitStex4x4Bytes(
            "888",
            {
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSSrcBlend", "One"},
                {"TXT-RSDstBlend", "One"},
                {"TXT-RSAlphaTest", "No"},
                {"TXT-RSZTest", "Yes"},
                {"TXT-RSZWrite", "No"},
                {"TXT-RSCull", "None"},
                {"TXT-RSFog", "No"},
            },
            kHoloRgb, 255u,
            kHoloRgb, 255u));

    const pp::SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    const pp::Point eyeA{0.f, 0.f, 0.f};
    const pp::CameraMatrices camA = makeTestCamera(eyeA, pp::Point{0.f, 0.f, 1.f}, 1.f, 150.f);
    const pp::FogParams fogA{true, 20.f, 120.f, kPolicyFogColor};
    const pp::FogParams fogB{true, 10.f, 90.f, kAltPolicyFogColor};
    const pp::FogParams noFog{false, 0.f, 1.f, {0.f, 0.f, 0.f}};

    // 28 static chunks (> 16 to exercise the 8x8 XZ spatial grid) + 7 AlphaBlend batches (2 additive).
    std::vector<pp::PlacedModelSpec> specs;
    for (float gz : std::array<float, 4>{-180.f, -20.f, 60.f, 180.f}) {
        for (float gx : std::array<float, 4>{-180.f, -30.f, 30.f, 180.f}) {
            specs.push_back(pp::PlacedModelSpec{
                "opaque_bark.ssm", {}, "prop", gx, 22.f, gz, 0.f, 0.5f});
        }
    }
    for (float gz : std::array<float, 2>{-20.f, 60.f}) {
        for (float gx : std::array<float, 4>{-180.f, -30.f, 30.f, 180.f}) {
            specs.push_back(pp::PlacedModelSpec{
                "cutout_leaf.ssm", {}, "prop", gx, -22.f, gz, 0.f, 0.5f});
        }
    }
    // Static heroes along y = 0 (unobstructed by y = +/-22 grid).
    specs.push_back(pp::PlacedModelSpec{"opaque_bark.ssm", {}, "prop", -14.f, 0.f, 50.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"cutout_leaf.ssm", {}, "prop", -14.f, 0.f, 42.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"opaque_unfog.ssm", {}, "prop", 28.f, 0.f, 75.f, 0.f, 1.f});
    // Distant static hero beyond Camera A farPlane (150), visible when camera flies to z = 200.
    specs.push_back(pp::PlacedModelSpec{"opaque_bark.ssm", {}, "prop", -24.f, 0.f, 260.f, 0.f, 1.f});
    // AlphaBlend heroes: overlapping pair at z = 44 / z = 56, additive holo at z = 48, plus off-frustum alpha.
    specs.push_back(pp::PlacedModelSpec{"alpha_red.ssm", {}, "dinosaur", 0.f, 0.f, 44.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"alpha_blue.ssm", {}, "dinosaur", 0.f, 0.f, 56.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 26.f, 0.f, 48.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"alpha_red.ssm", {}, "dinosaur", 28.f, 0.f, -35.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"alpha_blue.ssm", {}, "dinosaur", 0.f, 0.f, -65.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"alpha_red.ssm", {}, "dinosaur", 0.f, 0.f, 250.f, 0.f, 1.f});
    specs.push_back(pp::PlacedModelSpec{"holo_add.ssm", {}, "dinosaur", 180.f, 0.f, 48.f, 0.f, 1.f});

    pp::PlacedModelAssemblyOptions opts{};
    opts.viewProjection = camA.viewProjection;
    opts.fog = fogA;
    opts.respectStexFogTag = true;
    opts.transform.axisConvention = pp::ModelAxisConvention::YUpIdentity;
    opts.transform.applyNormalAnchorTransform = false;
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.defaultState.filter = pp::FilterMode::Point;
    opts.defaultState.vertexColor = pp::VertexColorMode::Ignore;

    pp::PlacedModelScene baseScene = pp::assemblePlacedModels(specs, modelCorpus, stxCorpus, opts);
    BR_REQUIRE(baseScene.stats.batchesOpaque == 19u);
    BR_REQUIRE(baseScene.stats.batchesAlphaTest == 9u);
    BR_REQUIRE(baseScene.stats.batchesAlphaBlend == 7u);
    BR_REQUIRE(baseScene.stats.batchesAdditiveBlend == 2u);
    pp::sortPlacedModelBatchesForDraw(baseScene, eyeA);

    pp::d3d11::PlacedModelGpuCache gpuCache;
    const pp::d3d11::PlacedModelUploadStats uploadStats =
        gpuCache.uploadSceneTextures(harness.device(), baseScene);
    BR_REQUIRE(uploadStats.failed == 0u && uploadStats.requested == 6u);

    // Build PlacedModelVisibilityCache ONCE and reuse across every camera move below.
    pp::PlacedModelVisibilityCache cache = pp::PlacedModelVisibilityCache::build(baseScene);
    BR_REQUIRE(!cache.empty() && cache.hasOpaqueOrAlphaTest() && cache.hasAlphaBlend());
    BR_REQUIRE(cache.staticBucketCount() == 3u && cache.unmergedBatchCount() == 7u);

    auto makeStandardSceneForCamera = [&](const pp::CameraMatrices& cam,
                                          pp::Point eye,
                                          const pp::FogParams& frameFog) -> pp::PlacedModelScene {
        pp::PlacedModelScene s = baseScene;
        for (pp::PlacedModelBatch& pmb : s.batches) {
            pmb.batch.viewProjection = cam.viewProjection;
            if (pmb.materialFogEnabled) {
                pmb.batch.fog = frameFog;
            }
        }
        pp::sortPlacedModelBatchesForDraw(s, eye);
        return s;
    };

    auto renderStandardPasses = [&](auto& submitter,
                                    const pp::d3d11::OffscreenPassTarget& target,
                                    const pp::PlacedModelScene& scene,
                                    pp::d3d11::PlacedModelSubmitStats& outOpaqueStats,
                                    pp::d3d11::PlacedModelSubmitStats& outAlphaStats) -> FrameReadback {
        harness.clear(kBgClear);
        BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                          submitter, target, scene, gpuCache,
                          pp::ModelPassFilter::OpaqueAndAlphaTest, &outOpaqueStats, false),
                      "submitPlacedModelPass(OpaqueAndAlphaTest)");
        BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                          submitter, target, scene, gpuCache,
                          pp::ModelPassFilter::AlphaBlendOnly, &outAlphaStats, false),
                      "submitPlacedModelPass(AlphaBlendOnly)");
        return harness.readback();
    };

    auto renderCulledPasses = [&](auto& submitter,
                                  const pp::d3d11::OffscreenPassTarget& target,
                                  const pp::PlacedModelVisibilityCache& visCache,
                                  pp::d3d11::PlacedModelSubmitStats& outOpaqueStats,
                                  pp::d3d11::PlacedModelSubmitStats& outAlphaStats) -> FrameReadback {
        harness.clear(kBgClear);
        BR_REQUIRE_HR(pp::d3d11::submitCulledPlacedModelPass(
                          submitter, target, visCache, gpuCache,
                          pp::ModelPassFilter::OpaqueAndAlphaTest, &outOpaqueStats, false),
                      "submitCulledPlacedModelPass(OpaqueAndAlphaTest)");
        BR_REQUIRE_HR(pp::d3d11::submitCulledPlacedModelPass(
                          submitter, target, visCache, gpuCache,
                          pp::ModelPassFilter::AlphaBlendOnly, &outAlphaStats, false),
                      "submitCulledPlacedModelPass(AlphaBlendOnly)");
        return harness.readback();
    };

    const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();

    // 1. Initial pose (Camera A): verify spatial culling, draw reduction, pixel/depth parity vs
    //    both merged and unmerged standard passes, fogged vs TXT-RSFog="No", cutout, additive,
    //    and back-to-front AlphaBlend compositing (red over blue).
    FrameReadback culledFrameA{};
    {
        const pp::PlacedModelScene stdUnmergedA = makeStandardSceneForCamera(camA, eyeA, fogA);
        const pp::PlacedModelScene stdMergedA = pp::mergeStaticPlacedModelBatches(stdUnmergedA);

        pp::d3d11::PlacedModelSubmitStats refMergedOpA{}, refMergedAlA{};
        const FrameReadback refMergedFrameA = renderStandardPasses(
            harness.renderer(), baseTarget, stdMergedA, refMergedOpA, refMergedAlA);

        pp::d3d11::PlacedModelSubmitStats refUnmergedOpA{}, refUnmergedAlA{};
        const FrameReadback refUnmergedFrameA = renderStandardPasses(
            harness.renderer(), baseTarget, stdUnmergedA, refUnmergedOpA, refUnmergedAlA);

        cache.updateFrame(camA.viewProjection, eyeA, &fogA);
        const pp::PlacedModelFrameCullStats stA = cache.lastFrameStats();
        BR_REQUIRE(stA.spatialCellsTotal > 1u && stA.spatialCellsOutside > 0u);
        BR_REQUIRE(stA.visibleStaticChunks == 7u && stA.culledStaticChunks == 21u);
        BR_REQUIRE(stA.activeStaticBuckets == 3u && stA.rebuiltStaticBuckets == 3u);
        BR_REQUIRE(stA.visibleAlphaBlendBatches == 3u && stA.culledUnmergedBatches == 4u);

        pp::d3d11::PlacedModelSubmitStats culledOpA{}, culledAlA{};
        culledFrameA = renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpA, culledAlA);
        BR_REQUIRE(culledOpA.trianglesSubmitted < refMergedOpA.trianglesSubmitted);
        BR_REQUIRE(culledAlA.batchesSubmitted == 3u && culledAlA.batchesSubmittedAdditive == 1u);
        BR_REQUIRE(culledAlA.batchesSubmitted < refMergedAlA.batchesSubmitted);

        expectFramesMatch(culledFrameA, refMergedFrameA, 0, 0.f,
                          "Camera A culled vs merged standard pass");
        expectFramesMatch(culledFrameA, refUnmergedFrameA, 1, 1e-5f,
                          "Camera A culled vs unmerged standard pass");

        // Non-vacuous pixel checks on Camera A.
        BR_EXPECT_RGB(culledFrameA.pixel(80u, cy),
                      expectedFoggedRgb(kOpaqueRgb, kPolicyFogColor, 0.30f), 3,
                      "Camera A fogged opaque visible through clipped cutout left half");
        BR_EXPECT_RGB(culledFrameA.pixel(96u, cy),
                      expectedFoggedRgb(kCutoutRgb, kPolicyFogColor, 0.22f), 3,
                      "Camera A fogged cutout right half occludes opaque behind");
        if (culledFrameA.hasDepth) {
            BR_REQUIRE(culledFrameA.depthAt(96u, cy) < culledFrameA.depthAt(80u, cy));
        }
        BR_EXPECT_RGB(culledFrameA.pixel(172u, cy), kUnfogRgb, 1,
                      "Camera A TXT-RSFog=No static bucket stays unfogged");
        BR_EXPECT_RGB(culledFrameA.pixel(196u, cy), (Rgb8{120u, 160u, 240u}), 2,
                      "Camera A visible additive holo blends One/One");
        const Rgb8 expectedRedOverBlueA = blendOverRgb(
            expectedFoggedRgb(kAlphaRedRgb, kPolicyFogColor, 0.24f),
            kAlphaByte,
            blendOverRgb(expectedFoggedRgb(kAlphaBlueRgb, kPolicyFogColor, 0.36f),
                         kAlphaByte, kBgRgb));
        BR_EXPECT_RGB(culledFrameA.pixel(140u, cy), expectedRedOverBlueA, 4,
                      "Camera A overlapping AlphaBlend composites red over blue");
        BR_EXPECT_RGB(culledFrameA.pixel(116u, cy), kBgRgb, 1,
                      "Camera A clipped alpha left half leaves background untouched");
    }

    // 2. Small camera move with unchanged visible set + new fog (fogB):
    //    verifies zero-copy static bucket reuse STILL updates viewProjection and fog on WARP.
    {
        const pp::Point eyeB{1.5f, 0.5f, 1.0f};
        const pp::CameraMatrices camB = makeTestCamera(eyeB, pp::Point{0.01f, 0.f, 1.f}, 1.f, 150.f);

        const pp::PlacedModelScene stdMergedB =
            pp::mergeStaticPlacedModelBatches(makeStandardSceneForCamera(camB, eyeB, fogB));
        pp::d3d11::PlacedModelSubmitStats refOpB{}, refAlB{};
        const FrameReadback refFrameB = renderStandardPasses(
            harness.renderer(), baseTarget, stdMergedB, refOpB, refAlB);

        cache.updateFrame(camB.viewProjection, eyeB, &fogB);
        const pp::PlacedModelFrameCullStats stB = cache.lastFrameStats();
        BR_REQUIRE(stB.activeStaticBuckets == 3u);
        BR_REQUIRE(stB.reusedStaticBuckets == 3u && stB.rebuiltStaticBuckets == 0u);
        BR_REQUIRE(stB.copiedStaticVerticesThisFrame == 0u && stB.copiedStaticIndicesThisFrame == 0u);
        BR_REQUIRE(stB.visibleAlphaBlendBatches == 3u);

        pp::d3d11::PlacedModelSubmitStats culledOpB{}, culledAlB{};
        const FrameReadback culledFrameB =
            renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpB, culledAlB);
        expectFramesMatch(culledFrameB, refFrameB, 0, 0.f,
                          "Camera B zero-copy reused culled vs standard pass");
        BR_REQUIRE(countColorDiffPixels(culledFrameB, culledFrameA) > 1000u);
        BR_EXPECT_RGB(culledFrameB.pixel(172u, cy), kUnfogRgb, 1,
                      "Camera B reused TXT-RSFog=No bucket stays unfogged under fogB");
    }

    // 3. 180-degree opposite camera (Camera C) + fog toggled off:
    //    static & alpha visibility sets change and overlapping AlphaBlend flips to blue over red.
    const pp::Point eyeC{0.f, 0.f, 100.f};
    const pp::CameraMatrices camC = makeTestCamera(eyeC, pp::Point{0.f, 0.f, -1.f}, 1.f, 150.f);
    {
        const pp::PlacedModelScene stdUnmergedC = makeStandardSceneForCamera(camC, eyeC, noFog);
        const pp::PlacedModelScene stdMergedC = pp::mergeStaticPlacedModelBatches(stdUnmergedC);

        pp::d3d11::PlacedModelSubmitStats refOpC{}, refAlC{};
        const FrameReadback refFrameC = renderStandardPasses(
            harness.renderer(), baseTarget, stdMergedC, refOpC, refAlC);

        cache.updateFrame(camC.viewProjection, eyeC, &noFog);
        const pp::PlacedModelFrameCullStats stC = cache.lastFrameStats();
        BR_REQUIRE(stC.visibleStaticChunks == 11u && stC.rebuiltStaticBuckets >= 2u);
        BR_REQUIRE(stC.visibleAlphaBlendBatches == 4u && stC.culledUnmergedBatches == 3u);

        pp::d3d11::PlacedModelSubmitStats culledOpC{}, culledAlC{};
        const FrameReadback culledFrameC =
            renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpC, culledAlC);
        BR_REQUIRE(culledAlC.batchesSubmitted == 4u && culledAlC.batchesSubmittedAdditive == 1u);

        expectFramesMatch(culledFrameC, refFrameC, 0, 0.f,
                          "Camera C 180-deg flip culled vs standard pass");

        // From -Z, px=116 hits world x > 0 (semi-transparent halves) with blue(z=56) nearer than red(z=44).
        const Rgb8 expectedBlueOverRedC =
            blendOverRgb(kAlphaBlueRgb, kAlphaByte, blendOverRgb(kAlphaRedRgb, kAlphaByte, kBgRgb));
        BR_EXPECT_RGB(culledFrameC.pixel(116u, cy), expectedBlueOverRedC, 3,
                      "Camera C 180-deg turn flips visible AlphaBlend order to blue over red");
        BR_EXPECT_RGB(culledFrameC.pixel(140u, cy), kBgRgb, 1,
                      "Camera C clipped alpha half leaves background untouched");
    }

    // 4. Fly forward to previously far-culled region (Camera D), then look completely away
    //    (Camera E, 0 visible batches), then return to Camera A to verify clean recovery.
    {
        const pp::Point eyeD{0.f, 0.f, 200.f};
        const pp::CameraMatrices camD = makeTestCamera(eyeD, pp::Point{0.f, 0.f, 1.f}, 1.f, 150.f);
        const pp::PlacedModelScene stdMergedD =
            pp::mergeStaticPlacedModelBatches(makeStandardSceneForCamera(camD, eyeD, fogA));
        pp::d3d11::PlacedModelSubmitStats refOpD{}, refAlD{};
        const FrameReadback refFrameD = renderStandardPasses(
            harness.renderer(), baseTarget, stdMergedD, refOpD, refAlD);

        cache.updateFrame(camD.viewProjection, eyeD, &fogA);
        const pp::PlacedModelFrameCullStats stD = cache.lastFrameStats();
        BR_REQUIRE(stD.visibleStaticChunks == 1u && stD.activeStaticBuckets == 1u);
        BR_REQUIRE(stD.visibleAlphaBlendBatches == 1u && stD.culledUnmergedBatches == 6u);

        pp::d3d11::PlacedModelSubmitStats culledOpD{}, culledAlD{};
        const FrameReadback culledFrameD =
            renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpD, culledAlD);
        BR_REQUIRE(culledOpD.batchesSubmitted == 1u && culledAlD.batchesSubmitted == 1u);
        expectFramesMatch(culledFrameD, refFrameD, 0, 0.f,
                          "Camera D far-culled reveal culled vs standard pass");
        BR_EXPECT_RGB(culledFrameD.pixel(76u, cy),
                      expectedFoggedRgb(kOpaqueRgb, kPolicyFogColor, 0.40f), 3,
                      "Camera D previously far-culled opaque chunk renders with restored fogA");
        BR_EXPECT_RGB(culledFrameD.pixel(140u, cy),
                      blendOverRgb(expectedFoggedRgb(kAlphaRedRgb, kPolicyFogColor, 0.30f),
                                   kAlphaByte, kBgRgb),
                      4,
                      "Camera D previously far-culled alpha batch renders cleanly");

        // Camera E: looking away from the entire scene -> zero draws, clear target untouched.
        const pp::Point eyeE{-600.f, 0.f, -600.f};
        const pp::CameraMatrices camE = makeTestCamera(eyeE, pp::Point{0.f, 0.f, -1.f}, 1.f, 150.f);
        cache.updateFrame(camE.viewProjection, eyeE, &fogA);
        const pp::PlacedModelFrameCullStats stE = cache.lastFrameStats();
        BR_REQUIRE(stE.visibleStaticChunks == 0u && stE.activeStaticBuckets == 0u &&
                   stE.activeStaticDrawBatches == 0u &&
                   stE.visibleUnmergedOpaqueOrAlphaTestBatches == 0u &&
                   stE.visibleAlphaBlendBatches == 0u);
        pp::d3d11::PlacedModelSubmitStats culledOpE{}, culledAlE{};
        const FrameReadback culledFrameE =
            renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpE, culledAlE);
        BR_REQUIRE(culledOpE.batchesSubmitted == 0u && culledOpE.trianglesSubmitted == 0u);
        BR_REQUIRE(culledAlE.batchesSubmitted == 0u && culledAlE.trianglesSubmitted == 0u);
        BR_EXPECT_RGB(culledFrameE.pixel(128u, cy), kBgRgb, 1,
                      "Camera E all-culled frame leaves clear color untouched");
        if (culledFrameE.hasDepth) {
            BR_REQUIRE(culledFrameE.depthAt(128u, cy) == 1.f);
        }

        // Return to Camera A after total cull -> bit-for-bit identical recovery.
        cache.updateFrame(camA.viewProjection, eyeA, &fogA);
        pp::d3d11::PlacedModelSubmitStats culledOpA2{}, culledAlA2{};
        const FrameReadback recoveredFrameA =
            renderCulledPasses(harness.renderer(), baseTarget, cache, culledOpA2, culledAlA2);
        expectFramesMatch(recoveredFrameA, culledFrameA, 0, 0.f,
                          "Return to Camera A after total cull matches initial frame bit-for-bit");
    }

    // 5. ProductionD3D11Submitter + mandatory clamped BoundaryFogPolicy + split static buckets
    //    (maxVerticesPerBatch = 12) + submitCulledPlacedModelPass error contracts.
    {
        std::vector<pp::BoundaryPoint2D> polyVerts = {
            {-500.f, -500.f}, {500.f, -500.f}, {500.f, 500.f}, {-500.f, 500.f},
        };
        pp::BoundaryViewFogConfig cfg{};
        cfg.original = pp::BoundaryFogRange{15.f, 90.f, 120.f};
        cfg.custom = pp::BoundaryFogRange{20.f, 120.f, 150.f};
        cfg.color = kPolicyFogColor;
        cfg.blendWidth = 100.f;
        cfg.farClipConstraint = pp::BoundaryFarClipConstraint::AtLeastFogEnd;
        const pp::BoundaryFogPolicy prodPolicy(pp::BoundaryZonePolygon(std::move(polyVerts)), cfg, 60.f);

        pp::d3d11::ProductionD3D11Submitter prodSubmitter;
        BR_REQUIRE_HR(prodSubmitter.initialize(harness.device(), harness.context()),
                      "ProductionD3D11Submitter::initialize(visibility cache)");

        // maxVerticesPerBatch = 12u (3 quads per draw batch) forces multi-batch static bucket splits.
        pp::PlacedModelVisibilityCache splitCache =
            pp::PlacedModelVisibilityCache::build(baseScene, 12u);

        auto verifyProductionPose = [&](const pp::CameraMatrices& cam,
                                        pp::Point eye,
                                        bool expectSplitBatches,
                                        const char* label) -> FrameReadback {
            pp::d3d11::OffscreenPassTarget prodTarget = harness.makeBaseTarget();
            prodTarget.boundaryFog = &prodPolicy;
            prodTarget.cameraXZ = pp::BoundaryPoint2D{eye.x, eye.z};
            prodTarget.boundaryFogRangePolicy =
                pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

            const pp::BoundaryViewFogResult viewFog = prodPolicy.evaluateViewFog(prodTarget.cameraXZ);
            const pp::PlacedModelScene stdMerged = pp::mergeStaticPlacedModelBatches(
                makeStandardSceneForCamera(cam, eye, viewFog.fog), 12u);

            pp::d3d11::PlacedModelSubmitStats refOp{}, refAl{};
            const FrameReadback refFrame =
                renderStandardPasses(prodSubmitter, prodTarget, stdMerged, refOp, refAl);

            splitCache.updateFrame(cam.viewProjection, eye, &viewFog.fog);
            if (expectSplitBatches) {
                const pp::PlacedModelFrameCullStats st = splitCache.lastFrameStats();
                BR_REQUIRE(st.activeStaticDrawBatches > st.activeStaticBuckets);
            }

            pp::d3d11::PlacedModelSubmitStats culledOp{}, culledAl{};
            const FrameReadback culledFrame =
                renderCulledPasses(prodSubmitter, prodTarget, splitCache, culledOp, culledAl);
            expectFramesMatch(culledFrame, refFrame, 0, 0.f, label);
            return culledFrame;
        };

        const FrameReadback prodFrameA = verifyProductionPose(
            camA, eyeA, false, "ProductionD3D11Submitter Camera A split culled vs standard");
        // Under mandatory boundary fog, TXT-RSFog="No" opaque_unfog at z=75 receives 55% fog
        // and additive holo_add at z=48 attenuates by (1 - 0.28) = 0.72.
        BR_EXPECT_RGB(prodFrameA.pixel(172u, cy),
                      expectedFoggedRgb(kUnfogRgb, kPolicyFogColor, 0.55f), 4,
                      "Production culled pass enforces mandatory boundary fog on TXT-RSFog=No bucket");
        BR_EXPECT_RGB(prodFrameA.pixel(196u, cy),
                      (Rgb8{
                          static_cast<std::uint8_t>(std::lround(40.f + 0.72f * 80.f)),
                          static_cast<std::uint8_t>(std::lround(50.f + 0.72f * 110.f)),
                          static_cast<std::uint8_t>(std::lround(60.f + 0.72f * 180.f)),
                      }),
                      4,
                      "Production culled pass attenuates additive holo under mandatory boundary fog");

        (void)verifyProductionPose(
            camC, eyeC, true, "ProductionD3D11Submitter Camera C 180-deg split culled vs standard");

        // Error contracts on submitCulledPlacedModelPass: invalid filter and missing SRV.
        pp::d3d11::PlacedModelSubmitStats badFilterStats{};
        badFilterStats.batchesSubmitted = 99u;
        BR_REQUIRE(pp::d3d11::submitCulledPlacedModelPass(
                       harness.renderer(), baseTarget, splitCache, gpuCache,
                       static_cast<pp::ModelPassFilter>(99u), &badFilterStats, true) == E_INVALIDARG);
        BR_REQUIRE(badFilterStats.batchesSubmitted == 0u && badFilterStats.trianglesSubmitted == 0u);

        const pp::d3d11::PlacedModelGpuCache emptyGpuCache{};
        pp::d3d11::PlacedModelSubmitStats missingStrictStats{};
        BR_REQUIRE(pp::d3d11::submitCulledPlacedModelPass(
                       harness.renderer(), baseTarget, splitCache, emptyGpuCache,
                       pp::ModelPassFilter::All, &missingStrictStats, false) == E_INVALIDARG);

        pp::d3d11::PlacedModelSubmitStats missingSkipStats{};
        BR_REQUIRE_HR(pp::d3d11::submitCulledPlacedModelPass(
                          harness.renderer(), baseTarget, splitCache, emptyGpuCache,
                          pp::ModelPassFilter::All, &missingSkipStats, true),
                      "submitCulledPlacedModelPass(allowSkipMissingSrv=true)");
        BR_REQUIRE(missingSkipStats.batchesSubmitted == 0u &&
                   missingSkipStats.batchesSkippedMissingSrv > 0u);
    }
}

void testPlacedModelVisibilityCacheHiddenReuseAndSubsetRebuild(WarpHarness& harness) {
    constexpr std::array<float, 4> kBgClear{25.f / 255.f, 32.f / 255.f, 42.f / 255.f, 1.f};
    constexpr Rgb8 kBgRgb{25u, 32u, 42u};
    constexpr Rgb8 kNearLeftRgb{220u, 60u, 40u};
    constexpr Rgb8 kNearRightRgb{235u, 195u, 35u};
    constexpr Rgb8 kFarLeftRgb{55u, 110u, 230u};
    constexpr Rgb8 kNearBotRightRgb{45u, 200u, 85u};
    constexpr Rgb8 kFarCenterRgb{180u, 70u, 225u};
    constexpr std::size_t kMaxVertsPerBatch = 10u;

    const pp::Point eyeVis{0.f, 0.f, 0.f};
    const pp::Point eyeHidden{0.f, 0.f, -50.f};
    const pp::CameraMatrices camVisible =
        makeTestCamera(eyeVis, pp::Point{0.f, 0.f, 1.f}, 1.f, 200.f);
    const pp::CameraMatrices camHidden =
        makeTestCamera(eyeHidden, pp::Point{0.f, 0.f, -1.f}, 1.f, 200.f);
    const pp::CameraMatrices camSubset =
        makeTestCamera(eyeVis, pp::Point{0.f, 0.f, 1.f}, 1.f, 80.f);
    const pp::CameraMatrices camMixed =
        makeTestCamera(eyeVis, pp::Point{0.f, 0.f, 1.f}, 1.f, 130.f);

    const pp::FogParams fogA{true, 20.f, 220.f, kPolicyFogColor};
    const pp::FogParams fogB{true, 0.f, 100.f, kAltPolicyFogColor};
    const pp::FogParams fogHidden{true, 5.f, 50.f, kLegacyFogColor};
    const pp::FogParams noFog{false, 0.f, 1.f, {0.f, 0.f, 0.f}};

    auto makePlacedQuad = [&](std::size_t placementIndex,
                              std::uint32_t textureId,
                              pp::ModelRenderPass pass,
                              pp::Point center,
                              float halfExtent,
                              const Rgb8& rgb,
                              bool materialFogEnabled) -> pp::PlacedModelBatch {
        pp::PlacedModelBatch pmb{};
        pmb.placementIndex = placementIndex;
        pmb.modelAssetId = static_cast<std::uint32_t>(placementIndex + 1u);
        pmb.pass = pass;
        pmb.worldOrigin = center;
        pmb.materialFogEnabled = materialFogEnabled;
        pmb.materialLit = false;
        pmb.usesAdditiveBlend = false;

        pp::DrawBatch& b = pmb.batch;
        b.source = pp::BatchSourceKind::Model;
        b.texture = pp::TextureRef{textureId, true, "vis_cache_tex_" + std::to_string(textureId)};
        b.world = makeTranslationMatrix(center.x, center.y, center.z);
        b.viewProjection = camVisible.viewProjection;
        b.fog = materialFogEnabled ? fogA : noFog;
        b.state.addressU = pp::AddressMode::Clamp;
        b.state.addressV = pp::AddressMode::Clamp;
        b.state.filter = pp::FilterMode::Point;
        b.state.alpha = (pass == pp::ModelRenderPass::AlphaTest)
                            ? pp::AlphaMode::AlphaTest
                            : pp::AlphaMode::Opaque;
        b.state.alphaReference = 0.5f;
        b.state.depth = pp::DepthMode::ReadWrite;
        b.state.cull = pp::CullMode::None;
        b.state.frontCounterClockwise = false;
        b.state.colorOrder = pp::ColorChannelOrder::Rgb;
        b.state.vertexColor = pp::VertexColorMode::ModulateRgb;

        const float h = halfExtent;
        b.vertices = {
            pp::SceneVertex{pp::Point{-h, -h, 0.f}, 0.f, 1.f, rgb, 255u},
            pp::SceneVertex{pp::Point{+h, -h, 0.f}, 1.f, 1.f, rgb, 255u},
            pp::SceneVertex{pp::Point{+h, +h, 0.f}, 1.f, 0.f, rgb, 255u},
            pp::SceneVertex{pp::Point{-h, +h, 0.f}, 0.f, 0.f, rgb, 255u},
        };
        b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
        return pmb;
    };

    // Synthetic 2-bucket scene with 5 non-overlapping quads:
    //   Bucket 0 (Opaque, tex 1, fogged): 3 quads -> 2 split draw batches under kMaxVertsPerBatch=10
    //     Chunk 0 (-20, +20,  40) -> (64,  64)
    //     Chunk 1 (+20, +20,  40) -> (192, 64)
    //     Chunk 2 (-60, -60, 120) -> (64, 192)
    //   Bucket 1 (AlphaTest, tex 2, unfogged): 2 quads -> 1 draw batch
    //     Chunk 3 (+20, -20,  40) -> (192, 192)
    //     Chunk 4 (  0,   0, 140) -> (128, 128)
    pp::PlacedModelScene scene{};
    for (std::uint32_t texId : std::array<std::uint32_t, 2u>{{1u, 2u}}) {
        pp::ModelTextureRequest req{};
        req.textureId = texId;
        req.kind = pp::ModelTextureKind::SolidColorRgba8;
        req.label = "vis_cache_white_" + std::to_string(texId);
        req.solidRgba = {255u, 255u, 255u, 255u};
        scene.textureRequests.push_back(std::move(req));
    }
    scene.batches.push_back(makePlacedQuad(
        0u, 1u, pp::ModelRenderPass::Opaque, pp::Point{-20.f, 20.f, 40.f}, 8.f, kNearLeftRgb, true));
    scene.batches.push_back(makePlacedQuad(
        1u, 1u, pp::ModelRenderPass::Opaque, pp::Point{20.f, 20.f, 40.f}, 8.f, kNearRightRgb, true));
    scene.batches.push_back(makePlacedQuad(
        2u, 1u, pp::ModelRenderPass::Opaque, pp::Point{-60.f, -60.f, 120.f}, 24.f, kFarLeftRgb, true));
    scene.batches.push_back(makePlacedQuad(
        3u, 2u, pp::ModelRenderPass::AlphaTest, pp::Point{20.f, -20.f, 40.f}, 8.f, kNearBotRightRgb, false));
    scene.batches.push_back(makePlacedQuad(
        4u, 2u, pp::ModelRenderPass::AlphaTest, pp::Point{0.f, 0.f, 140.f}, 28.f, kFarCenterRgb, false));

    pp::d3d11::PlacedModelGpuCache gpuCache;
    const pp::d3d11::PlacedModelUploadStats uploadStats =
        gpuCache.uploadSceneTextures(harness.device(), scene);
    BR_REQUIRE(uploadStats.failed == 0u && uploadStats.requested == 2u);

    pp::PlacedModelVisibilityCache cache =
        pp::PlacedModelVisibilityCache::build(scene, kMaxVertsPerBatch);
    BR_REQUIRE(cache.staticBucketCount() == 2u && cache.unmergedBatchCount() == 0u);

    const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();
    auto renderCulledFrame = [&](pp::d3d11::PlacedModelSubmitStats& outStats,
                                 const char* label) -> FrameReadback {
        harness.clear(kBgClear);
        BR_REQUIRE_HR(pp::d3d11::submitCulledPlacedModelPass(
                          harness.renderer(), baseTarget, cache, gpuCache,
                          pp::ModelPassFilter::OpaqueAndAlphaTest, &outStats, false),
                      label);
        return harness.readback();
    };

    auto expectFullClearFrame = [&](const FrameReadback& frame, const char* label) {
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8& px = frame.pixel(x, y);
                if (std::abs(static_cast<int>(px[0]) - static_cast<int>(kBgRgb[0])) > 1 ||
                    std::abs(static_cast<int>(px[1]) - static_cast<int>(kBgRgb[1])) > 1 ||
                    std::abs(static_cast<int>(px[2]) - static_cast<int>(kBgRgb[2])) > 1) {
                    BR_EXPECT_RGB(px, kBgRgb, 1, label);
                }
                if (frame.hasDepth) {
                    BR_REQUIRE(frame.depthAt(x, y) == 1.f);
                }
            }
        }
    };

    // Frame 1 (Visible): initial build of both buckets (3 split draw batches, 5 chunks).
    cache.updateFrame(camVisible.viewProjection, eyeVis, &fogA);
    const pp::PlacedModelFrameCullStats st1 = cache.lastFrameStats();
    BR_REQUIRE(st1.visibleStaticChunks == 5u && st1.culledStaticChunks == 0u);
    BR_REQUIRE(st1.activeStaticBuckets == 2u && st1.activeStaticDrawBatches == 3u);
    BR_REQUIRE(st1.rebuiltStaticBuckets == 2u && st1.reusedStaticBuckets == 0u);
    BR_REQUIRE(st1.copiedStaticVerticesThisFrame == 20u &&
               st1.copiedStaticIndicesThisFrame == 30u);

    pp::d3d11::PlacedModelSubmitStats sub1{};
    const FrameReadback frame1 = renderCulledFrame(sub1, "vis cache frame 1 (visible)");
    BR_REQUIRE(sub1.batchesSubmitted == 3u && sub1.trianglesSubmitted == 10u);
    BR_EXPECT_RGB(frame1.pixel(64u, 64u), expectedFoggedRgb(kNearLeftRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 1 visible chunk 0 (near-left fogA)");
    BR_EXPECT_RGB(frame1.pixel(192u, 64u), expectedFoggedRgb(kNearRightRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 1 visible chunk 1 (near-right fogA)");
    BR_EXPECT_RGB(frame1.pixel(64u, 192u), expectedFoggedRgb(kFarLeftRgb, kPolicyFogColor, 0.50f), 3,
                  "Frame 1 visible chunk 2 (far-left split batch fogA)");
    BR_EXPECT_RGB(frame1.pixel(192u, 192u), kNearBotRightRgb, 1,
                  "Frame 1 visible chunk 3 (unfogged alpha-test)");
    BR_EXPECT_RGB(frame1.pixel(128u, 128u), kFarCenterRgb, 1,
                  "Frame 1 visible chunk 4 (unfogged alpha-test)");
    BR_EXPECT_RGB(frame1.pixel(16u, 16u), kBgRgb, 1, "Frame 1 clear corner");
    if (frame1.hasDepth) {
        BR_REQUIRE(frame1.depthAt(64u, 64u) < frame1.depthAt(64u, 192u));
        BR_REQUIRE(frame1.depthAt(64u, 192u) < frame1.depthAt(128u, 128u));
        BR_REQUIRE(frame1.depthAt(128u, 128u) < 1.f);
        BR_REQUIRE(frame1.depthAt(16u, 16u) == 1.f);
    }

    // Frame 2 (Fully hidden): all chunks culled; retained buckets must stay inactive with zero draws.
    cache.updateFrame(camHidden.viewProjection, eyeHidden, &fogHidden);
    const pp::PlacedModelFrameCullStats st2 = cache.lastFrameStats();
    BR_REQUIRE(st2.visibleStaticChunks == 0u && st2.culledStaticChunks == 5u);
    BR_REQUIRE(st2.activeStaticBuckets == 0u && st2.activeStaticDrawBatches == 0u);
    BR_REQUIRE(st2.rebuiltStaticBuckets == 0u && st2.reusedStaticBuckets == 0u);
    BR_REQUIRE(st2.copiedStaticVerticesThisFrame == 0u &&
               st2.copiedStaticIndicesThisFrame == 0u);

    pp::d3d11::PlacedModelSubmitStats sub2{};
    const FrameReadback frame2 = renderCulledFrame(sub2, "vis cache frame 2 (fully hidden)");
    BR_REQUIRE(sub2.batchesSubmitted == 0u && sub2.trianglesSubmitted == 0u);
    expectFullClearFrame(frame2, "Frame 2 fully hidden renders no stale retained geometry");

    // Frame 3 (Identical returned): exact same visible set returns with fresh fogB ->
    // both retained buckets reuse with zero CPU copying while updating per-frame VP/fog on all slots.
    cache.updateFrame(camVisible.viewProjection, eyeVis, &fogB);
    const pp::PlacedModelFrameCullStats st3 = cache.lastFrameStats();
    BR_REQUIRE(st3.visibleStaticChunks == 5u && st3.culledStaticChunks == 0u);
    BR_REQUIRE(st3.activeStaticBuckets == 2u && st3.activeStaticDrawBatches == 3u);
    BR_REQUIRE(st3.reusedStaticBuckets == 2u && st3.rebuiltStaticBuckets == 0u);
    BR_REQUIRE(st3.copiedStaticVerticesThisFrame == 0u &&
               st3.copiedStaticIndicesThisFrame == 0u);

    pp::d3d11::PlacedModelSubmitStats sub3{};
    const FrameReadback frame3 = renderCulledFrame(sub3, "vis cache frame 3 (identical returned)");
    BR_REQUIRE(sub3.batchesSubmitted == 3u && sub3.trianglesSubmitted == 10u);
    BR_EXPECT_RGB(frame3.pixel(64u, 64u), expectedFoggedRgb(kNearLeftRgb, kAltPolicyFogColor, 0.40f), 3,
                  "Frame 3 reused chunk 0 updates to fresh fogB");
    BR_EXPECT_RGB(frame3.pixel(192u, 64u), expectedFoggedRgb(kNearRightRgb, kAltPolicyFogColor, 0.40f), 3,
                  "Frame 3 reused chunk 1 updates to fresh fogB");
    BR_EXPECT_RGB(frame3.pixel(64u, 192u), expectedFoggedRgb(kFarLeftRgb, kAltPolicyFogColor, 1.00f), 3,
                  "Frame 3 reused chunk 2 (split slot 1) updates to fresh fogB");
    BR_EXPECT_RGB(frame3.pixel(192u, 192u), kNearBotRightRgb, 1,
                  "Frame 3 reused chunk 3 stays unfogged");
    BR_EXPECT_RGB(frame3.pixel(128u, 128u), kFarCenterRgb, 1,
                  "Frame 3 reused chunk 4 stays unfogged");
    BR_EXPECT_RGB(frame3.pixel(16u, 16u), kBgRgb, 1, "Frame 3 clear corner");
    BR_REQUIRE(frame3.pixel(64u, 192u) != frame1.pixel(64u, 192u));
    if (frame1.hasDepth && frame3.hasDepth) {
        BR_REQUIRE(frame3.depth.size() == frame1.depth.size());
        for (std::size_t i = 0u; i < frame1.depth.size(); ++i) {
            BR_REQUIRE(std::abs(frame3.depth[i] - frame1.depth[i]) <= 1e-6f);
        }
    }

    // Frame 4 (Subset changed): tighter far plane culls chunks 2 and 4 -> both buckets rebuild
    // (Bucket 0 shrinks from 2 split draw batches down to 1) and culled footprints clear cleanly.
    cache.updateFrame(camSubset.viewProjection, eyeVis, &fogA);
    const pp::PlacedModelFrameCullStats st4 = cache.lastFrameStats();
    BR_REQUIRE(st4.visibleStaticChunks == 3u && st4.culledStaticChunks == 2u);
    BR_REQUIRE(st4.activeStaticBuckets == 2u && st4.activeStaticDrawBatches == 2u);
    BR_REQUIRE(st4.rebuiltStaticBuckets == 2u && st4.reusedStaticBuckets == 0u);
    BR_REQUIRE(st4.copiedStaticVerticesThisFrame == 12u &&
               st4.copiedStaticIndicesThisFrame == 18u);

    pp::d3d11::PlacedModelSubmitStats sub4{};
    const FrameReadback frame4 = renderCulledFrame(sub4, "vis cache frame 4 (subset changed)");
    BR_REQUIRE(sub4.batchesSubmitted == 2u && sub4.trianglesSubmitted == 6u);
    BR_EXPECT_RGB(frame4.pixel(64u, 64u), expectedFoggedRgb(kNearLeftRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 4 subset chunk 0 remains visible");
    BR_EXPECT_RGB(frame4.pixel(192u, 64u), expectedFoggedRgb(kNearRightRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 4 subset chunk 1 remains visible");
    BR_EXPECT_RGB(frame4.pixel(192u, 192u), kNearBotRightRgb, 1,
                  "Frame 4 subset chunk 3 remains visible");
    BR_EXPECT_RGB(frame4.pixel(64u, 192u), kBgRgb, 1,
                  "Frame 4 culled chunk 2 footprint clears after split-batch shrink");
    BR_EXPECT_RGB(frame4.pixel(128u, 128u), kBgRgb, 1,
                  "Frame 4 culled chunk 4 footprint clears");
    if (frame4.hasDepth) {
        BR_REQUIRE(frame4.depthAt(64u, 64u) < 1.f);
        BR_REQUIRE(frame4.depthAt(192u, 192u) < 1.f);
        BR_REQUIRE(frame4.depthAt(64u, 192u) == 1.f);
        BR_REQUIRE(frame4.depthAt(128u, 128u) == 1.f);
    }

    // Frame 5 -> Frame 6 (Hidden again -> mixed post-hidden return):
    // Bucket 0 subset changes ({0,1} -> {0,1,2}, rebuilds & re-expands to 2 split batches) while
    // Bucket 1 returns with identical subset ({3}, reuses across the hidden frame).
    cache.updateFrame(camHidden.viewProjection, eyeHidden, &fogHidden);
    const pp::PlacedModelFrameCullStats st5 = cache.lastFrameStats();
    BR_REQUIRE(st5.visibleStaticChunks == 0u && st5.activeStaticBuckets == 0u &&
               st5.activeStaticDrawBatches == 0u && st5.reusedStaticBuckets == 0u &&
               st5.rebuiltStaticBuckets == 0u &&
               st5.copiedStaticVerticesThisFrame == 0u &&
               st5.copiedStaticIndicesThisFrame == 0u);
    pp::d3d11::PlacedModelSubmitStats sub5{};
    const FrameReadback frame5 = renderCulledFrame(sub5, "vis cache frame 5 (hidden before mixed)");
    BR_REQUIRE(sub5.batchesSubmitted == 0u && sub5.trianglesSubmitted == 0u);
    expectFullClearFrame(frame5, "Frame 5 second hidden frame renders no stale geometry");

    cache.updateFrame(camMixed.viewProjection, eyeVis, &fogA);
    const pp::PlacedModelFrameCullStats st6 = cache.lastFrameStats();
    BR_REQUIRE(st6.visibleStaticChunks == 4u && st6.culledStaticChunks == 1u);
    BR_REQUIRE(st6.activeStaticBuckets == 2u && st6.activeStaticDrawBatches == 3u);
    BR_REQUIRE(st6.reusedStaticBuckets == 1u && st6.rebuiltStaticBuckets == 1u);
    BR_REQUIRE(st6.copiedStaticVerticesThisFrame == 12u &&
               st6.copiedStaticIndicesThisFrame == 18u);

    pp::d3d11::PlacedModelSubmitStats sub6{};
    const FrameReadback frame6 = renderCulledFrame(sub6, "vis cache frame 6 (post-hidden mixed)");
    BR_REQUIRE(sub6.batchesSubmitted == 3u && sub6.trianglesSubmitted == 8u);
    BR_EXPECT_RGB(frame6.pixel(64u, 64u), expectedFoggedRgb(kNearLeftRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 6 rebuilt bucket 0 chunk 0 visible");
    BR_EXPECT_RGB(frame6.pixel(192u, 64u), expectedFoggedRgb(kNearRightRgb, kPolicyFogColor, 0.10f), 3,
                  "Frame 6 rebuilt bucket 0 chunk 1 visible");
    BR_EXPECT_RGB(frame6.pixel(64u, 192u), expectedFoggedRgb(kFarLeftRgb, kPolicyFogColor, 0.50f), 3,
                  "Frame 6 rebuilt bucket 0 chunk 2 reappears on split slot 1");
    BR_EXPECT_RGB(frame6.pixel(192u, 192u), kNearBotRightRgb, 1,
                  "Frame 6 reused bucket 1 chunk 3 renders cleanly after hidden frame");
    BR_EXPECT_RGB(frame6.pixel(128u, 128u), kBgRgb, 1,
                  "Frame 6 culled chunk 4 remains absent");
    if (frame6.hasDepth) {
        BR_REQUIRE(frame6.depthAt(64u, 64u) < frame6.depthAt(64u, 192u));
        BR_REQUIRE(frame6.depthAt(64u, 192u) < 1.f);
        BR_REQUIRE(frame6.depthAt(192u, 192u) < 1.f);
        BR_REQUIRE(frame6.depthAt(128u, 128u) == 1.f);
    }
}

void testDynamicVertexPoseUpdatesReuseMeshStorageWarp(WarpHarness& harness) {
    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f});
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    auto makePoseCorners = [&](float centerX,
                               float centerY,
                               float depth,
                               float halfExtent) -> std::array<pp::Point, 4> {
        const pp::Point center = addScaled(
            addScaled(addScaled(eye, cam.basis.forward, depth), cam.basis.right, centerX),
            cam.basis.up, centerY);
        return {{
            addScaled(addScaled(center, cam.basis.right, -halfExtent), cam.basis.up, -halfExtent),
            addScaled(addScaled(center, cam.basis.right, +halfExtent), cam.basis.up, -halfExtent),
            addScaled(addScaled(center, cam.basis.right, +halfExtent), cam.basis.up, +halfExtent),
            addScaled(addScaled(center, cam.basis.right, -halfExtent), cam.basis.up, +halfExtent),
        }};
    };

    // Two disjoint screen-space poses with distinct depths (depth 50 at upper-left, depth 40 at lower-right).
    const std::array<pp::Point, 4> poseA = makePoseCorners(-25.f, +25.f, 50.f, 10.f);
    const std::array<pp::Point, 4> poseB = makePoseCorners(+20.f, -20.f, 40.f, 8.f);

    pp::DrawBatch mesh = makeWorldQuadBatch(poseA, kGeomRgb, cam.viewProjection, pp::FogParams{});
    const pp::SceneVertex* const vertexStorage = mesh.vertices.data();
    const std::uint32_t* const indexStorage = mesh.indices.data();

    auto applyPoseInPlace = [&](const std::array<pp::Point, 4>& corners) {
        BR_REQUIRE(mesh.vertices.size() == corners.size());
        for (std::size_t i = 0u; i < corners.size(); ++i) {
            mesh.vertices[i].position = corners[i];
        }
        BR_REQUIRE(mesh.vertices.data() == vertexStorage);
        BR_REQUIRE(mesh.indices.data() == indexStorage);
    };

    auto renderCurrentPose = [&](const char* label) -> FrameReadback {
        harness.clear();
        BR_REQUIRE_HR(harness.submit(target, mesh), label);
        return harness.readback();
    };

    // Frame 0: initial pose A appears at (64, 64); pose B footprint (192, 192) and center stay clear.
    const FrameReadback frameA = renderCurrentPose("submit(dynamic vertex pose A)");
    BR_EXPECT_RGB(frameA.pixel(64u, 64u), kGeomRgb, 1, "Pose A renders at upper-left footprint");
    BR_EXPECT_RGB(frameA.pixel(192u, 192u), kClearRgb, 1, "Pose A leaves lower-right footprint clear");
    BR_EXPECT_RGB(frameA.pixel(128u, 128u), kClearRgb, 1, "Pose A leaves center clear");
    if (frameA.hasDepth) {
        BR_REQUIRE(frameA.depthAt(64u, 64u) < 1.f);
        BR_REQUIRE(frameA.depthAt(192u, 192u) == 1.f);
    }

    // Frame 1: mutate vertex positions in place to pose B; moved geometry appears and pose A clears.
    applyPoseInPlace(poseB);
    const FrameReadback frameB = renderCurrentPose("submit(dynamic vertex pose B)");
    BR_EXPECT_RGB(frameB.pixel(192u, 192u), kGeomRgb, 1, "Pose B moved geometry appears at lower-right footprint");
    BR_EXPECT_RGB(frameB.pixel(64u, 64u), kClearRgb, 1, "Pose B clears previous upper-left footprint");
    BR_EXPECT_RGB(frameB.pixel(128u, 128u), kClearRgb, 1, "Pose B leaves center clear");
    if (frameA.hasDepth && frameB.hasDepth) {
        BR_REQUIRE(frameB.depthAt(192u, 192u) < frameA.depthAt(64u, 64u));
        BR_REQUIRE(frameB.depthAt(64u, 64u) == 1.f);
    }

    // Frame 2: mutate vertex positions in place back to pose A; previous footprint clears and frame matches frame 0.
    applyPoseInPlace(poseA);
    const FrameReadback frameReturn = renderCurrentPose("submit(dynamic vertex return to pose A)");
    BR_EXPECT_RGB(frameReturn.pixel(64u, 64u), kGeomRgb, 1, "Return pose restores upper-left footprint");
    BR_EXPECT_RGB(frameReturn.pixel(192u, 192u), kClearRgb, 1, "Return pose clears lower-right footprint");
    BR_REQUIRE(frameReturn.color == frameA.color);
    BR_REQUIRE(frameReturn.hasDepth == frameA.hasDepth);
    if (frameReturn.hasDepth) {
        BR_REQUIRE(frameReturn.depth == frameA.depth);
    }

    // Small -> Large -> Small sequence on a fresh D3D11Renderer (0 initial VB/IB capacity)
    // varying both vertex and index counts across initial allocation, buffer growth, and reuse.
    {
        pp::d3d11::D3D11Renderer growthRenderer;
        BR_REQUIRE_HR(growthRenderer.initialize(harness.device(), harness.context()),
                      "D3D11Renderer::initialize(dynamic mesh buffer growth)");

        auto isRgbNear = [](const Rgba8& actual, const Rgb8& expected, int maxChannelDiff) noexcept -> bool {
            return std::abs(static_cast<int>(actual[0]) - static_cast<int>(expected[0])) <= maxChannelDiff &&
                   std::abs(static_cast<int>(actual[1]) - static_cast<int>(expected[1])) <= maxChannelDiff &&
                   std::abs(static_cast<int>(actual[2]) - static_cast<int>(expected[2])) <= maxChannelDiff;
        };

        auto appendScreenQuad = [&](pp::DrawBatch& batch,
                                    std::uint32_t x0,
                                    std::uint32_t y0,
                                    std::uint32_t x1,
                                    std::uint32_t y1,
                                    float depth,
                                    const Rgb8& rgb) {
            const std::uint32_t baseVertex = static_cast<std::uint32_t>(batch.vertices.size());
            const std::array<pp::Point, 4> corners{{
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x0, y1),
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x1, y1),
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x1, y0),
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x0, y0),
            }};
            const std::array<std::array<float, 2>, 4> uvs{{
                {0.f, 1.f},
                {1.f, 1.f},
                {1.f, 0.f},
                {0.f, 0.f},
            }};
            for (std::size_t i = 0u; i < 4u; ++i) {
                pp::SceneVertex v{};
                v.position = corners[i];
                v.u = uvs[i][0];
                v.v = uvs[i][1];
                v.color = rgb;
                v.alpha = 255u;
                batch.vertices.push_back(v);
            }
            batch.indices.push_back(baseVertex + 0u);
            batch.indices.push_back(baseVertex + 1u);
            batch.indices.push_back(baseVertex + 2u);
            batch.indices.push_back(baseVertex + 0u);
            batch.indices.push_back(baseVertex + 2u);
            batch.indices.push_back(baseVertex + 3u);
        };

        auto appendScreenTriangle = [&](pp::DrawBatch& batch,
                                        std::uint32_t x0,
                                        std::uint32_t y0,
                                        std::uint32_t x1,
                                        std::uint32_t y1,
                                        std::uint32_t x2,
                                        std::uint32_t y2,
                                        float depth,
                                        const Rgb8& rgb) {
            const std::uint32_t baseVertex = static_cast<std::uint32_t>(batch.vertices.size());
            const std::array<pp::Point, 3> corners{{
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x0, y0),
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x1, y1),
                pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x2, y2),
            }};
            const std::array<std::array<float, 2>, 3> uvs{{
                {0.f, 1.f},
                {1.f, 1.f},
                {0.5f, 0.f},
            }};
            for (std::size_t i = 0u; i < 3u; ++i) {
                pp::SceneVertex v{};
                v.position = corners[i];
                v.u = uvs[i][0];
                v.v = uvs[i][1];
                v.color = rgb;
                v.alpha = 255u;
                batch.vertices.push_back(v);
            }
            batch.indices.push_back(baseVertex + 0u);
            batch.indices.push_back(baseVertex + 1u);
            batch.indices.push_back(baseVertex + 2u);
        };

        auto renderVaryingMesh = [&](const pp::DrawBatch& batch, const char* label) -> FrameReadback {
            harness.clear();
            BR_REQUIRE_HR(growthRenderer.submitBatch(target, batch, harness.whiteSrv()), label);
            return harness.readback();
        };

        pp::DrawBatch varyingMesh =
            makeWorldQuadBatch(poseA, kGeomRgb, cam.viewProjection, pp::FogParams{});

        // Step 1 (Small): 4 vertices, 6 indices (1 quad at [34, 45] x [34, 45], depth 50).
        varyingMesh.vertices.clear();
        varyingMesh.indices.clear();
        appendScreenQuad(varyingMesh, 34u, 34u, 45u, 45u, 50.f, kGeomRgb);
        BR_REQUIRE(varyingMesh.vertices.size() == 4u && varyingMesh.indices.size() == 6u);

        const FrameReadback frameSmall1 =
            renderVaryingMesh(varyingMesh, "submit(dynamic mesh small initial)");
        BR_EXPECT_RGB(frameSmall1.pixel(40u, 40u), kGeomRgb, 1,
                      "Initial small mesh renders at upper-left cell");
        BR_EXPECT_RGB(frameSmall1.pixel(247u, 250u), kClearRgb, 1,
                      "Initial small mesh leaves future last-triangle cell clear");
        BR_EXPECT_RGB(frameSmall1.pixel(128u, 132u), kClearRgb, 1,
                      "Initial small mesh leaves center cell clear");
        if (frameSmall1.hasDepth) {
            BR_REQUIRE(frameSmall1.depthAt(40u, 40u) < 1.f);
            BR_REQUIRE(frameSmall1.depthAt(247u, 250u) == 1.f);
        }
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                if (x >= 33u && x <= 46u && y >= 33u && y <= 46u) {
                    continue;
                }
                const Rgba8& px = frameSmall1.pixel(x, y);
                if (!isRgbNear(px, kClearRgb, 1)) {
                    BR_EXPECT_RGB(px, kClearRgb, 1,
                                  "Initial small mesh leaves outside pixels clear");
                }
                if (frameSmall1.hasDepth) {
                    BR_REQUIRE(frameSmall1.depthAt(x, y) == 1.f);
                }
            }
        }

        // Step 2 (Large): 1023 vertices, 1533 indices (255 quads at depth 60 + 1 final standalone
        // triangle at depth 45 in cell (15, 15)), forcing growth of both dynamic VB and IB.
        varyingMesh.vertices.clear();
        varyingMesh.indices.clear();
        for (std::uint32_t gy = 0u; gy < 16u; ++gy) {
            for (std::uint32_t gx = 0u; gx < 16u; ++gx) {
                if (gy == 15u && gx == 15u) {
                    appendScreenTriangle(
                        varyingMesh, 242u, 253u, 253u, 253u, 247u, 242u, 45.f, kAltGeomRgb);
                } else {
                    appendScreenQuad(
                        varyingMesh,
                        gx * 16u + 2u,
                        gy * 16u + 2u,
                        gx * 16u + 13u,
                        gy * 16u + 13u,
                        60.f,
                        kGeomRgb);
                }
            }
        }
        BR_REQUIRE(varyingMesh.vertices.size() == 1023u && varyingMesh.indices.size() == 1533u);
        const std::size_t grownVertexCapacity = varyingMesh.vertices.capacity();
        const std::size_t grownIndexCapacity = varyingMesh.indices.capacity();
        const pp::SceneVertex* const grownVertexStorage = varyingMesh.vertices.data();
        const std::uint32_t* const grownIndexStorage = varyingMesh.indices.data();

        const FrameReadback frameLarge =
            renderVaryingMesh(varyingMesh, "submit(dynamic mesh large growth)");
        for (std::uint32_t gy = 0u; gy < 16u; ++gy) {
            for (std::uint32_t gx = 0u; gx < 16u; ++gx) {
                if (gy == 15u && gx == 15u) {
                    continue;
                }
                const Rgba8& px = frameLarge.pixel(gx * 16u + 8u, gy * 16u + 8u);
                if (!isRgbNear(px, kGeomRgb, 1)) {
                    BR_EXPECT_RGB(px, kGeomRgb, 1,
                                  "Large grown mesh quad cell renders expected color");
                }
            }
        }
        BR_EXPECT_RGB(frameLarge.pixel(247u, 250u), kAltGeomRgb, 1,
                      "Large grown mesh renders final triangle at tail of grown VB/IB");
        BR_EXPECT_RGB(frameLarge.pixel(0u, 0u), kClearRgb, 1,
                      "Large grown mesh preserves top-left clear gutter");
        BR_EXPECT_RGB(frameLarge.pixel(15u, 15u), kClearRgb, 1,
                      "Large grown mesh preserves interior clear gutter");
        BR_EXPECT_RGB(frameLarge.pixel(240u, 240u), kClearRgb, 1,
                      "Large grown mesh preserves clear gutter beside final triangle");
        BR_EXPECT_RGB(frameLarge.pixel(242u, 242u), kClearRgb, 1,
                      "Large grown mesh leaves outside of final triangle clear");
        if (frameLarge.hasDepth) {
            BR_REQUIRE(frameLarge.depthAt(247u, 250u) < frameLarge.depthAt(8u, 8u));
            BR_REQUIRE(frameLarge.depthAt(8u, 8u) < 1.f);
            BR_REQUIRE(frameLarge.depthAt(0u, 0u) == 1.f);
        }

        // Step 3 (Small): shrink to 3 vertices, 3 indices (1 triangle at depth 35 in center),
        // reusing grown CPU storage and grown GPU VB/IB with zero stale geometry anywhere.
        varyingMesh.vertices.clear();
        varyingMesh.indices.clear();
        appendScreenTriangle(varyingMesh, 116u, 140u, 140u, 140u, 128u, 116u, 35.f, kAltGeomRgb);
        BR_REQUIRE(varyingMesh.vertices.size() == 3u && varyingMesh.indices.size() == 3u);
        BR_REQUIRE(varyingMesh.vertices.capacity() == grownVertexCapacity);
        BR_REQUIRE(varyingMesh.indices.capacity() == grownIndexCapacity);
        BR_REQUIRE(varyingMesh.vertices.data() == grownVertexStorage);
        BR_REQUIRE(varyingMesh.indices.data() == grownIndexStorage);

        const FrameReadback frameSmall2 =
            renderVaryingMesh(varyingMesh, "submit(dynamic mesh shrunk reuse)");
        BR_EXPECT_RGB(frameSmall2.pixel(128u, 132u), kAltGeomRgb, 1,
                      "Shrunk mesh renders active triangle on reused grown buffers");
        BR_EXPECT_RGB(frameSmall2.pixel(40u, 40u), kClearRgb, 1,
                      "Shrunk mesh clears initial small quad footprint");
        BR_EXPECT_RGB(frameSmall2.pixel(8u, 8u), kClearRgb, 1,
                      "Shrunk mesh clears large first quad footprint");
        BR_EXPECT_RGB(frameSmall2.pixel(232u, 248u), kClearRgb, 1,
                      "Shrunk mesh clears large penultimate quad footprint");
        BR_EXPECT_RGB(frameSmall2.pixel(247u, 250u), kClearRgb, 1,
                      "Shrunk mesh clears large final triangle footprint");
        if (frameSmall2.hasDepth) {
            if (frameLarge.hasDepth) {
                BR_REQUIRE(frameSmall2.depthAt(128u, 132u) < frameLarge.depthAt(247u, 250u));
            }
            BR_REQUIRE(frameSmall2.depthAt(128u, 132u) < 1.f);
            BR_REQUIRE(frameSmall2.depthAt(40u, 40u) == 1.f);
            BR_REQUIRE(frameSmall2.depthAt(247u, 250u) == 1.f);
        }

        std::size_t small2GeomPixels = 0u;
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const bool inSmall2Bounds =
                    (x >= 115u && x <= 141u && y >= 115u && y <= 141u);
                const Rgba8& px = frameSmall2.pixel(x, y);
                if (!inSmall2Bounds) {
                    if (!isRgbNear(px, kClearRgb, 1)) {
                        BR_EXPECT_RGB(px, kClearRgb, 1,
                                      "Shrunk mesh leaves no stale geometry outside active bounds");
                    }
                    if (frameSmall2.hasDepth) {
                        BR_REQUIRE(frameSmall2.depthAt(x, y) == 1.f);
                    }
                } else if (isRgbNear(px, kAltGeomRgb, 1)) {
                    ++small2GeomPixels;
                } else if (!isRgbNear(px, kClearRgb, 1)) {
                    BR_EXPECT_RGB(px, kClearRgb, 1,
                                  "Shrunk mesh leaves no stale geometry inside active bounds");
                }
            }
        }
        BR_REQUIRE(small2GeomPixels >= 240u && small2GeomPixels <= 340u);
    }
}

void testDynamicBufferGrowthAndShrinkReuse(WarpHarness& harness) {
    struct IaBufferUnbindGuard {
        ID3D11DeviceContext* context = nullptr;

        void unbind() const noexcept {
            if (!context) {
                return;
            }
            ID3D11Buffer* nullVb = nullptr;
            const UINT zeroStride = 0u;
            const UINT zeroOffset = 0u;
            context->IASetVertexBuffers(0u, 1u, &nullVb, &zeroStride, &zeroOffset);
            context->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0u);
        }

        ~IaBufferUnbindGuard() noexcept { unbind(); }
    };

    pp::d3d11::D3D11Renderer freshRenderer;
    static_assert(std::is_same_v<decltype(freshRenderer.uploadNanoseconds()), std::uint64_t>,
                  "D3D11Renderer::uploadNanoseconds must return uint64_t");
    static_assert(std::is_same_v<decltype(freshRenderer.uploadBytes()), std::uint64_t>,
                  "D3D11Renderer::uploadBytes must return uint64_t");
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);
    BR_REQUIRE_HR(freshRenderer.initialize(harness.device(), harness.context()),
                  "D3D11Renderer::initialize(dynamic buffer growth/shrink reuse)");
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);
    freshRenderer.setUploadTiming(false);
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);

    struct TimedReadback {
        FrameReadback frame;
        std::uint64_t nanoseconds = 0u;
    };
    auto measureReadback = [&]() -> TimedReadback {
        const auto start = std::chrono::steady_clock::now();
        FrameReadback frame = harness.readback();
        const auto end = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        return TimedReadback{
            std::move(frame),
            (elapsed > 0) ? static_cast<std::uint64_t>(elapsed) : 0u,
        };
    };

    std::vector<ComRef<ID3D11Buffer>> retainedVbs;
    std::vector<ComRef<ID3D11Buffer>> retainedIbs;
    IaBufferUnbindGuard iaGuard{harness.context()};
    iaGuard.unbind();

    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 500.f);
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    auto makeScreenQuadVertices = [&](std::uint32_t x0,
                                      std::uint32_t y0,
                                      std::uint32_t x1,
                                      std::uint32_t y1,
                                      float depth,
                                      const Rgb8& rgb) -> std::array<pp::SceneVertex, 4u> {
        const std::array<pp::Point, 4u> corners{{
            pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x0, y1),
            pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x1, y1),
            pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x1, y0),
            pixelCenterWorldOnDepthPlane(eye, cam.basis, depth, x0, y0),
        }};
        const std::array<std::array<float, 2u>, 4u> uvs{{
            {0.f, 1.f},
            {1.f, 1.f},
            {1.f, 0.f},
            {0.f, 0.f},
        }};
        std::array<pp::SceneVertex, 4u> verts{};
        for (std::size_t i = 0u; i < 4u; ++i) {
            verts[i].position = corners[i];
            verts[i].u = uvs[i][0];
            verts[i].v = uvs[i][1];
            verts[i].color = rgb;
            verts[i].alpha = 255u;
        }
        return verts;
    };

    const std::array<pp::SceneVertex, 4u> growQuadTemplate =
        makeScreenQuadVertices(24u, 24u, 48u, 48u, 50.f, kGeomRgb);
    const std::array<pp::SceneVertex, 4u> shrinkQuadTemplate =
        makeScreenQuadVertices(180u, 180u, 212u, 212u, 40.f, kAltGeomRgb);

    pp::DrawBatch batch{};
    batch.source = pp::BatchSourceKind::Custom;
    batch.texture = pp::TextureRef{1u, true, "synthetic_white"};
    batch.world = pp::identityMatrix();
    batch.viewProjection = cam.viewProjection;
    batch.fog = pp::FogParams{};
    batch.state.addressU = pp::AddressMode::Clamp;
    batch.state.addressV = pp::AddressMode::Clamp;
    batch.state.filter = pp::FilterMode::Point;
    batch.state.alpha = pp::AlphaMode::Opaque;
    batch.state.depth = pp::DepthMode::ReadWrite;
    batch.state.cull = pp::CullMode::None;
    batch.state.frontCounterClockwise = false;
    batch.state.colorOrder = pp::ColorChannelOrder::Rgb;
    batch.state.vertexColor = pp::VertexColorMode::ModulateRgb;

    auto populateQuads = [&](std::size_t quadCount,
                             const std::array<pp::SceneVertex, 4u>& quadTemplate) {
        batch.vertices.clear();
        batch.indices.clear();
        batch.vertices.reserve(quadCount * 4u);
        batch.indices.reserve(quadCount * 6u);
        for (std::size_t q = 0u; q < quadCount; ++q) {
            const std::uint32_t baseVertex = static_cast<std::uint32_t>(q * 4u);
            for (const pp::SceneVertex& v : quadTemplate) {
                batch.vertices.push_back(v);
            }
            batch.indices.push_back(baseVertex + 0u);
            batch.indices.push_back(baseVertex + 1u);
            batch.indices.push_back(baseVertex + 2u);
            batch.indices.push_back(baseVertex + 0u);
            batch.indices.push_back(baseVertex + 2u);
            batch.indices.push_back(baseVertex + 3u);
        }
    };

    auto containsBuffer = [](const std::vector<ComRef<ID3D11Buffer>>& refs,
                             const ID3D11Buffer* targetPtr) noexcept -> bool {
        for (const ComRef<ID3D11Buffer>& ref : refs) {
            if (ref.get() == targetPtr) {
                return true;
            }
        }
        return false;
    };

    constexpr std::size_t kGrowDrawCount = 16u;
    constexpr std::size_t kQuadsPerGrowStep = 64u;
    constexpr std::array<std::size_t, 4u> kShrinkQuadCounts{{512u, 256u, 64u, 1u}};

    ID3D11Buffer* activeVb = nullptr;
    ID3D11Buffer* activeIb = nullptr;
    UINT activeVbBytes = 0u;
    UINT activeIbBytes = 0u;

    std::size_t vbAllocations = 0u;
    std::size_t ibAllocations = 0u;
    std::size_t growVbReplacements = 0u;
    std::size_t growIbReplacements = 0u;
    std::size_t growVbReuses = 0u;
    std::size_t growIbReuses = 0u;
    std::size_t shrinkVbReplacements = 0u;
    std::size_t shrinkIbReplacements = 0u;
    std::size_t shrinkVbReuses = 0u;
    std::size_t shrinkIbReuses = 0u;

    std::size_t exactFitVbCap = 0u;
    std::size_t exactFitIbCap = 0u;
    std::size_t exactFitVbAllocations = 0u;
    std::size_t exactFitIbAllocations = 0u;
    std::size_t exactFitVbReplacements = 0u;
    std::size_t exactFitIbReplacements = 0u;

    std::uint64_t expectedGrowUploadBytes = 0u;
    std::uint64_t expectedShrinkUploadBytes = 0u;
    std::uint64_t prevUploadNs = 0u;

    freshRenderer.setUploadTiming(true);
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);

    auto submitAndObserve = [&](std::size_t quadCount,
                                const std::array<pp::SceneVertex, 4u>& quadTemplate,
                                bool isShrinkPhase,
                                const char* label) {
        populateQuads(quadCount, quadTemplate);
        const std::size_t requiredVbBytes = batch.vertices.size() * sizeof(pp::SceneVertex);
        const std::size_t requiredIbBytes = batch.indices.size() * sizeof(std::uint32_t);

        if (requiredVbBytes > exactFitVbCap) {
            if (exactFitVbAllocations > 0u) {
                ++exactFitVbReplacements;
            }
            ++exactFitVbAllocations;
            exactFitVbCap = requiredVbBytes;
        }
        if (requiredIbBytes > exactFitIbCap) {
            if (exactFitIbAllocations > 0u) {
                ++exactFitIbReplacements;
            }
            ++exactFitIbAllocations;
            exactFitIbCap = requiredIbBytes;
        }

        harness.clear();
        BR_REQUIRE_HR(freshRenderer.submitBatch(target, batch, harness.whiteSrv()), label);

        const std::uint64_t drawUploadBytes =
            static_cast<std::uint64_t>(requiredVbBytes) +
            static_cast<std::uint64_t>(requiredIbBytes);
        if (isShrinkPhase) {
            expectedShrinkUploadBytes += drawUploadBytes;
        } else {
            expectedGrowUploadBytes += drawUploadBytes;
        }
        const std::uint64_t observedUploadBytes = freshRenderer.uploadBytes();
        const std::uint64_t observedUploadNs = freshRenderer.uploadNanoseconds();
        BR_REQUIRE(observedUploadBytes == expectedGrowUploadBytes + expectedShrinkUploadBytes);
        BR_REQUIRE(observedUploadNs >= prevUploadNs);
        prevUploadNs = observedUploadNs;

        ComRef<ID3D11Buffer> boundVb;
        UINT vbStride = 0u;
        UINT vbOffset = 0u;
        harness.context()->IAGetVertexBuffers(0u, 1u, boundVb.put(), &vbStride, &vbOffset);
        BR_REQUIRE(boundVb.get() != nullptr);
        BR_REQUIRE(vbStride == static_cast<UINT>(sizeof(pp::SceneVertex)));
        BR_REQUIRE(vbOffset == 0u);

        D3D11_BUFFER_DESC vbDesc{};
        boundVb->GetDesc(&vbDesc);
        BR_REQUIRE(vbDesc.Usage == D3D11_USAGE_DYNAMIC);
        BR_REQUIRE((vbDesc.BindFlags & D3D11_BIND_VERTEX_BUFFER) != 0u);
        BR_REQUIRE(static_cast<std::size_t>(vbDesc.ByteWidth) >= requiredVbBytes);

        ComRef<ID3D11Buffer> boundIb;
        DXGI_FORMAT ibFormat = DXGI_FORMAT_UNKNOWN;
        UINT ibOffset = 0u;
        harness.context()->IAGetIndexBuffer(boundIb.put(), &ibFormat, &ibOffset);
        BR_REQUIRE(boundIb.get() != nullptr);
        BR_REQUIRE(ibFormat == DXGI_FORMAT_R32_UINT);
        BR_REQUIRE(ibOffset == 0u);

        D3D11_BUFFER_DESC ibDesc{};
        boundIb->GetDesc(&ibDesc);
        BR_REQUIRE(ibDesc.Usage == D3D11_USAGE_DYNAMIC);
        BR_REQUIRE((ibDesc.BindFlags & D3D11_BIND_INDEX_BUFFER) != 0u);
        BR_REQUIRE(static_cast<std::size_t>(ibDesc.ByteWidth) >= requiredIbBytes);

        if (!activeVb) {
            retainedVbs.push_back(boundVb);
            activeVb = boundVb.get();
            activeVbBytes = vbDesc.ByteWidth;
            vbAllocations = 1u;
        } else if (boundVb.get() != activeVb) {
            BR_REQUIRE(!containsBuffer(retainedVbs, boundVb.get()));
            BR_REQUIRE(vbDesc.ByteWidth > activeVbBytes);
            retainedVbs.push_back(boundVb);
            activeVb = boundVb.get();
            activeVbBytes = vbDesc.ByteWidth;
            ++vbAllocations;
            if (isShrinkPhase) {
                ++shrinkVbReplacements;
            } else {
                ++growVbReplacements;
            }
        } else {
            BR_REQUIRE(vbDesc.ByteWidth == activeVbBytes);
            if (isShrinkPhase) {
                ++shrinkVbReuses;
            } else {
                ++growVbReuses;
            }
        }

        if (!activeIb) {
            retainedIbs.push_back(boundIb);
            activeIb = boundIb.get();
            activeIbBytes = ibDesc.ByteWidth;
            ibAllocations = 1u;
        } else if (boundIb.get() != activeIb) {
            BR_REQUIRE(!containsBuffer(retainedIbs, boundIb.get()));
            BR_REQUIRE(ibDesc.ByteWidth > activeIbBytes);
            retainedIbs.push_back(boundIb);
            activeIb = boundIb.get();
            activeIbBytes = ibDesc.ByteWidth;
            ++ibAllocations;
            if (isShrinkPhase) {
                ++shrinkIbReplacements;
            } else {
                ++growIbReplacements;
            }
        } else {
            BR_REQUIRE(ibDesc.ByteWidth == activeIbBytes);
            if (isShrinkPhase) {
                ++shrinkIbReuses;
            } else {
                ++growIbReuses;
            }
        }
    };

    for (std::size_t step = 1u; step <= kGrowDrawCount; ++step) {
        submitAndObserve(step * kQuadsPerGrowStep, growQuadTemplate, false,
                         "submit(dynamic buffer incremental growth)");
    }
    const ID3D11Buffer* const peakVb = activeVb;
    const ID3D11Buffer* const peakIb = activeIb;
    const UINT peakVbBytes = activeVbBytes;
    const UINT peakIbBytes = activeIbBytes;
    const std::uint64_t growUploadBytes = freshRenderer.uploadBytes();
    const std::uint64_t growUploadNs = freshRenderer.uploadNanoseconds();
    BR_REQUIRE(growUploadBytes == expectedGrowUploadBytes);
    BR_REQUIRE(growUploadBytes > 0u);

    for (std::size_t shrinkQuads : kShrinkQuadCounts) {
        submitAndObserve(shrinkQuads, shrinkQuadTemplate, true,
                         "submit(dynamic buffer shrink reuse)");
        BR_REQUIRE(activeVb == peakVb && activeIb == peakIb);
    }

    const std::uint64_t growShrinkUploadBytes = freshRenderer.uploadBytes();
    const std::uint64_t growShrinkUploadNs = freshRenderer.uploadNanoseconds();
    BR_REQUIRE(growShrinkUploadBytes == expectedGrowUploadBytes + expectedShrinkUploadBytes);
    BR_REQUIRE(growShrinkUploadBytes > growUploadBytes);
    BR_REQUIRE(growShrinkUploadNs >= growUploadNs);
    const std::uint64_t shrinkUploadBytes = growShrinkUploadBytes - growUploadBytes;
    const std::uint64_t shrinkUploadNs = growShrinkUploadNs - growUploadNs;
    BR_REQUIRE(shrinkUploadBytes == expectedShrinkUploadBytes);

    const TimedReadback shrunkReadback = measureReadback();
    BR_REQUIRE(freshRenderer.uploadBytes() == growShrinkUploadBytes);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == growShrinkUploadNs);
    BR_EXPECT_RGB(shrunkReadback.frame.pixel(196u, 196u), kAltGeomRgb, 1,
                  "Shrunk draw renders active quad on reused dynamic buffers");
    BR_EXPECT_RGB(shrunkReadback.frame.pixel(36u, 36u), kClearRgb, 1,
                  "Shrunk draw clears prior growing-phase footprint");

    std::cout << "DynamicBufferGrowthReuse: growDraws=" << kGrowDrawCount
              << " shrinkDraws=" << kShrinkQuadCounts.size()
              << " vbReplacements=" << growVbReplacements
              << " (shrink=" << shrinkVbReplacements
              << ", allocs=" << vbAllocations
              << ", exactFitBaseline=" << exactFitVbReplacements
              << " replacements/" << exactFitVbAllocations << " allocs"
              << ", peakBytes=" << peakVbBytes << ")"
              << " ibReplacements=" << growIbReplacements
              << " (shrink=" << shrinkIbReplacements
              << ", allocs=" << ibAllocations
              << ", exactFitBaseline=" << exactFitIbReplacements
              << " replacements/" << exactFitIbAllocations << " allocs"
              << ", peakBytes=" << peakIbBytes << ")\n"
              << "DynamicBufferGrowthReuseUpload: growDraws=" << kGrowDrawCount
              << " shrinkDraws=" << kShrinkQuadCounts.size()
              << " growUploadBytes=" << growUploadBytes
              << " growUploadNs=" << growUploadNs
              << " shrinkUploadBytes=" << shrinkUploadBytes
              << " shrinkUploadNs=" << shrinkUploadNs
              << " totalUploadBytes=" << growShrinkUploadBytes
              << " totalUploadNs=" << growShrinkUploadNs
              << " readbackNs=" << shrunkReadback.nanoseconds << '\n'
              << std::flush;

    BR_REQUIRE(exactFitVbAllocations == kGrowDrawCount && exactFitIbAllocations == kGrowDrawCount);
    BR_REQUIRE(exactFitVbReplacements == kGrowDrawCount - 1u &&
               exactFitIbReplacements == kGrowDrawCount - 1u);
    BR_REQUIRE(vbAllocations == 1u + growVbReplacements &&
               ibAllocations == 1u + growIbReplacements);
    BR_REQUIRE(retainedVbs.size() == vbAllocations && retainedIbs.size() == ibAllocations);
    BR_REQUIRE(growVbReplacements > 0u && growIbReplacements > 0u);
    BR_REQUIRE(growVbReplacements < exactFitVbReplacements &&
               growIbReplacements < exactFitIbReplacements);
    BR_REQUIRE(growVbReplacements <= exactFitVbReplacements / 2u &&
               growIbReplacements <= exactFitIbReplacements / 2u);
    BR_REQUIRE(growVbReuses > 0u && growIbReuses > 0u);
    BR_REQUIRE(growVbReplacements + growVbReuses == kGrowDrawCount - 1u);
    BR_REQUIRE(growIbReplacements + growIbReuses == kGrowDrawCount - 1u);
    BR_REQUIRE(shrinkVbReplacements == 0u && shrinkIbReplacements == 0u);
    BR_REQUIRE(shrinkVbReuses == kShrinkQuadCounts.size() &&
               shrinkIbReuses == kShrinkQuadCounts.size());

    // Verify setUploadTiming(true) resets non-zero counters while staying enabled, and
    // setUploadTiming(false) resets counters and suppresses accumulation on subsequent draws.
    populateQuads(1u, shrinkQuadTemplate);
    const std::uint64_t singleQuadUploadBytes =
        static_cast<std::uint64_t>(batch.vertices.size() * sizeof(pp::SceneVertex)) +
        static_cast<std::uint64_t>(batch.indices.size() * sizeof(std::uint32_t));
    BR_REQUIRE(singleQuadUploadBytes > 0u);

    freshRenderer.setUploadTiming(true);
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);
    harness.clear();
    BR_REQUIRE_HR(freshRenderer.submitBatch(target, batch, harness.whiteSrv()),
                  "submit(dynamic buffer upload timing reset while enabled)");
    BR_REQUIRE(freshRenderer.uploadBytes() == singleQuadUploadBytes);

    freshRenderer.setUploadTiming(false);
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);
    harness.clear();
    BR_REQUIRE_HR(freshRenderer.submitBatch(target, batch, harness.whiteSrv()),
                  "submit(dynamic buffer upload timing disabled after reset)");
    BR_REQUIRE(freshRenderer.uploadBytes() == 0u);
    BR_REQUIRE(freshRenderer.uploadNanoseconds() == 0u);

    // Separate warmed mixed-size sequence: pre-warm a dedicated D3D11Renderer to peak size
    // while upload timing is default-disabled, then measure steady-state mixed-size CPU
    // uploads with zero VB/IB replacements separately from readback.
    {
        iaGuard.unbind();

        pp::d3d11::D3D11Renderer warmedRenderer;
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);
        BR_REQUIRE_HR(warmedRenderer.initialize(harness.device(), harness.context()),
                      "D3D11Renderer::initialize(dynamic buffer warmed mixed size)");
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);

        constexpr std::size_t kWarmupQuadCount = 1024u;
        constexpr std::array<std::size_t, 24u> kMixedQuadCounts{{
            1u, 1024u, 4u, 512u, 16u, 768u, 64u, 256u,
            2u, 1024u, 128u, 8u, 384u, 32u, 896u, 3u,
            512u, 12u, 1024u, 48u, 192u, 6u, 640u, 1u,
        }};

        populateQuads(kWarmupQuadCount, growQuadTemplate);
        const std::size_t warmupVbBytes = batch.vertices.size() * sizeof(pp::SceneVertex);
        const std::size_t warmupIbBytes = batch.indices.size() * sizeof(std::uint32_t);
        harness.clear();
        BR_REQUIRE_HR(warmedRenderer.submitBatch(target, batch, harness.whiteSrv()),
                      "submit(dynamic buffer warmed mixed-size warmup)");
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);

        ComRef<ID3D11Buffer> warmedVb;
        UINT warmedVbStride = 0u;
        UINT warmedVbOffset = 0u;
        harness.context()->IAGetVertexBuffers(0u, 1u, warmedVb.put(), &warmedVbStride, &warmedVbOffset);
        BR_REQUIRE(warmedVb.get() != nullptr);
        BR_REQUIRE(warmedVbStride == static_cast<UINT>(sizeof(pp::SceneVertex)));
        BR_REQUIRE(warmedVbOffset == 0u);
        D3D11_BUFFER_DESC warmedVbDesc{};
        warmedVb->GetDesc(&warmedVbDesc);
        BR_REQUIRE(warmedVbDesc.Usage == D3D11_USAGE_DYNAMIC);
        BR_REQUIRE((warmedVbDesc.BindFlags & D3D11_BIND_VERTEX_BUFFER) != 0u);
        BR_REQUIRE(static_cast<std::size_t>(warmedVbDesc.ByteWidth) >= warmupVbBytes);

        ComRef<ID3D11Buffer> warmedIb;
        DXGI_FORMAT warmedIbFormat = DXGI_FORMAT_UNKNOWN;
        UINT warmedIbOffset = 0u;
        harness.context()->IAGetIndexBuffer(warmedIb.put(), &warmedIbFormat, &warmedIbOffset);
        BR_REQUIRE(warmedIb.get() != nullptr);
        BR_REQUIRE(warmedIbFormat == DXGI_FORMAT_R32_UINT);
        BR_REQUIRE(warmedIbOffset == 0u);
        D3D11_BUFFER_DESC warmedIbDesc{};
        warmedIb->GetDesc(&warmedIbDesc);
        BR_REQUIRE(warmedIbDesc.Usage == D3D11_USAGE_DYNAMIC);
        BR_REQUIRE((warmedIbDesc.BindFlags & D3D11_BIND_INDEX_BUFFER) != 0u);
        BR_REQUIRE(static_cast<std::size_t>(warmedIbDesc.ByteWidth) >= warmupIbBytes);

        warmedRenderer.setUploadTiming(true);
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);

        std::uint64_t expectedMixedUploadBytes = 0u;
        std::uint64_t prevMixedUploadNs = 0u;
        std::size_t mixedVbReplacements = 0u;
        std::size_t mixedIbReplacements = 0u;
        std::size_t mixedVbReuses = 0u;
        std::size_t mixedIbReuses = 0u;

        for (std::size_t i = 0u; i < kMixedQuadCounts.size(); ++i) {
            const std::size_t quadCount = kMixedQuadCounts[i];
            BR_REQUIRE(quadCount <= kWarmupQuadCount);
            const bool isFinalDraw = (i + 1u == kMixedQuadCounts.size());
            populateQuads(quadCount, isFinalDraw ? shrinkQuadTemplate : growQuadTemplate);
            const std::size_t requiredVbBytes = batch.vertices.size() * sizeof(pp::SceneVertex);
            const std::size_t requiredIbBytes = batch.indices.size() * sizeof(std::uint32_t);

            harness.clear();
            BR_REQUIRE_HR(warmedRenderer.submitBatch(target, batch, harness.whiteSrv()),
                          "submit(dynamic buffer warmed mixed size)");

            expectedMixedUploadBytes +=
                static_cast<std::uint64_t>(requiredVbBytes) +
                static_cast<std::uint64_t>(requiredIbBytes);
            const std::uint64_t observedMixedBytes = warmedRenderer.uploadBytes();
            const std::uint64_t observedMixedNs = warmedRenderer.uploadNanoseconds();
            BR_REQUIRE(observedMixedBytes == expectedMixedUploadBytes);
            BR_REQUIRE(observedMixedNs >= prevMixedUploadNs);
            prevMixedUploadNs = observedMixedNs;

            ComRef<ID3D11Buffer> boundVb;
            UINT vbStride = 0u;
            UINT vbOffset = 0u;
            harness.context()->IAGetVertexBuffers(0u, 1u, boundVb.put(), &vbStride, &vbOffset);
            BR_REQUIRE(boundVb.get() != nullptr);
            BR_REQUIRE(vbStride == static_cast<UINT>(sizeof(pp::SceneVertex)));
            BR_REQUIRE(vbOffset == 0u);
            D3D11_BUFFER_DESC vbDesc{};
            boundVb->GetDesc(&vbDesc);
            BR_REQUIRE(vbDesc.Usage == D3D11_USAGE_DYNAMIC);
            BR_REQUIRE((vbDesc.BindFlags & D3D11_BIND_VERTEX_BUFFER) != 0u);
            BR_REQUIRE(static_cast<std::size_t>(vbDesc.ByteWidth) >= requiredVbBytes);
            if (boundVb.get() == warmedVb.get()) {
                BR_REQUIRE(vbDesc.ByteWidth == warmedVbDesc.ByteWidth);
                ++mixedVbReuses;
            } else {
                ++mixedVbReplacements;
            }

            ComRef<ID3D11Buffer> boundIb;
            DXGI_FORMAT ibFormat = DXGI_FORMAT_UNKNOWN;
            UINT ibOffset = 0u;
            harness.context()->IAGetIndexBuffer(boundIb.put(), &ibFormat, &ibOffset);
            BR_REQUIRE(boundIb.get() != nullptr);
            BR_REQUIRE(ibFormat == DXGI_FORMAT_R32_UINT);
            BR_REQUIRE(ibOffset == 0u);
            D3D11_BUFFER_DESC ibDesc{};
            boundIb->GetDesc(&ibDesc);
            BR_REQUIRE(ibDesc.Usage == D3D11_USAGE_DYNAMIC);
            BR_REQUIRE((ibDesc.BindFlags & D3D11_BIND_INDEX_BUFFER) != 0u);
            BR_REQUIRE(static_cast<std::size_t>(ibDesc.ByteWidth) >= requiredIbBytes);
            if (boundIb.get() == warmedIb.get()) {
                BR_REQUIRE(ibDesc.ByteWidth == warmedIbDesc.ByteWidth);
                ++mixedIbReuses;
            } else {
                ++mixedIbReplacements;
            }
        }

        const std::uint64_t mixedUploadBytes = warmedRenderer.uploadBytes();
        const std::uint64_t mixedUploadNs = warmedRenderer.uploadNanoseconds();
        BR_REQUIRE(mixedUploadBytes == expectedMixedUploadBytes);
        BR_REQUIRE(mixedUploadBytes > 0u);
        BR_REQUIRE(mixedVbReplacements == 0u && mixedIbReplacements == 0u);
        BR_REQUIRE(mixedVbReuses == kMixedQuadCounts.size() &&
                   mixedIbReuses == kMixedQuadCounts.size());

        const TimedReadback mixedReadback = measureReadback();
        BR_REQUIRE(warmedRenderer.uploadBytes() == mixedUploadBytes);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == mixedUploadNs);
        BR_EXPECT_RGB(mixedReadback.frame.pixel(196u, 196u), kAltGeomRgb, 1,
                      "Warmed mixed-size final draw renders active quad on reused buffers");
        BR_EXPECT_RGB(mixedReadback.frame.pixel(36u, 36u), kClearRgb, 1,
                      "Warmed mixed-size final draw clears prior mixed-size footprint");

        std::cout << "DynamicBufferWarmedMixedSize: draws=" << kMixedQuadCounts.size()
                  << " warmupQuads=" << kWarmupQuadCount
                  << " vbReplacements=" << mixedVbReplacements
                  << " (reuses=" << mixedVbReuses
                  << ", peakBytes=" << warmedVbDesc.ByteWidth << ")"
                  << " ibReplacements=" << mixedIbReplacements
                  << " (reuses=" << mixedIbReuses
                  << ", peakBytes=" << warmedIbDesc.ByteWidth << ")"
                  << " totalUploadBytes=" << mixedUploadBytes
                  << " totalUploadNs=" << mixedUploadNs
                  << " readbackNs=" << mixedReadback.nanoseconds << '\n'
                  << std::flush;

        warmedRenderer.setUploadTiming(false);
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);
        harness.clear();
        BR_REQUIRE_HR(warmedRenderer.submitBatch(target, batch, harness.whiteSrv()),
                      "submit(dynamic buffer warmed mixed-size disabled after sequence)");
        BR_REQUIRE(warmedRenderer.uploadBytes() == 0u);
        BR_REQUIRE(warmedRenderer.uploadNanoseconds() == 0u);
    }
}

void testPlacedModelGpuCacheInPlaceUpdateReuseAndDeviceSwitch(WarpHarness& harness) {
    constexpr std::uint32_t kMutableTexId = 1u;
    constexpr std::uint32_t kUnchangedTexId = 2u;
    constexpr Rgb8 kMutableRgb1{220u, 50u, 40u};
    constexpr Rgb8 kMutableRgb2{40u, 210u, 80u};
    constexpr Rgb8 kUnchangedRgb{45u, 110u, 230u};

    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 200.f);

    auto makePlacedQuad = [&](std::size_t placementIndex,
                              std::uint32_t textureId,
                              float centerX) -> pp::PlacedModelBatch {
        constexpr float kDepth = 40.f;
        constexpr float kHalf = 8.f;
        pp::PlacedModelBatch pmb{};
        pmb.placementIndex = placementIndex;
        pmb.modelAssetId = static_cast<std::uint32_t>(placementIndex + 1u);
        pmb.pass = pp::ModelRenderPass::Opaque;
        pmb.worldOrigin = pp::Point{centerX, 0.f, kDepth};
        pmb.materialFogEnabled = false;
        pmb.materialLit = false;
        pmb.usesAdditiveBlend = false;

        pp::DrawBatch& b = pmb.batch;
        b.source = pp::BatchSourceKind::Model;
        b.texture = pp::TextureRef{textureId, true, "gpu_cache_tex_" + std::to_string(textureId)};
        b.world = pp::identityMatrix();
        b.viewProjection = cam.viewProjection;
        b.fog = pp::FogParams{};
        b.state.addressU = pp::AddressMode::Clamp;
        b.state.addressV = pp::AddressMode::Clamp;
        b.state.filter = pp::FilterMode::Point;
        b.state.alpha = pp::AlphaMode::Opaque;
        b.state.alphaReference = 0.5f;
        b.state.depth = pp::DepthMode::ReadWrite;
        b.state.cull = pp::CullMode::None;
        b.state.frontCounterClockwise = false;
        b.state.colorOrder = pp::ColorChannelOrder::Rgb;
        b.state.vertexColor = pp::VertexColorMode::Ignore;

        const Rgb8 kWhite{255u, 255u, 255u};
        b.vertices = {
            pp::SceneVertex{pp::Point{centerX - kHalf, -kHalf, kDepth}, 0.f, 1.f, kWhite, 255u},
            pp::SceneVertex{pp::Point{centerX + kHalf, -kHalf, kDepth}, 1.f, 1.f, kWhite, 255u},
            pp::SceneVertex{pp::Point{centerX + kHalf, +kHalf, kDepth}, 1.f, 0.f, kWhite, 255u},
            pp::SceneVertex{pp::Point{centerX - kHalf, +kHalf, kDepth}, 0.f, 0.f, kWhite, 255u},
        };
        b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
        return pmb;
    };

    pp::PlacedModelScene scene{};
    {
        pp::ModelTextureRequest req0{};
        req0.textureId = kMutableTexId;
        req0.kind = pp::ModelTextureKind::SolidColorRgba8;
        req0.label = "gpu_cache_mutable_solid";
        req0.solidRgba = {kMutableRgb1[0], kMutableRgb1[1], kMutableRgb1[2], 255u};
        scene.textureRequests.push_back(std::move(req0));

        pp::ModelTextureRequest req1{};
        req1.textureId = kUnchangedTexId;
        req1.kind = pp::ModelTextureKind::SolidColorRgba8;
        req1.label = "gpu_cache_unchanged_solid";
        req1.solidRgba = {kUnchangedRgb[0], kUnchangedRgb[1], kUnchangedRgb[2], 255u};
        scene.textureRequests.push_back(std::move(req1));
    }
    scene.batches.push_back(makePlacedQuad(0u, kMutableTexId, -20.f));
    scene.batches.push_back(makePlacedQuad(1u, kUnchangedTexId, +20.f));

    auto srvDeviceOf = [](ID3D11ShaderResourceView* srv) noexcept -> ComRef<ID3D11Device> {
        ComRef<ID3D11Device> dev;
        if (srv) {
            srv->GetDevice(dev.put());
        }
        return dev;
    };

    auto renderSceneOn = [&](D3D11TestHarness& targetHarness,
                             const pp::d3d11::PlacedModelGpuCache& cache,
                             const char* label) -> FrameReadback {
        const pp::d3d11::OffscreenPassTarget target = targetHarness.makeBaseTarget();
        targetHarness.clear();
        pp::d3d11::PlacedModelSubmitStats submitStats{};
        BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                          targetHarness.renderer(), target, scene, cache,
                          pp::ModelPassFilter::OpaqueOnly, &submitStats, false),
                      label);
        BR_REQUIRE(submitStats.batchesSubmitted == 2u);
        BR_REQUIRE(submitStats.batchesSkippedMissingSrv == 0u);
        BR_REQUIRE(submitStats.batchesSkippedUnbound == 0u);
        BR_REQUIRE(submitStats.trianglesSubmitted == 4u);
        return targetHarness.readback();
    };

    D3D11TestHarness secondHarness;
    pp::d3d11::PlacedModelGpuCache gpuCache;

    // 1. Initial upload on device 1.
    const pp::d3d11::PlacedModelUploadStats up1 =
        gpuCache.uploadSceneTextures(harness.device(), scene);
    BR_REQUIRE(up1.requested == 2u && up1.failed == 0u &&
               up1.uploadedDeclaredMips == 2u && up1.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.size() == 2u);

    ID3D11ShaderResourceView* const srvMut1 = gpuCache.findSrv(kMutableTexId);
    ID3D11ShaderResourceView* const srvConst1 = gpuCache.findSrv(kUnchangedTexId);
    BR_REQUIRE(srvMut1 != nullptr && srvConst1 != nullptr && srvMut1 != srvConst1);
    const ComRef<ID3D11ShaderResourceView> retainedMut1 =
        ComRef<ID3D11ShaderResourceView>::fromBorrowed(srvMut1);
    const ComRef<ID3D11ShaderResourceView> retainedConst1 =
        ComRef<ID3D11ShaderResourceView>::fromBorrowed(srvConst1);
    BR_REQUIRE(srvDeviceOf(srvMut1).get() == harness.device());
    BR_REQUIRE(srvDeviceOf(srvConst1).get() == harness.device());

    const FrameReadback frame1 =
        renderSceneOn(harness, gpuCache, "submitPlacedModelPass(gpuCache initial)");
    BR_EXPECT_RGB(frame1.pixel(64u, 128u), kMutableRgb1, 1,
                  "Initial upload renders mutable texture color 1");
    BR_EXPECT_RGB(frame1.pixel(192u, 128u), kUnchangedRgb, 1,
                  "Initial upload renders unchanged texture color");
    BR_EXPECT_RGB(frame1.pixel(128u, 128u), kClearRgb, 1,
                  "Initial upload leaves center gutter clear");

    // 2. Unchanged repeat on device 1 without reset() must reuse the exact cached SRVs.
    const pp::d3d11::PlacedModelUploadStats upRepeat1 =
        gpuCache.uploadSceneTextures(harness.device(), scene);
    BR_REQUIRE(upRepeat1.requested == 2u && upRepeat1.failed == 0u &&
               upRepeat1.uploadedDeclaredMips == 2u && upRepeat1.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.size() == 2u);
    BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == srvMut1);
    BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConst1);

    const FrameReadback frameRepeat1 =
        renderSceneOn(harness, gpuCache, "submitPlacedModelPass(gpuCache unchanged repeat)");
    BR_EXPECT_RGB(frameRepeat1.pixel(64u, 128u), kMutableRgb1, 1,
                  "Unchanged repeat preserves mutable texture color 1");
    BR_EXPECT_RGB(frameRepeat1.pixel(192u, 128u), kUnchangedRgb, 1,
                  "Unchanged repeat preserves unchanged texture color");

    // 3. Same-key changed pixels in place on device 1 without reset() must replace only
    //    the mutated key's SRV, reuse the unchanged sibling SRV, and render updated pixels.
    scene.textureRequests[0].solidRgba = {kMutableRgb2[0], kMutableRgb2[1], kMutableRgb2[2], 255u};
    const pp::d3d11::PlacedModelUploadStats upUpdated =
        gpuCache.uploadSceneTextures(harness.device(), scene);
    BR_REQUIRE(upUpdated.requested == 2u && upUpdated.failed == 0u &&
               upUpdated.uploadedDeclaredMips == 2u && upUpdated.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.size() == 2u);

    ID3D11ShaderResourceView* const srvMut2 = gpuCache.findSrv(kMutableTexId);
    ID3D11ShaderResourceView* const srvConst2 = gpuCache.findSrv(kUnchangedTexId);
    BR_REQUIRE(srvMut2 != nullptr && srvMut2 != srvMut1);
    BR_REQUIRE(srvConst2 == srvConst1);
    const ComRef<ID3D11ShaderResourceView> retainedMut2 =
        ComRef<ID3D11ShaderResourceView>::fromBorrowed(srvMut2);
    BR_REQUIRE(srvDeviceOf(srvMut2).get() == harness.device());

    const FrameReadback frameUpdated =
        renderSceneOn(harness, gpuCache, "submitPlacedModelPass(gpuCache same-key changed pixels)");
    BR_EXPECT_RGB(frameUpdated.pixel(64u, 128u), kMutableRgb2, 1,
                  "Same-key in-place pixel change updates rendered color");
    BR_EXPECT_RGB(frameUpdated.pixel(192u, 128u), kUnchangedRgb, 1,
                  "Unchanged sibling texture stays intact after in-place update");
    BR_EXPECT_RGB(frameUpdated.pixel(128u, 128u), kClearRgb, 1,
                  "Center gutter stays clear after in-place update");

    const pp::d3d11::PlacedModelUploadStats upRepeatUpdated =
        gpuCache.uploadSceneTextures(harness.device(), scene);
    BR_REQUIRE(upRepeatUpdated.requested == 2u && upRepeatUpdated.failed == 0u &&
               upRepeatUpdated.uploadedDeclaredMips == 2u && upRepeatUpdated.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == srvMut2);
    BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConst1);

    // 4. Switching the same cache to a second D3D11 device without reset() must rebuild
    //    SRVs on the second device, render cleanly there, and reuse them on repeat upload.
    secondHarness.initialize(harness.deviceDiagnostics().requestedMode);
    BR_REQUIRE(secondHarness.device() != nullptr && secondHarness.device() != harness.device());

    const pp::d3d11::PlacedModelUploadStats upDev2 =
        gpuCache.uploadSceneTextures(secondHarness.device(), scene);
    BR_REQUIRE(upDev2.requested == 2u && upDev2.failed == 0u &&
               upDev2.uploadedDeclaredMips == 2u && upDev2.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.size() == 2u);

    ID3D11ShaderResourceView* const srvMutDev2 = gpuCache.findSrv(kMutableTexId);
    ID3D11ShaderResourceView* const srvConstDev2 = gpuCache.findSrv(kUnchangedTexId);
    BR_REQUIRE(srvMutDev2 != nullptr && srvConstDev2 != nullptr && srvMutDev2 != srvConstDev2);
    BR_REQUIRE(srvMutDev2 != srvMut1 && srvMutDev2 != srvMut2);
    BR_REQUIRE(srvConstDev2 != srvConst1);
    BR_REQUIRE(srvDeviceOf(srvMutDev2).get() == secondHarness.device());
    BR_REQUIRE(srvDeviceOf(srvConstDev2).get() == secondHarness.device());

    const FrameReadback frameDev2 =
        renderSceneOn(secondHarness, gpuCache, "submitPlacedModelPass(gpuCache second device)");
    BR_EXPECT_RGB(frameDev2.pixel(64u, 128u), kMutableRgb2, 1,
                  "Second device renders updated mutable texture color");
    BR_EXPECT_RGB(frameDev2.pixel(192u, 128u), kUnchangedRgb, 1,
                  "Second device renders unchanged texture color");
    BR_EXPECT_RGB(frameDev2.pixel(128u, 128u), kClearRgb, 1,
                  "Second device leaves center gutter clear");

    const pp::d3d11::PlacedModelUploadStats upDev2Repeat =
        gpuCache.uploadSceneTextures(secondHarness.device(), scene);
    BR_REQUIRE(upDev2Repeat.requested == 2u && upDev2Repeat.failed == 0u &&
               upDev2Repeat.uploadedDeclaredMips == 2u && upDev2Repeat.uploadedBaseOnly == 0u);
    BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == srvMutDev2);
    BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);
    BR_REQUIRE(srvDeviceOf(gpuCache.findSrv(kMutableTexId)).get() == secondHarness.device());

    // 5. Same-path StexFile lifecycle without reset(): initial upload, missing-source failed
    //    reload (must evict stale SRV and honor submitPlacedModelPass strict/skip contracts),
    //    then restoration at the exact same path (must recover with updated pixels and reuse
    //    on repeat) while keeping the unchanged sibling SRV intact throughout.
    {
        constexpr Rgb8 kStexRgb1{235u, 175u, 30u};
        constexpr Rgb8 kStexRgb2{30u, 200u, 210u};

        const ComRef<ID3D11ShaderResourceView> retainedMutDev2 =
            ComRef<ID3D11ShaderResourceView>::fromBorrowed(srvMutDev2);

        ScopedTempDir tmp("gpu_cache_stex");
        const std::filesystem::path stxPath = tmp.path() / "mutable_same_path.stx";
        writeSyntheticFile(
            stxPath,
            makeSyntheticSplitStex4x4Bytes("888", {}, kStexRgb1, 255u, kStexRgb1, 255u));

        pp::ModelTextureRequest fileReq{};
        fileReq.textureId = kMutableTexId;
        fileReq.kind = pp::ModelTextureKind::StexFile;
        fileReq.stxPath = stxPath;
        fileReq.label = "gpu_cache_mutable_stex";
        scene.textureRequests[0] = fileReq;

        // 5a. Initial same-key file upload replaces the solid-color SRV and keeps sibling SRV.
        const pp::d3d11::PlacedModelUploadStats upStex1 =
            gpuCache.uploadSceneTextures(secondHarness.device(), scene);
        BR_REQUIRE(upStex1.requested == 2u && upStex1.failed == 0u &&
                   upStex1.uploadedDeclaredMips == 2u && upStex1.uploadedBaseOnly == 0u);
        BR_REQUIRE(gpuCache.size() == 2u);

        const pp::d3d11::UploadedModelTexture* const entryStex1 = gpuCache.find(kMutableTexId);
        BR_REQUIRE(entryStex1 != nullptr && entryStex1->ok &&
                   entryStex1->width == 4u && entryStex1->height == 4u &&
                   entryStex1->mipCount == 1u);
        ID3D11ShaderResourceView* const srvStex1 = gpuCache.findSrv(kMutableTexId);
        BR_REQUIRE(srvStex1 != nullptr && srvStex1 == entryStex1->srv.get());
        BR_REQUIRE(srvStex1 != srvMutDev2 && srvStex1 != srvConstDev2);
        BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);
        BR_REQUIRE(srvDeviceOf(srvStex1).get() == secondHarness.device());
        const ComRef<ID3D11ShaderResourceView> retainedStex1 =
            ComRef<ID3D11ShaderResourceView>::fromBorrowed(srvStex1);

        const FrameReadback frameStex1 =
            renderSceneOn(secondHarness, gpuCache, "submitPlacedModelPass(gpuCache stex initial)");
        BR_EXPECT_RGB(frameStex1.pixel(64u, 128u), kStexRgb1, 1,
                      "Initial file-backed upload renders STEX color 1");
        BR_EXPECT_RGB(frameStex1.pixel(192u, 128u), kUnchangedRgb, 1,
                      "Unchanged sibling remains intact after file-backed upload");
        BR_EXPECT_RGB(frameStex1.pixel(128u, 128u), kClearRgb, 1,
                      "Center gutter stays clear after file-backed upload");

        // 5b. Remove source file at stxPath and reload same key without reset(): must fail
        //     cleanly, evict the stale SRV (findSrv == nullptr), preserve the unchanged sibling,
        //     reject strict submitPlacedModelPass(allowSkipMissingSrv=false) with E_INVALIDARG,
        //     and skip only the missing-SRV batch under allowSkipMissingSrv=true.
        std::error_code removeEc;
        BR_REQUIRE(std::filesystem::remove(stxPath, removeEc) && !removeEc);
        BR_REQUIRE(!std::filesystem::exists(stxPath, removeEc) && !removeEc);

        const pp::d3d11::PlacedModelUploadStats upMissing =
            gpuCache.uploadSceneTextures(secondHarness.device(), scene);
        BR_REQUIRE(upMissing.requested == 2u && upMissing.failed == 1u &&
                   upMissing.uploadedDeclaredMips == 1u && upMissing.uploadedBaseOnly == 0u);
        BR_REQUIRE(gpuCache.size() == 2u);
        const pp::d3d11::UploadedModelTexture* const entryMissing = gpuCache.find(kMutableTexId);
        BR_REQUIRE(entryMissing != nullptr && !entryMissing->ok &&
                   !entryMissing->srv && !entryMissing->errorDetail.empty());
        BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == nullptr);
        BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);

        const pp::d3d11::PlacedModelUploadStats upMissingRepeat =
            gpuCache.uploadSceneTextures(secondHarness.device(), scene);
        BR_REQUIRE(upMissingRepeat.requested == 2u && upMissingRepeat.failed == 1u &&
                   upMissingRepeat.uploadedDeclaredMips == 1u &&
                   upMissingRepeat.uploadedBaseOnly == 0u);
        BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == nullptr);
        BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);

        const pp::d3d11::OffscreenPassTarget target2 = secondHarness.makeBaseTarget();
        secondHarness.clear();
        pp::d3d11::PlacedModelSubmitStats strictStats{};
        BR_REQUIRE(pp::d3d11::submitPlacedModelPass(
                       secondHarness.renderer(), target2, scene, gpuCache,
                       pp::ModelPassFilter::OpaqueOnly, &strictStats, false) == E_INVALIDARG);
        BR_REQUIRE(strictStats.batchesSubmitted == 0u &&
                   strictStats.batchesSkippedMissingSrv == 0u &&
                   strictStats.batchesSkippedUnbound == 0u &&
                   strictStats.trianglesSubmitted == 0u);
        const FrameReadback frameStrictMissing = secondHarness.readback();
        BR_EXPECT_RGB(frameStrictMissing.pixel(64u, 128u), kClearRgb, 1,
                      "Strict submit after missing-source reload must not draw stale SRV");
        BR_EXPECT_RGB(frameStrictMissing.pixel(192u, 128u), kClearRgb, 1,
                      "Strict submit fails before drawing remaining batches");

        secondHarness.clear();
        pp::d3d11::PlacedModelSubmitStats skipStats{};
        BR_REQUIRE_HR(pp::d3d11::submitPlacedModelPass(
                          secondHarness.renderer(), target2, scene, gpuCache,
                          pp::ModelPassFilter::OpaqueOnly, &skipStats, true),
                      "submitPlacedModelPass(gpuCache missing source skip fallback)");
        BR_REQUIRE(skipStats.batchesSubmitted == 1u &&
                   skipStats.batchesSkippedMissingSrv == 1u &&
                   skipStats.batchesSkippedUnbound == 0u &&
                   skipStats.trianglesSubmitted == 2u);
        const FrameReadback frameSkipMissing = secondHarness.readback();
        BR_EXPECT_RGB(frameSkipMissing.pixel(64u, 128u), kClearRgb, 1,
                      "Skip fallback leaves missing-source quad clear with no stale SRV");
        BR_EXPECT_RGB(frameSkipMissing.pixel(192u, 128u), kUnchangedRgb, 1,
                      "Skip fallback still renders unchanged sibling quad");
        BR_EXPECT_RGB(frameSkipMissing.pixel(128u, 128u), kClearRgb, 1,
                      "Skip fallback leaves center gutter clear");

        // 5c. Restore a valid STEX at the exact same stxPath and re-upload without reset():
        //     must recover with a fresh SRV, render restored pixels, keep sibling SRV reused,
        //     and reuse the recovered SRV on repeat upload.
        writeSyntheticFile(
            stxPath,
            makeSyntheticSplitStex4x4Bytes("888", {}, kStexRgb2, 255u, kStexRgb2, 255u));

        const pp::d3d11::PlacedModelUploadStats upRecovered =
            gpuCache.uploadSceneTextures(secondHarness.device(), scene);
        BR_REQUIRE(upRecovered.requested == 2u && upRecovered.failed == 0u &&
                   upRecovered.uploadedDeclaredMips == 2u && upRecovered.uploadedBaseOnly == 0u);
        BR_REQUIRE(gpuCache.size() == 2u);

        const pp::d3d11::UploadedModelTexture* const entryRecovered = gpuCache.find(kMutableTexId);
        BR_REQUIRE(entryRecovered != nullptr && entryRecovered->ok &&
                   entryRecovered->errorDetail.empty() &&
                   entryRecovered->width == 4u && entryRecovered->height == 4u &&
                   entryRecovered->mipCount == 1u);
        ID3D11ShaderResourceView* const srvRecovered = gpuCache.findSrv(kMutableTexId);
        BR_REQUIRE(srvRecovered != nullptr && srvRecovered == entryRecovered->srv.get());
        BR_REQUIRE(srvRecovered != srvStex1 && srvRecovered != srvMutDev2 &&
                   srvRecovered != srvConstDev2);
        BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);
        BR_REQUIRE(srvDeviceOf(srvRecovered).get() == secondHarness.device());

        const FrameReadback frameRecovered =
            renderSceneOn(secondHarness, gpuCache, "submitPlacedModelPass(gpuCache stex recovered)");
        BR_EXPECT_RGB(frameRecovered.pixel(64u, 128u), kStexRgb2, 1,
                      "Same-path restoration recovers and renders updated STEX color 2");
        BR_EXPECT_RGB(frameRecovered.pixel(192u, 128u), kUnchangedRgb, 1,
                      "Unchanged sibling stays intact after same-path recovery");
        BR_EXPECT_RGB(frameRecovered.pixel(128u, 128u), kClearRgb, 1,
                      "Center gutter stays clear after same-path recovery");

        const pp::d3d11::PlacedModelUploadStats upRecoveredRepeat =
            gpuCache.uploadSceneTextures(secondHarness.device(), scene);
        BR_REQUIRE(upRecoveredRepeat.requested == 2u && upRecoveredRepeat.failed == 0u &&
                   upRecoveredRepeat.uploadedDeclaredMips == 2u &&
                   upRecoveredRepeat.uploadedBaseOnly == 0u);
        BR_REQUIRE(gpuCache.findSrv(kMutableTexId) == srvRecovered);
        BR_REQUIRE(gpuCache.findSrv(kUnchangedTexId) == srvConstDev2);
    }
}

void testConsecutiveAlternatingTargetsWithoutIntermediateReadback(WarpHarness& harness) {
    constexpr std::array<float, 4> kClearColorB{24.f / 255.f, 56.f / 255.f, 184.f / 255.f, 1.0f};
    constexpr Rgb8 kClearRgbB{24u, 56u, 184u};
    constexpr Rgb8 kStaleRgbA{240u, 30u, 30u};
    constexpr Rgb8 kStaleRgbB{245u, 140u, 20u};
    constexpr Rgb8 kFinalRgbA1{30u, 220u, 60u};
    constexpr Rgb8 kFinalRgbA2{240u, 220u, 40u};
    constexpr Rgb8 kFinalRgbB1{30u, 210u, 230u};
    constexpr Rgb8 kFinalRgbB2{175u, 245u, 130u};

    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    // Second offscreen RGBA8 color + D32F depth target on the same harness device.
    D3D11_TEXTURE2D_DESC colorDesc{};
    colorDesc.Width = kWidth;
    colorDesc.Height = kHeight;
    colorDesc.MipLevels = 1u;
    colorDesc.ArraySize = 1u;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1u;
    colorDesc.Usage = D3D11_USAGE_DEFAULT;
    colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

    ComRef<ID3D11Texture2D> colorTexB;
    BR_REQUIRE_HR(device->CreateTexture2D(&colorDesc, nullptr, colorTexB.put()),
                  "CreateTexture2D(alt colorB)");

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    rtvDesc.Format = colorDesc.Format;
    rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ComRef<ID3D11RenderTargetView> rtvB;
    BR_REQUIRE_HR(device->CreateRenderTargetView(colorTexB.get(), &rtvDesc, rtvB.put()),
                  "CreateRenderTargetView(alt rtvB)");

    D3D11_TEXTURE2D_DESC colorStagingDesc = colorDesc;
    colorStagingDesc.Usage = D3D11_USAGE_STAGING;
    colorStagingDesc.BindFlags = 0u;
    colorStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComRef<ID3D11Texture2D> colorStagingB;
    BR_REQUIRE_HR(device->CreateTexture2D(&colorStagingDesc, nullptr, colorStagingB.put()),
                  "CreateTexture2D(alt colorStagingB)");

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = kWidth;
    depthDesc.Height = kHeight;
    depthDesc.MipLevels = 1u;
    depthDesc.ArraySize = 1u;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1u;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ComRef<ID3D11Texture2D> depthTexB;
    BR_REQUIRE_HR(device->CreateTexture2D(&depthDesc, nullptr, depthTexB.put()),
                  "CreateTexture2D(alt depthB)");

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = depthDesc.Format;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    ComRef<ID3D11DepthStencilView> dsvB;
    BR_REQUIRE_HR(device->CreateDepthStencilView(depthTexB.get(), &dsvDesc, dsvB.put()),
                  "CreateDepthStencilView(alt dsvB)");

    const pp::d3d11::OffscreenPassTarget targetA = harness.makeBaseTarget();
    pp::d3d11::OffscreenPassTarget targetB = targetA;
    targetB.colorTarget = rtvB.get();
    targetB.depthTarget = dsvB.get();
    BR_REQUIRE(targetA.colorTarget != targetB.colorTarget &&
               targetA.depthTarget != targetB.depthTarget);

    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 200.f);

    auto makeNdcQuad = [&](float ndcCenterX,
                           float ndcCenterY,
                           float ndcHalf,
                           float depth,
                           const Rgb8& rgb) -> pp::DrawBatch {
        const pp::Point center = addScaled(
            addScaled(addScaled(eye, cam.basis.forward, depth),
                      cam.basis.right,
                      ndcCenterX * depth),
            cam.basis.up,
            ndcCenterY * depth);
        const float halfWorld = ndcHalf * depth;
        const std::array<pp::Point, 4> corners{{
            addScaled(addScaled(center, cam.basis.right, -halfWorld), cam.basis.up, -halfWorld),
            addScaled(addScaled(center, cam.basis.right, +halfWorld), cam.basis.up, -halfWorld),
            addScaled(addScaled(center, cam.basis.right, +halfWorld), cam.basis.up, +halfWorld),
            addScaled(addScaled(center, cam.basis.right, -halfWorld), cam.basis.up, +halfWorld),
        }};
        return makeWorldQuadBatch(corners, rgb, cam.viewProjection, pp::FogParams{});
    };

    auto clearTargetB = [&](const std::array<float, 4>& clearRgba, float clearDepth = 1.0f) {
        context->ClearRenderTargetView(rtvB.get(), clearRgba.data());
        context->ClearDepthStencilView(dsvB.get(), D3D11_CLEAR_DEPTH, clearDepth, 0u);
    };

    // Larger, closer quads (depth 30) that must be wiped in both color and depth by re-clears.
    const pp::DrawBatch staleQuadA = makeNdcQuad(-0.5f, +0.5f, 0.25f, 30.f, kStaleRgbA);
    const pp::DrawBatch staleQuadB = makeNdcQuad(+0.5f, +0.5f, 0.25f, 30.f, kStaleRgbB);
    // Smaller, farther quads (depth 40) drawn across alternating A/B passes without readback/Flush.
    const pp::DrawBatch quadA1 = makeNdcQuad(-0.5f, +0.5f, 0.125f, 40.f, kFinalRgbA1);
    const pp::DrawBatch quadB1 = makeNdcQuad(+0.5f, +0.5f, 0.125f, 40.f, kFinalRgbB1);
    const pp::DrawBatch quadA2 = makeNdcQuad(+0.5f, -0.5f, 0.125f, 40.f, kFinalRgbA2);
    const pp::DrawBatch quadB2 = makeNdcQuad(-0.5f, -0.5f, 0.125f, 40.f, kFinalRgbB2);

    // Issue six consecutive alternating submissions across A and B with interleaved clears,
    // no intermediate readbacks, and no explicit ID3D11DeviceContext::Flush().
    harness.clear(kClearColor);
    BR_REQUIRE_HR(harness.submit(targetA, staleQuadA), "submit(consecutive alt A1 stale)");

    clearTargetB(kClearColorB);
    BR_REQUIRE_HR(harness.submit(targetB, staleQuadB), "submit(consecutive alt B1 stale)");

    harness.clear(kClearColor);
    BR_REQUIRE_HR(harness.submit(targetA, quadA1), "submit(consecutive alt A2 after clear)");

    clearTargetB(kClearColorB);
    BR_REQUIRE_HR(harness.submit(targetB, quadB1), "submit(consecutive alt B2 after clear)");

    BR_REQUIRE_HR(harness.submit(targetA, quadA2), "submit(consecutive alt A3 preserve)");
    BR_REQUIRE_HR(harness.submit(targetB, quadB2), "submit(consecutive alt B3 preserve)");

    // Read back both targets only after the entire consecutive sequence completes.
    const FrameReadback frameA = harness.readback();

    FrameReadback frameB{};
    frameB.color.resize(static_cast<std::size_t>(kWidth) * kHeight);
    context->CopyResource(colorStagingB.get(), colorTexB.get());
    D3D11_MAPPED_SUBRESOURCE mappedB{};
    BR_REQUIRE_HR(context->Map(colorStagingB.get(), 0u, D3D11_MAP_READ, 0u, &mappedB),
                  "Map(alt colorStagingB)");
    {
        MappedResourceGuard guard(context, colorStagingB.get(), 0u);
        BR_REQUIRE(mappedB.pData != nullptr);
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            const auto* row =
                static_cast<const std::uint8_t*>(mappedB.pData) +
                static_cast<std::size_t>(y) * mappedB.RowPitch;
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const std::size_t src = static_cast<std::size_t>(x) * 4u;
                frameB.color[static_cast<std::size_t>(y) * kWidth + x] = {
                    row[src + 0u],
                    row[src + 1u],
                    row[src + 2u],
                    row[src + 3u],
                };
            }
        }
    }

    // Verify Target A: post-clear draws preserved, stale draw wiped, Target B draws absent.
    BR_EXPECT_RGB(frameA.pixel(64u, 64u), kFinalRgbA1, 1,
                  "Target A top-left preserves quadA1 after clear and alternating switches");
    BR_EXPECT_RGB(frameA.pixel(40u, 40u), kClearRgb, 1,
                  "Target A clears staleQuadA footprint without leaking prior pass");
    BR_EXPECT_RGB(frameA.pixel(192u, 192u), kFinalRgbA2, 1,
                  "Target A bottom-right preserves quadA2 after switching back without clear");
    BR_EXPECT_RGB(frameA.pixel(192u, 64u), kClearRgb, 1,
                  "Target A top-right unaffected by Target B quadB1");
    BR_EXPECT_RGB(frameA.pixel(64u, 192u), kClearRgb, 1,
                  "Target A bottom-left unaffected by Target B quadB2");
    BR_EXPECT_RGB(frameA.pixel(128u, 128u), kClearRgb, 1,
                  "Target A center remains at Target A clear color");
    if (frameA.hasDepth) {
        BR_REQUIRE(frameA.depthAt(64u, 64u) < 1.f);
        BR_REQUIRE(frameA.depthAt(192u, 192u) < 1.f);
        BR_REQUIRE(std::abs(frameA.depthAt(40u, 40u) - 1.f) < 1e-6f);
        BR_REQUIRE(std::abs(frameA.depthAt(128u, 128u) - 1.f) < 1e-6f);
    }

    // Verify Target B: post-clear draws preserved, stale draw wiped, Target A draws absent.
    BR_EXPECT_RGB(frameB.pixel(192u, 64u), kFinalRgbB1, 1,
                  "Target B top-right preserves quadB1 after clear and alternating switches");
    BR_EXPECT_RGB(frameB.pixel(216u, 40u), kClearRgbB, 1,
                  "Target B clears staleQuadB footprint without leaking prior pass");
    BR_EXPECT_RGB(frameB.pixel(64u, 192u), kFinalRgbB2, 1,
                  "Target B bottom-left preserves quadB2 after switching back without clear");
    BR_EXPECT_RGB(frameB.pixel(64u, 64u), kClearRgbB, 1,
                  "Target B top-left unaffected by Target A quadA1");
    BR_EXPECT_RGB(frameB.pixel(192u, 192u), kClearRgbB, 1,
                  "Target B bottom-right unaffected by Target A quadA2");
    BR_EXPECT_RGB(frameB.pixel(128u, 128u), kClearRgbB, 1,
                  "Target B center remains at Target B clear color");
}

void testOffscreenTargetResizeAndReadbackResourceSafety(WarpHarness& harness) {
    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    struct SizedReadback {
        std::uint32_t width = 0u;
        std::uint32_t height = 0u;
        std::vector<Rgba8> color;

        const Rgba8& pixel(std::uint32_t x, std::uint32_t y) const {
            BR_REQUIRE(x < width && y < height);
            return color[static_cast<std::size_t>(y) * width + x];
        }
    };

    auto readbackTexture2DSubresource = [&](ID3D11Texture2D* srcTex,
                                            UINT srcSubresource,
                                            ID3D11Texture2D* stagingTex,
                                            std::uint32_t width,
                                            std::uint32_t height,
                                            const char* mapLabel) -> SizedReadback {
        SizedReadback out{};
        out.width = width;
        out.height = height;
        out.color.resize(static_cast<std::size_t>(width) * height);

        if (srcSubresource == 0u) {
            context->CopyResource(stagingTex, srcTex);
        } else {
            context->CopySubresourceRegion(stagingTex, 0u, 0u, 0u, 0u, srcTex, srcSubresource, nullptr);
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        BR_REQUIRE_HR(context->Map(stagingTex, 0u, D3D11_MAP_READ, 0u, &mapped), mapLabel);
        MappedResourceGuard guard(context, stagingTex, 0u);
        BR_REQUIRE(mapped.pData != nullptr);
        for (std::uint32_t y = 0u; y < height; ++y) {
            const auto* row =
                static_cast<const std::uint8_t*>(mapped.pData) +
                static_cast<std::size_t>(y) * mapped.RowPitch;
            for (std::uint32_t x = 0u; x < width; ++x) {
                const std::size_t src = static_cast<std::size_t>(x) * 4u;
                out.color[static_cast<std::size_t>(y) * width + x] = {
                    row[src + 0u],
                    row[src + 1u],
                    row[src + 2u],
                    row[src + 3u],
                };
            }
        }
        return out;
    };

    struct ResizableOffscreenTarget {
        std::uint32_t width = 0u;
        std::uint32_t height = 0u;
        ComRef<ID3D11Texture2D> colorTex;
        ComRef<ID3D11RenderTargetView> rtv;
        ComRef<ID3D11ShaderResourceView> colorSrv;
        ComRef<ID3D11Texture2D> colorStaging;
        ComRef<ID3D11Texture2D> depthTex;
        ComRef<ID3D11DepthStencilView> dsv;

        void reset() noexcept {
            dsv.reset();
            depthTex.reset();
            colorStaging.reset();
            colorSrv.reset();
            rtv.reset();
            colorTex.reset();
            width = 0u;
            height = 0u;
        }

        void resize(ID3D11Device* dev, std::uint32_t newWidth, std::uint32_t newHeight) {
            reset();
            width = newWidth;
            height = newHeight;

            D3D11_TEXTURE2D_DESC colorDesc{};
            colorDesc.Width = newWidth;
            colorDesc.Height = newHeight;
            colorDesc.MipLevels = 1u;
            colorDesc.ArraySize = 1u;
            colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            colorDesc.SampleDesc.Count = 1u;
            colorDesc.Usage = D3D11_USAGE_DEFAULT;
            colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            BR_REQUIRE_HR(dev->CreateTexture2D(&colorDesc, nullptr, colorTex.put()),
                          "CreateTexture2D(resizable color)");

            D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
            rtvDesc.Format = colorDesc.Format;
            rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            BR_REQUIRE_HR(dev->CreateRenderTargetView(colorTex.get(), &rtvDesc, rtv.put()),
                          "CreateRenderTargetView(resizable color)");

            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = colorDesc.Format;
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1u;
            BR_REQUIRE_HR(dev->CreateShaderResourceView(colorTex.get(), &srvDesc, colorSrv.put()),
                          "CreateShaderResourceView(resizable color)");

            D3D11_TEXTURE2D_DESC stagingDesc = colorDesc;
            stagingDesc.Usage = D3D11_USAGE_STAGING;
            stagingDesc.BindFlags = 0u;
            stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            BR_REQUIRE_HR(dev->CreateTexture2D(&stagingDesc, nullptr, colorStaging.put()),
                          "CreateTexture2D(resizable colorStaging)");

            D3D11_TEXTURE2D_DESC depthDesc{};
            depthDesc.Width = newWidth;
            depthDesc.Height = newHeight;
            depthDesc.MipLevels = 1u;
            depthDesc.ArraySize = 1u;
            depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
            depthDesc.SampleDesc.Count = 1u;
            depthDesc.Usage = D3D11_USAGE_DEFAULT;
            depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            BR_REQUIRE_HR(dev->CreateTexture2D(&depthDesc, nullptr, depthTex.put()),
                          "CreateTexture2D(resizable depth)");

            D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
            dsvDesc.Format = depthDesc.Format;
            dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            BR_REQUIRE_HR(dev->CreateDepthStencilView(depthTex.get(), &dsvDesc, dsv.put()),
                          "CreateDepthStencilView(resizable depth)");
        }

        void clear(ID3D11DeviceContext* ctx,
                   const std::array<float, 4>& rgba,
                   float depth = 1.0f) const noexcept {
            ctx->ClearRenderTargetView(rtv.get(), rgba.data());
            ctx->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, depth, 0u);
        }

        pp::d3d11::OffscreenPassTarget makeTarget() const noexcept {
            pp::d3d11::OffscreenPassTarget target{};
            target.colorTarget = rtv.get();
            target.depthTarget = dsv.get();
            target.viewport = pp::Viewport{
                0.f,
                0.f,
                static_cast<float>(width),
                static_cast<float>(height),
                0.f,
                1.f,
            };
            return target;
        }
    };

    auto requireNoCallerBindingsOnContext = [&]() {
        ComRef<ID3D11RenderTargetView> boundRtv;
        ComRef<ID3D11DepthStencilView> boundDsv;
        context->OMGetRenderTargets(1u, boundRtv.put(), boundDsv.put());
        BR_REQUIRE(!boundRtv && !boundDsv);

        ID3D11ShaderResourceView* rawSrvs[3] = {nullptr, nullptr, nullptr};
        context->PSGetShaderResources(0u, 3u, rawSrvs);
        for (ID3D11ShaderResourceView* raw : rawSrvs) {
            ComRef<ID3D11ShaderResourceView> owned;
            if (raw) {
                owned = ComRef<ID3D11ShaderResourceView>::fromBorrowed(raw);
                raw->Release();
            }
            BR_REQUIRE(!owned);
        }
    };

    auto makeSizedCamera = [](std::uint32_t width, std::uint32_t height) -> pp::CameraMatrices {
        pp::CameraPose pose{};
        pose.eye = pp::Point{0.f, 0.f, 0.f};
        pose.lookDirection = pp::Point{0.f, 0.f, 1.f};
        pose.up = pp::Point{0.f, 1.f, 0.f};
        pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        pp::PerspectiveParams persp{};
        persp.verticalFovRadians = static_cast<float>(kPi * 0.5);
        persp.aspectRatio = static_cast<float>(width) / static_cast<float>(height);
        persp.nearPlane = 1.f;
        persp.farPlane = 200.f;
        persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
        return pp::buildCameraMatrices(pose, persp);
    };

    auto makeCenteredFracQuad = [&](std::uint32_t width,
                                    std::uint32_t height,
                                    float depth,
                                    float ndcHalfFrac,
                                    const Rgb8& rgb) -> pp::DrawBatch {
        const pp::CameraMatrices cam = makeSizedCamera(width, height);
        const float aspect = static_cast<float>(width) / static_cast<float>(height);
        const float halfH = depth * ndcHalfFrac;
        const float halfW = halfH * aspect;
        return makeCameraFacingQuad(
            pp::Point{0.f, 0.f, 0.f}, cam, depth, halfW, halfH, rgb, pp::FogParams{});
    };

    // Part 1: Full offscreen render target resize & readback lifecycle across square, shrunk
    // non-square, and grown non-square targets with immediate post-draw context unbind checks.
    {
        struct ResizeStep {
            std::uint32_t width = 0u;
            std::uint32_t height = 0u;
            std::array<float, 4> clearColor{};
            Rgb8 clearRgb{};
        };
        const std::array<ResizeStep, 3u> steps{{
            {256u, 256u, kClearColor, kClearRgb},
            {128u, 96u, {20.f / 255.f, 90.f / 255.f, 180.f / 255.f, 1.f}, {20u, 90u, 180u}},
            {320u, 180u, {35.f / 255.f, 145.f / 255.f, 75.f / 255.f, 1.f}, {35u, 145u, 75u}},
        }};

        ResizableOffscreenTarget resizable;
        for (const ResizeStep& step : steps) {
            resizable.resize(device, step.width, step.height);
            resizable.clear(context, step.clearColor, 1.0f);

            const pp::d3d11::OffscreenPassTarget target = resizable.makeTarget();
            const pp::DrawBatch farQuad =
                makeCenteredFracQuad(step.width, step.height, 60.f, 0.50f, kGeomRgb);
            const pp::DrawBatch nearQuad =
                makeCenteredFracQuad(step.width, step.height, 30.f, 0.20f, kAltGeomRgb);

            BR_REQUIRE_HR(harness.submit(target, farQuad), "submit(resizable far quad)");
            requireNoCallerBindingsOnContext();
            BR_REQUIRE_HR(harness.submit(target, nearQuad), "submit(resizable near quad)");
            requireNoCallerBindingsOnContext();

            const SizedReadback frame = readbackTexture2DSubresource(
                resizable.colorTex.get(), 0u, resizable.colorStaging.get(),
                step.width, step.height, "Map(resizable colorStaging)");
            BR_EXPECT_RGB(frame.pixel(step.width / 2u, step.height / 2u), kAltGeomRgb, 1,
                          "Resized offscreen target renders near quad at center");
            BR_EXPECT_RGB(frame.pixel((step.width * 3u) / 8u, step.height / 2u), kGeomRgb, 1,
                          "Resized offscreen target renders far quad around near quad");
            BR_EXPECT_RGB(frame.pixel(4u, 4u), step.clearRgb, 1,
                          "Resized offscreen target preserves outer clear margin");
        }
        resizable.reset();
    }

    // Dedicated renderer with upload timing enabled to prove rejected resource-safety calls
    // perform zero dynamic buffer uploads and leave target pixels untouched.
    pp::d3d11::D3D11Renderer strictRenderer;
    BR_REQUIRE_HR(strictRenderer.initialize(device, context),
                  "D3D11Renderer::initialize(resource safety)");

    ResizableOffscreenTarget targetA;
    ResizableOffscreenTarget targetB;
    targetA.resize(device, 160u, 120u);
    targetB.resize(device, 96u, 64u);

    constexpr std::array<float, 4> kClearColorA{24.f / 255.f, 64.f / 255.f, 160.f / 255.f, 1.f};
    constexpr Rgb8 kClearRgbA{24u, 64u, 160u};
    constexpr std::array<float, 4> kClearColorB{140.f / 255.f, 40.f / 255.f, 110.f / 255.f, 1.f};
    constexpr Rgb8 kClearRgbB{140u, 40u, 110u};

    // Part 2: Mismatched RTV vs DSV shapes (partial resize, mip-slice size mismatch, MSAA mismatch)
    // must be rejected with E_INVALIDARG before uploads or draws, while DepthMode::Disabled remains valid.
    {
        targetA.clear(context, kClearColorA, 1.0f);
        targetB.clear(context, kClearColorB, 1.0f);

        // 2a. Resized color (96x64) paired with stale depth (160x120) under DepthMode::ReadWrite.
        {
            pp::d3d11::OffscreenPassTarget badTarget = targetB.makeTarget();
            badTarget.depthTarget = targetA.dsv.get();
            const pp::DrawBatch quad = makeCenteredFracQuad(96u, 64u, 40.f, 0.6f, kGeomRgb);

            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.submitBatch(badTarget, quad, harness.whiteSrv()) == E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
            requireNoCallerBindingsOnContext();

            const SizedReadback frameB = readbackTexture2DSubresource(
                targetB.colorTex.get(), 0u, targetB.colorStaging.get(), 96u, 64u, "Map(2a colorB)");
            BR_EXPECT_RGB(frameB.pixel(48u, 32u), kClearRgbB, 1,
                          "Partial-resize colorB/depthA mismatch leaves colorB untouched");
        }

        // 2b. Unresized color (160x120) paired with resized depth (96x64) under DepthMode::ReadOnly.
        {
            pp::d3d11::OffscreenPassTarget badTarget = targetA.makeTarget();
            badTarget.depthTarget = targetB.dsv.get();
            pp::DrawBatch quad = makeCenteredFracQuad(160u, 120u, 40.f, 0.6f, kGeomRgb);
            quad.state.depth = pp::DepthMode::ReadOnly;

            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.submitBatch(badTarget, quad, harness.whiteSrv()) == E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
            requireNoCallerBindingsOnContext();

            const SizedReadback frameA = readbackTexture2DSubresource(
                targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(2b colorA)");
            BR_EXPECT_RGB(frameA.pixel(80u, 60u), kClearRgbA, 1,
                          "Partial-resize colorA/depthB mismatch leaves colorA untouched");
        }

        // 2c. Mip-slice dimension mismatch: 128x128 mip-1 RTV (64x64) vs 128x128 mip-0 DSV (128x128)
        //     must fail, while pairing with a matching 64x64 DSV must succeed.
        {
            D3D11_TEXTURE2D_DESC mipColorDesc{};
            mipColorDesc.Width = 128u;
            mipColorDesc.Height = 128u;
            mipColorDesc.MipLevels = 2u;
            mipColorDesc.ArraySize = 1u;
            mipColorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            mipColorDesc.SampleDesc.Count = 1u;
            mipColorDesc.Usage = D3D11_USAGE_DEFAULT;
            mipColorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            ComRef<ID3D11Texture2D> mipColorTex;
            BR_REQUIRE_HR(device->CreateTexture2D(&mipColorDesc, nullptr, mipColorTex.put()),
                          "CreateTexture2D(2-mip color)");

            D3D11_RENDER_TARGET_VIEW_DESC mip1RtvDesc{};
            mip1RtvDesc.Format = mipColorDesc.Format;
            mip1RtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            mip1RtvDesc.Texture2D.MipSlice = 1u;
            ComRef<ID3D11RenderTargetView> mip1Rtv;
            BR_REQUIRE_HR(device->CreateRenderTargetView(mipColorTex.get(), &mip1RtvDesc, mip1Rtv.put()),
                          "CreateRenderTargetView(mip1)");

            auto createDepthDsv = [&](std::uint32_t w, std::uint32_t h,
                                      ComRef<ID3D11Texture2D>& outTex,
                                      ComRef<ID3D11DepthStencilView>& outDsv) {
                D3D11_TEXTURE2D_DESC dDesc{};
                dDesc.Width = w;
                dDesc.Height = h;
                dDesc.MipLevels = 1u;
                dDesc.ArraySize = 1u;
                dDesc.Format = DXGI_FORMAT_D32_FLOAT;
                dDesc.SampleDesc.Count = 1u;
                dDesc.Usage = D3D11_USAGE_DEFAULT;
                dDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
                BR_REQUIRE_HR(device->CreateTexture2D(&dDesc, nullptr, outTex.put()),
                              "CreateTexture2D(mip check depth)");
                D3D11_DEPTH_STENCIL_VIEW_DESC vDesc{};
                vDesc.Format = dDesc.Format;
                vDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                BR_REQUIRE_HR(device->CreateDepthStencilView(outTex.get(), &vDesc, outDsv.put()),
                              "CreateDepthStencilView(mip check depth)");
            };

            ComRef<ID3D11Texture2D> depth128Tex;
            ComRef<ID3D11DepthStencilView> dsv128;
            createDepthDsv(128u, 128u, depth128Tex, dsv128);

            ComRef<ID3D11Texture2D> depth64Tex;
            ComRef<ID3D11DepthStencilView> dsv64;
            createDepthDsv(64u, 64u, depth64Tex, dsv64);

            D3D11_TEXTURE2D_DESC staging64Desc{};
            staging64Desc.Width = 64u;
            staging64Desc.Height = 64u;
            staging64Desc.MipLevels = 1u;
            staging64Desc.ArraySize = 1u;
            staging64Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            staging64Desc.SampleDesc.Count = 1u;
            staging64Desc.Usage = D3D11_USAGE_STAGING;
            staging64Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ComRef<ID3D11Texture2D> staging64;
            BR_REQUIRE_HR(device->CreateTexture2D(&staging64Desc, nullptr, staging64.put()),
                          "CreateTexture2D(staging64)");

            pp::d3d11::OffscreenPassTarget mipTarget{};
            mipTarget.colorTarget = mip1Rtv.get();
            mipTarget.depthTarget = dsv128.get();
            mipTarget.viewport = pp::Viewport{0.f, 0.f, 64.f, 64.f, 0.f, 1.f};
            const pp::DrawBatch quad64 = makeCenteredFracQuad(64u, 64u, 40.f, 0.6f, kGeomRgb);

            context->ClearRenderTargetView(mip1Rtv.get(), kClearColorA.data());
            context->ClearDepthStencilView(dsv128.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.submitBatch(mipTarget, quad64, harness.whiteSrv()) == E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);

            // Matching 64x64 DSV must succeed and render into mip 1.
            mipTarget.depthTarget = dsv64.get();
            context->ClearDepthStencilView(dsv64.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
            BR_REQUIRE_HR(strictRenderer.submitBatch(mipTarget, quad64, harness.whiteSrv()),
                          "submit(mip1 RTV with matching 64x64 DSV)");
            requireNoCallerBindingsOnContext();

            const SizedReadback mip1Frame = readbackTexture2DSubresource(
                mipColorTex.get(), 1u, staging64.get(), 64u, 64u, "Map(mip1 matched DSV)");
            BR_EXPECT_RGB(mip1Frame.pixel(32u, 32u), kGeomRgb, 1,
                          "Mip-1 RTV paired with matching 64x64 DSV renders quad");

            // 2d. MSAA sample count mismatch (4x MSAA color RTV vs 1x depth DSV at same 64x64 size).
            UINT msaaQuality = 0u;
            if (SUCCEEDED(device->CheckMultisampleQualityLevels(
                    DXGI_FORMAT_R8G8B8A8_UNORM, 4u, &msaaQuality)) &&
                msaaQuality > 0u) {
                D3D11_TEXTURE2D_DESC msaaDesc{};
                msaaDesc.Width = 64u;
                msaaDesc.Height = 64u;
                msaaDesc.MipLevels = 1u;
                msaaDesc.ArraySize = 1u;
                msaaDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                msaaDesc.SampleDesc.Count = 4u;
                msaaDesc.SampleDesc.Quality = 0u;
                msaaDesc.Usage = D3D11_USAGE_DEFAULT;
                msaaDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
                ComRef<ID3D11Texture2D> msaaColorTex;
                BR_REQUIRE_HR(device->CreateTexture2D(&msaaDesc, nullptr, msaaColorTex.put()),
                              "CreateTexture2D(4x MSAA color)");

                D3D11_RENDER_TARGET_VIEW_DESC msaaRtvDesc{};
                msaaRtvDesc.Format = msaaDesc.Format;
                msaaRtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
                ComRef<ID3D11RenderTargetView> msaaRtv;
                BR_REQUIRE_HR(device->CreateRenderTargetView(
                                  msaaColorTex.get(), &msaaRtvDesc, msaaRtv.put()),
                              "CreateRenderTargetView(4x MSAA color)");

                pp::d3d11::OffscreenPassTarget msaaMismatchTarget{};
                msaaMismatchTarget.colorTarget = msaaRtv.get();
                msaaMismatchTarget.depthTarget = dsv64.get();
                msaaMismatchTarget.viewport = pp::Viewport{0.f, 0.f, 64.f, 64.f, 0.f, 1.f};

                strictRenderer.setUploadTiming(true);
                BR_REQUIRE(strictRenderer.submitBatch(msaaMismatchTarget, quad64, harness.whiteSrv()) ==
                           E_INVALIDARG);
                BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
                requireNoCallerBindingsOnContext();
            }

            // 3b (using the same 2-mip texture): Same-texture SRV/RTV overlap on mip 1 must fail,
            //     while disjoint mip-0 SRV -> mip-1 RTV downsample must succeed and sample mip 0.
            constexpr Rgb8 kMip0Rgb{45u, 215u, 130u};
            std::vector<std::uint8_t> mip0Pixels(128u * 128u * 4u, 255u);
            for (std::size_t i = 0u; i < 128u * 128u; ++i) {
                mip0Pixels[i * 4u + 0u] = kMip0Rgb[0];
                mip0Pixels[i * 4u + 1u] = kMip0Rgb[1];
                mip0Pixels[i * 4u + 2u] = kMip0Rgb[2];
                mip0Pixels[i * 4u + 3u] = 255u;
            }
            context->UpdateSubresource(mipColorTex.get(), 0u, nullptr, mip0Pixels.data(), 128u * 4u, 0u);

            D3D11_SHADER_RESOURCE_VIEW_DESC allMipsSrvDesc{};
            allMipsSrvDesc.Format = mipColorDesc.Format;
            allMipsSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            allMipsSrvDesc.Texture2D.MostDetailedMip = 0u;
            allMipsSrvDesc.Texture2D.MipLevels = 2u;
            ComRef<ID3D11ShaderResourceView> allMipsSrv;
            BR_REQUIRE_HR(device->CreateShaderResourceView(
                              mipColorTex.get(), &allMipsSrvDesc, allMipsSrv.put()),
                          "CreateShaderResourceView(all mips)");

            D3D11_SHADER_RESOURCE_VIEW_DESC mip0SrvDesc{};
            mip0SrvDesc.Format = mipColorDesc.Format;
            mip0SrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            mip0SrvDesc.Texture2D.MostDetailedMip = 0u;
            mip0SrvDesc.Texture2D.MipLevels = 1u;
            ComRef<ID3D11ShaderResourceView> mip0Srv;
            BR_REQUIRE_HR(device->CreateShaderResourceView(
                              mipColorTex.get(), &mip0SrvDesc, mip0Srv.put()),
                          "CreateShaderResourceView(mip0 only)");

            const pp::DrawBatch whiteQuad64 =
                makeCenteredFracQuad(64u, 64u, 40.f, 0.6f, Rgb8{255u, 255u, 255u});

            context->ClearRenderTargetView(mip1Rtv.get(), kClearColorA.data());
            context->ClearDepthStencilView(dsv64.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.submitBatch(mipTarget, whiteQuad64, allMipsSrv.get()) ==
                       E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
            requireNoCallerBindingsOnContext();

            BR_REQUIRE_HR(strictRenderer.submitBatch(mipTarget, whiteQuad64, mip0Srv.get()),
                          "submit(disjoint mip0 SRV into mip1 RTV)");
            requireNoCallerBindingsOnContext();

            const SizedReadback mip1Sampled = readbackTexture2DSubresource(
                mipColorTex.get(), 1u, staging64.get(), 64u, 64u, "Map(mip1 sampled from mip0)");
            BR_EXPECT_RGB(mip1Sampled.pixel(32u, 32u), kMip0Rgb, 1,
                          "Disjoint mip-0 SRV into mip-1 RTV samples mip-0 color cleanly");
        }

        // 2e. DepthMode::Disabled does not bind depthTarget, so mismatched unused depthTarget succeeds.
        {
            targetB.clear(context, kClearColorB, 1.0f);
            pp::d3d11::OffscreenPassTarget colorOnlyTarget = targetB.makeTarget();
            colorOnlyTarget.depthTarget = targetA.dsv.get();
            pp::DrawBatch quad = makeCenteredFracQuad(96u, 64u, 40.f, 0.6f, kAltGeomRgb);
            quad.state.depth = pp::DepthMode::Disabled;

            BR_REQUIRE_HR(strictRenderer.submitBatch(colorOnlyTarget, quad, harness.whiteSrv()),
                          "submit(DepthMode::Disabled ignores mismatched unused depthTarget)");
            requireNoCallerBindingsOnContext();

            const SizedReadback frameB = readbackTexture2DSubresource(
                targetB.colorTex.get(), 0u, targetB.colorStaging.get(), 96u, 64u, "Map(2e colorB)");
            BR_EXPECT_RGB(frameB.pixel(48u, 32u), kAltGeomRgb, 1,
                          "DepthMode::Disabled draws cleanly onto colorB");
        }
    }

    // Part 3: Simultaneous RTV/SRV and writable DSV/SRV read-write aliasing hazards in
    // submitBatch, submitWaterBatch, and drawBoundarySkybox (plus submitWaterBatch RTV/DSV
    // dimension mismatches) must reject before uploads or draws.
    {
        // 3a. submitBatch RTV == SRV aliasing on targetA.
        targetA.clear(context, kClearColorA, 1.0f);
        const pp::d3d11::OffscreenPassTarget passA = targetA.makeTarget();
        const pp::DrawBatch quadA = makeCenteredFracQuad(160u, 120u, 40.f, 0.6f, kGeomRgb);

        strictRenderer.setUploadTiming(true);
        BR_REQUIRE(strictRenderer.submitBatch(passA, quadA, targetA.colorSrv.get()) == E_INVALIDARG);
        BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
        requireNoCallerBindingsOnContext();

        const SizedReadback frameA = readbackTexture2DSubresource(
            targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(3a colorA)");
        BR_EXPECT_RGB(frameA.pixel(80u, 60u), kClearRgbA, 1,
                      "RTV/SRV aliasing rejection leaves targetA untouched");

        // 3c. Writable DSV == SRV aliasing (even under DepthMode::ReadOnly) must reject, while
        //     explicit D3D11_DSV_READ_ONLY_DEPTH + DepthMode::ReadOnly must succeed cleanly.
        {
            ResizableOffscreenTarget color64;
            color64.resize(device, 64u, 64u);
            color64.clear(context, kClearColorA, 1.0f);

            D3D11_TEXTURE2D_DESC typelessDepthDesc{};
            typelessDepthDesc.Width = 64u;
            typelessDepthDesc.Height = 64u;
            typelessDepthDesc.MipLevels = 1u;
            typelessDepthDesc.ArraySize = 1u;
            typelessDepthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            typelessDepthDesc.SampleDesc.Count = 1u;
            typelessDepthDesc.Usage = D3D11_USAGE_DEFAULT;
            typelessDepthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            ComRef<ID3D11Texture2D> sharedDepthTex;
            BR_REQUIRE_HR(device->CreateTexture2D(&typelessDepthDesc, nullptr, sharedDepthTex.put()),
                          "CreateTexture2D(typeless depth)");

            D3D11_DEPTH_STENCIL_VIEW_DESC writableDsvDesc{};
            writableDsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            writableDsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            ComRef<ID3D11DepthStencilView> writableDsv;
            BR_REQUIRE_HR(device->CreateDepthStencilView(
                              sharedDepthTex.get(), &writableDsvDesc, writableDsv.put()),
                          "CreateDepthStencilView(writable typeless depth)");

            D3D11_DEPTH_STENCIL_VIEW_DESC readOnlyDsvDesc = writableDsvDesc;
            readOnlyDsvDesc.Flags = D3D11_DSV_READ_ONLY_DEPTH;
            ComRef<ID3D11DepthStencilView> readOnlyDsv;
            BR_REQUIRE_HR(device->CreateDepthStencilView(
                              sharedDepthTex.get(), &readOnlyDsvDesc, readOnlyDsv.put()),
                          "CreateDepthStencilView(read-only typeless depth)");

            D3D11_SHADER_RESOURCE_VIEW_DESC depthSrvDesc{};
            depthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            depthSrvDesc.Texture2D.MipLevels = 1u;
            ComRef<ID3D11ShaderResourceView> depthSrv;
            BR_REQUIRE_HR(device->CreateShaderResourceView(
                              sharedDepthTex.get(), &depthSrvDesc, depthSrv.put()),
                          "CreateShaderResourceView(typeless depth R32F)");

            context->ClearDepthStencilView(writableDsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);

            pp::DrawBatch depthSampleQuad =
                makeCenteredFracQuad(64u, 64u, 40.f, 0.6f, Rgb8{255u, 255u, 255u});
            depthSampleQuad.state.depth = pp::DepthMode::ReadOnly;
            depthSampleQuad.state.filter = pp::FilterMode::Point;
            depthSampleQuad.state.addressU = pp::AddressMode::Clamp;
            depthSampleQuad.state.addressV = pp::AddressMode::Clamp;

            pp::d3d11::OffscreenPassTarget depthHazardTarget = color64.makeTarget();
            depthHazardTarget.depthTarget = writableDsv.get();

            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.submitBatch(depthHazardTarget, depthSampleQuad, depthSrv.get()) ==
                       E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
            requireNoCallerBindingsOnContext();

            // Switching to D3D11_DSV_READ_ONLY_DEPTH resolves the D3D11 hazard and samples 1.0f -> red.
            depthHazardTarget.depthTarget = readOnlyDsv.get();
            BR_REQUIRE_HR(strictRenderer.submitBatch(depthHazardTarget, depthSampleQuad, depthSrv.get()),
                          "submit(read-only DSV with matching depth SRV)");
            requireNoCallerBindingsOnContext();

            const SizedReadback depthSampleFrame = readbackTexture2DSubresource(
                color64.colorTex.get(), 0u, color64.colorStaging.get(), 64u, 64u, "Map(3c depthSample)");
            BR_EXPECT_RGB(depthSampleFrame.pixel(32u, 32u), (Rgb8{255u, 0u, 0u}), 1,
                          "Read-only DSV with matching R32F depth SRV samples cleared depth 1.0");

            // 3c-water. submitWaterBatch invalid target resource combinations:
            //           mismatched RTV/DSV dimensions, RTV vs textureSrv/sceneDepthSrv aliasing,
            //           and writable DSV vs textureSrv/sceneDepthSrv aliasing must reject with
            //           E_INVALIDARG before uploads or draws, while preserving valid read-only
            //           depth sampling (D3D11_DSV_READ_ONLY_DEPTH + DepthMode::ReadOnly).
            constexpr float kWaterFadeDepth = 4.0f;
            const pp::DrawBatch waterQuad =
                makeCenteredFracQuad(64u, 64u, 40.f, 0.6f, kGeomRgb);
            pp::DrawBatch readOnlyWaterQuad = waterQuad;
            readOnlyWaterQuad.state.depth = pp::DepthMode::ReadOnly;

            auto expectWaterRejected = [&](const pp::d3d11::OffscreenPassTarget& badTarget,
                                           const pp::DrawBatch& batch,
                                           ID3D11ShaderResourceView* texSrv,
                                           ID3D11ShaderResourceView* sceneDepthSrv,
                                           const char* label) {
                color64.clear(context, kClearColorA, 1.0f);
                context->ClearDepthStencilView(writableDsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                strictRenderer.setUploadTiming(true);
                BR_REQUIRE(strictRenderer.submitWaterBatch(
                               badTarget, batch, texSrv, sceneDepthSrv, kWaterFadeDepth) ==
                           E_INVALIDARG);
                BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
                requireNoCallerBindingsOnContext();

                const SizedReadback frame = readbackTexture2DSubresource(
                    color64.colorTex.get(), 0u, color64.colorStaging.get(), 64u, 64u, label);
                BR_EXPECT_RGB(frame.pixel(32u, 32u), kClearRgbA, 1, label);
            };

            // Mismatched color/depth dimensions (64x64 vs 160x120 ReadWrite, 64x64 vs 96x64 ReadOnly).
            pp::d3d11::OffscreenPassTarget mismatchedWaterTarget = color64.makeTarget();
            mismatchedWaterTarget.depthTarget = targetA.dsv.get();
            expectWaterRejected(mismatchedWaterTarget, waterQuad, harness.whiteSrv(), depthSrv.get(),
                                "submitWaterBatch mismatched color64/depthA (ReadWrite)");
            mismatchedWaterTarget.depthTarget = targetB.dsv.get();
            expectWaterRejected(mismatchedWaterTarget, readOnlyWaterQuad, harness.whiteSrv(),
                                depthSrv.get(),
                                "submitWaterBatch mismatched color64/depthB (ReadOnly)");

            // RTV aliasing textureSrv or sceneDepthSrv on matched 64x64 color/depth targets.
            const pp::d3d11::OffscreenPassTarget matchedWaterTarget = color64.makeTarget();
            expectWaterRejected(matchedWaterTarget, waterQuad, color64.colorSrv.get(), depthSrv.get(),
                                "submitWaterBatch RTV/textureSrv aliasing");
            expectWaterRejected(matchedWaterTarget, waterQuad, harness.whiteSrv(),
                                color64.colorSrv.get(),
                                "submitWaterBatch RTV/sceneDepthSrv aliasing");

            // Writable DSV aliasing textureSrv (with distinct sceneDepthSrv) or sceneDepthSrv.
            pp::d3d11::OffscreenPassTarget waterDepthTarget = color64.makeTarget();
            waterDepthTarget.depthTarget = writableDsv.get();
            expectWaterRejected(waterDepthTarget, depthSampleQuad, depthSrv.get(),
                                harness.waterSceneDepthSrv(),
                                "submitWaterBatch writable DSV/textureSrv aliasing (ReadOnly)");
            expectWaterRejected(waterDepthTarget, waterQuad, depthSrv.get(),
                                harness.waterSceneDepthSrv(),
                                "submitWaterBatch writable DSV/textureSrv aliasing (ReadWrite)");
            expectWaterRejected(waterDepthTarget, readOnlyWaterQuad, harness.whiteSrv(),
                                depthSrv.get(),
                                "submitWaterBatch writable DSV/sceneDepthSrv aliasing (ReadOnly)");

            // Valid read-only depth sampling must remain preserved for both sceneDepthSrv and textureSrv.
            waterDepthTarget.depthTarget = readOnlyDsv.get();
            color64.clear(context, kClearColorA, 1.0f);
            context->ClearDepthStencilView(writableDsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
            BR_REQUIRE_HR(strictRenderer.submitWaterBatch(
                              waterDepthTarget, readOnlyWaterQuad, harness.whiteSrv(),
                              depthSrv.get(), kWaterFadeDepth),
                          "submitWaterBatch(read-only DSV with matching sceneDepthSrv)");
            requireNoCallerBindingsOnContext();
            {
                const SizedReadback waterReadOnlySceneDepth = readbackTexture2DSubresource(
                    color64.colorTex.get(), 0u, color64.colorStaging.get(), 64u, 64u,
                    "Map(water read-only sceneDepthSrv)");
                BR_EXPECT_RGB(waterReadOnlySceneDepth.pixel(32u, 32u), kGeomRgb, 1,
                              "submitWaterBatch read-only DSV + matching sceneDepthSrv renders water quad");
                BR_EXPECT_RGB(waterReadOnlySceneDepth.pixel(2u, 2u), kClearRgbA, 1,
                              "submitWaterBatch read-only DSV + sceneDepthSrv preserves clear margin");
            }

            color64.clear(context, kClearColorA, 1.0f);
            BR_REQUIRE_HR(strictRenderer.submitWaterBatch(
                              waterDepthTarget, depthSampleQuad, depthSrv.get(),
                              harness.waterSceneDepthSrv(), kWaterFadeDepth),
                          "submitWaterBatch(read-only DSV with matching textureSrv)");
            requireNoCallerBindingsOnContext();
            {
                const SizedReadback waterReadOnlyTexDepth = readbackTexture2DSubresource(
                    color64.colorTex.get(), 0u, color64.colorStaging.get(), 64u, 64u,
                    "Map(water read-only textureSrv)");
                BR_EXPECT_RGB(waterReadOnlyTexDepth.pixel(32u, 32u), (Rgb8{255u, 0u, 0u}), 1,
                              "submitWaterBatch read-only DSV + matching R32F textureSrv samples cleared depth 1.0");
                BR_EXPECT_RGB(waterReadOnlyTexDepth.pixel(2u, 2u), kClearRgbA, 1,
                              "submitWaterBatch read-only DSV + textureSrv preserves clear margin");
            }
        }

        // 3d. drawBoundarySkybox faceSrv aliasing target.colorTarget must reject BEFORE the base
        //     fallback sky pass overwrites targetA.
        {
            const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
            targetA.clear(context, kClearColorA, 1.0f);

            pp::d3d11::OffscreenPassTarget skyTarget = targetA.makeTarget();
            skyTarget.boundaryFog = &policy;
            skyTarget.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};

            pp::d3d11::BoundarySkyboxParams skyParams{};
            skyParams.cameraBasis.right = pp::SkyVec3{1.f, 0.f, 0.f};
            skyParams.cameraBasis.up = pp::SkyVec3{0.f, 1.f, 0.f};
            skyParams.cameraBasis.forward = pp::SkyVec3{0.f, 0.f, 1.f};
            skyParams.verticalFovRadians = static_cast<float>(kPi * 0.5);
            skyParams.aspectRatio = 160.f / 120.f;
            skyParams.fallbackZenith = kSkyZenithColor;
            skyParams.uvBounds = pp::kSkyUvUnit;
            skyParams.horizonFadeSin = 0.08f;
            skyParams.faceSrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = targetA.colorSrv.get();

            strictRenderer.setUploadTiming(true);
            BR_REQUIRE(strictRenderer.drawBoundarySkybox(skyTarget, skyParams) == E_INVALIDARG);
            BR_REQUIRE(strictRenderer.uploadBytes() == 0u);
            requireNoCallerBindingsOnContext();

            const SizedReadback afterReject = readbackTexture2DSubresource(
                targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(3d reject)");
            BR_EXPECT_RGB(afterReject.pixel(80u, 20u), kClearRgbA, 1,
                          "Skybox faceSrv/RTV aliasing rejects before fallback sky overwrites targetA");

            skyParams.faceSrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = harness.whiteSrv();
            BR_REQUIRE_HR(strictRenderer.drawBoundarySkybox(skyTarget, skyParams),
                          "drawBoundarySkybox(valid non-aliasing faceSrv)");
            requireNoCallerBindingsOnContext();

            const SizedReadback afterValid = readbackTexture2DSubresource(
                targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(3d valid)");
            BR_EXPECT_RGB(afterValid.pixel(80u, 20u), (Rgb8{255u, 255u, 255u}), 2,
                          "Skybox valid non-aliasing faceSrv renders white upper Front face");
        }
    }

    // Part 4: Pre-bound stale target SRV on caller context before submitBatch / drawBoundarySky
    // must be cleared cleanly before OM binding and left unbound on exit.
    {
        constexpr Rgb8 kPingPongRgb{55u, 230u, 95u};
        const std::array<std::uint8_t, 4> pingPongPixel{
            kPingPongRgb[0], kPingPongRgb[1], kPingPongRgb[2], 255u};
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
        initData.pSysMem = pingPongPixel.data();
        initData.SysMemPitch = 4u;
        ComRef<ID3D11Texture2D> pingPongTex;
        BR_REQUIRE_HR(device->CreateTexture2D(&texDesc, &initData, pingPongTex.put()),
                      "CreateTexture2D(pingPong)");
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = texDesc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1u;
        ComRef<ID3D11ShaderResourceView> pingPongSrv;
        BR_REQUIRE_HR(device->CreateShaderResourceView(
                          pingPongTex.get(), &srvDesc, pingPongSrv.put()),
                      "CreateShaderResourceView(pingPong)");

        targetA.clear(context, kClearColorA, 1.0f);
        ID3D11ShaderResourceView* staleSrv = targetA.colorSrv.get();
        context->PSSetShaderResources(0u, 1u, &staleSrv);

        const pp::d3d11::OffscreenPassTarget passA = targetA.makeTarget();
        const pp::DrawBatch whiteQuadA =
            makeCenteredFracQuad(160u, 120u, 40.f, 0.6f, Rgb8{255u, 255u, 255u});
        BR_REQUIRE_HR(strictRenderer.submitBatch(passA, whiteQuadA, pingPongSrv.get()),
                      "submit(with stale target SRV pre-bound on context)");
        requireNoCallerBindingsOnContext();

        const SizedReadback pingPongFrame = readbackTexture2DSubresource(
            targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(4a pingPong)");
        BR_EXPECT_RGB(pingPongFrame.pixel(80u, 60u), kPingPongRgb, 1,
                      "Pre-bound stale target SRV cleared cleanly before submitBatch");

        // Same stale pre-bound SRV check for drawBoundarySky.
        const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
        pp::d3d11::OffscreenPassTarget skyTarget = targetA.makeTarget();
        skyTarget.boundaryFog = &policy;
        skyTarget.cameraXZ = pp::BoundaryPoint2D{0.f, 0.f};

        targetA.clear(context, kClearColorA, 1.0f);
        context->PSSetShaderResources(0u, 1u, &staleSrv);
        BR_REQUIRE_HR(strictRenderer.drawBoundarySky(skyTarget, kSkyZenithColor),
                      "drawBoundarySky(with stale target SRV pre-bound on context)");
        requireNoCallerBindingsOnContext();

        const SizedReadback skyFrame = readbackTexture2DSubresource(
            targetA.colorTex.get(), 0u, targetA.colorStaging.get(), 160u, 120u, "Map(4b sky)");
        const float topNormY = 0.5f / 120.f;
        const Rgb8 expectedTop = expectedBoundarySkyRgb(kPolicyFogColor, kSkyZenithColor, 1.f, topNormY);
        BR_EXPECT_RGB(skyFrame.pixel(80u, 0u), expectedTop, 3,
                      "Pre-bound stale target SRV cleared cleanly before drawBoundarySky");
    }
}

void testInheritedD3D11PredicationIgnoredOnProductionDraws(WarpHarness& harness) {
    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    struct PredicationResetGuard {
        ID3D11DeviceContext* ctx = nullptr;
        ~PredicationResetGuard() noexcept {
            if (ctx) {
                ctx->SetPredication(nullptr, FALSE);
            }
        }
    } predicationGuard{context};

    context->SetPredication(nullptr, FALSE);

    // Build a valid empty occlusion predicate (0 samples passed -> BOOL FALSE) so binding it
    // with PredicateValue = FALSE strictly suppresses predicated D3D11 rendering commands.
    D3D11_QUERY_DESC predDesc{};
    predDesc.Query = D3D11_QUERY_OCCLUSION_PREDICATE;
    predDesc.MiscFlags = 0u;
    ComRef<ID3D11Predicate> emptyOcclusionPredicate;
    BR_REQUIRE_HR(device->CreatePredicate(&predDesc, emptyOcclusionPredicate.put()),
                  "CreatePredicate(D3D11_QUERY_OCCLUSION_PREDICATE)");
    BR_REQUIRE(static_cast<bool>(emptyOcclusionPredicate));

    context->Begin(emptyOcclusionPredicate.get());
    context->End(emptyOcclusionPredicate.get());
    context->Flush();

    BOOL predicatePassed = TRUE;
    HRESULT predDataHr = S_FALSE;
    const auto predDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (int attempt = 0; attempt < 10000; ++attempt) {
        predDataHr = context->GetData(
            emptyOcclusionPredicate.get(),
            &predicatePassed,
            static_cast<UINT>(sizeof(predicatePassed)),
            0u);
        if (predDataHr != S_FALSE || std::chrono::steady_clock::now() >= predDeadline) {
            break;
        }
        Sleep(0);
    }
    BR_REQUIRE(predDataHr == S_OK);
    BR_REQUIRE(predicatePassed == FALSE);

    auto requirePredication = [&](ID3D11Predicate* expectedPredicate, BOOL expectedValue) {
        ComRef<ID3D11Predicate> boundPredicate;
        BOOL boundValue = (expectedValue == FALSE) ? TRUE : FALSE;
        context->GetPredication(boundPredicate.put(), &boundValue);
        BR_REQUIRE(boundPredicate.get() == expectedPredicate);
        BR_REQUIRE(boundValue == expectedValue);
    };

    auto bindSuppressingPredicate = [&]() {
        context->SetPredication(emptyOcclusionPredicate.get(), FALSE);
        requirePredication(emptyOcclusionPredicate.get(), FALSE);
    };

    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();
    constexpr std::array<float, 4> kDecoyClearColor{32.f / 255.f, 196.f / 255.f, 72.f / 255.f, 1.f};
    constexpr Rgb8 kDecoyClearRgb{32u, 196u, 72u};

    // Self-check: verify the empty occlusion predicate actually suppresses a predicated GPU write
    // on this context (unpredicated writes kDecoyClearRgb; predicated preserves kClearRgb).
    harness.clear(kDecoyClearColor);
    BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kDecoyClearRgb, 1,
                  "Unpredicated clear writes decoy color");

    harness.clear(kClearColor);
    bindSuppressingPredicate();
    context->ClearRenderTargetView(baseTarget.colorTarget, kDecoyClearColor.data());
    context->SetPredication(nullptr, FALSE);
    BR_EXPECT_RGB(harness.readback().pixel(cx, cy), kClearRgb, 1,
                  "Empty occlusion predicate suppresses predicated GPU clear");

    pp::d3d11::ProductionD3D11Submitter submitter;
    BR_REQUIRE_HR(submitter.initialize(device, context),
                  "ProductionD3D11Submitter::initialize(predication)");

    const pp::BoundaryFogPolicy policy = makeSquarePolicy(500.f);
    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::BoundaryPoint2D camXZ{eye.x, eye.z};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 500.f);
    const float halfPiF = static_cast<float>(kPi * 0.5);
    const pp::DrawBatch quad =
        makeCameraFacingQuad(eye, cam, 50.f, 25.f, 25.f, kGeomRgb, pp::FogParams{});
    const pp::DrawBatch altQuad =
        makeCameraFacingQuad(eye, cam, 50.f, 25.f, 25.f, kAltGeomRgb, pp::FogParams{});

    pp::d3d11::OffscreenPassTarget prodTarget = baseTarget;
    prodTarget.boundaryFog = &policy;
    prodTarget.cameraXZ = camXZ;
    prodTarget.boundaryFogRangePolicy = pp::d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp;

    pp::d3d11::BoundarySkyboxParams skyParams{};
    skyParams.cameraBasis.right = pp::SkyVec3{1.f, 0.f, 0.f};
    skyParams.cameraBasis.up = pp::SkyVec3{0.f, 1.f, 0.f};
    skyParams.cameraBasis.forward = pp::SkyVec3{0.f, 0.f, 1.f};
    skyParams.verticalFovRadians = halfPiF;
    skyParams.aspectRatio = static_cast<float>(kWidth) / static_cast<float>(kHeight);
    skyParams.fallbackZenith = kSkyZenithColor;
    skyParams.uvBounds = pp::kSkyUvUnit;
    skyParams.horizonFadeSin = 0.08f;
    skyParams.faceSrvs[pp::skyFaceIndex(pp::SkyFace::Front)] = harness.whiteSrv();

    const Rgb8 solidFogRgb = expectedFoggedRgb(kGeomRgb, kPolicyFogColor, 1.f);
    const Rgb8 expectedSkyTopRgb = expectedBoundarySkyRgb(
        kPolicyFogColor, kSkyZenithColor, 1.f, 0.5f / static_cast<float>(kHeight), 0.5f);

    auto expectRejectedKeepsPredication = [&](BOOL predValue,
                                              auto&& rejectedCall,
                                              const char* label) {
        context->SetPredication(nullptr, FALSE);
        harness.clear(kClearColor);
        context->SetPredication(emptyOcclusionPredicate.get(), predValue);
        requirePredication(emptyOcclusionPredicate.get(), predValue);
        BR_REQUIRE(rejectedCall() == E_INVALIDARG);
        requirePredication(emptyOcclusionPredicate.get(), predValue);
        context->SetPredication(nullptr, FALSE);
        const FrameReadback frame = harness.readback();
        BR_EXPECT_RGB(frame.pixel(cx, cy), kClearRgb, 1, label);
        BR_EXPECT_RGB(frame.pixel(cx, 0u), kClearRgb, 1, label);
    };

    // 1. Regular submitBatch path: rejected calls preserve inherited predication; accepted calls
    //    (both boundary-fogged production submitter and unfogged D3D11Renderer) ignore inherited
    //    predication, render actual pixels, and leave predication unbound.
    {
        pp::d3d11::OffscreenPassTarget bypassTarget = prodTarget;
        bypassTarget.boundaryFogRangePolicy =
            pp::d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
        expectRejectedKeepsPredication(
            TRUE,
            [&]() { return submitter.submitBatch(bypassTarget, quad, harness.whiteSrv()); },
            "Rejected ProductionD3D11Submitter::submitBatch preserves predication");
        expectRejectedKeepsPredication(
            FALSE,
            [&]() { return submitter.submitBatch(prodTarget, quad, nullptr); },
            "Rejected D3D11Renderer::submitBatch preserves predication");

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(submitter.submitBatch(prodTarget, quad, harness.whiteSrv()),
                      "ProductionD3D11Submitter::submitBatch under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback prodFrame = harness.readback();
        BR_EXPECT_RGB(prodFrame.pixel(cx, cy), kGeomRgb, 2,
                      "Production submitBatch renders geometry despite inherited predication");
        BR_EXPECT_RGB(prodFrame.pixel(4u, 4u), kClearRgb, 1,
                      "Production submitBatch preserves outer clear margin");
        if (prodFrame.hasDepth) {
            BR_REQUIRE(prodFrame.depthAt(cx, cy) < 1.f);
        }

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(harness.submit(baseTarget, altQuad),
                      "D3D11Renderer::submitBatch(unfogged) under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback plainFrame = harness.readback();
        BR_EXPECT_RGB(plainFrame.pixel(cx, cy), kAltGeomRgb, 2,
                      "Unfogged D3D11Renderer::submitBatch renders despite inherited predication");
        BR_EXPECT_RGB(plainFrame.pixel(4u, 4u), kClearRgb, 1,
                      "Unfogged D3D11Renderer::submitBatch preserves outer clear margin");
    }

    // 2. Water submitWaterBatch path: rejection preserves predication; accepted draw renders and
    //    leaves predication unbound.
    {
        expectRejectedKeepsPredication(
            FALSE,
            [&]() {
                return submitter.submitWaterBatch(
                    prodTarget, quad, harness.whiteSrv(), nullptr, 4.f);
            },
            "Rejected submitWaterBatch preserves predication");

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(submitter.submitWaterBatch(
                          prodTarget, quad, harness.whiteSrv(), harness.waterSceneDepthSrv(), 4.f),
                      "submitWaterBatch under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback waterFrame = harness.readback();
        BR_EXPECT_RGB(waterFrame.pixel(cx, cy), kGeomRgb, 2,
                      "Production submitWaterBatch renders water despite inherited predication");
        BR_EXPECT_RGB(waterFrame.pixel(4u, 4u), kClearRgb, 1,
                      "Production submitWaterBatch preserves outer clear margin");
        if (waterFrame.hasDepth) {
            BR_REQUIRE(waterFrame.depthAt(cx, cy) < 1.f);
        }
    }

    // 3. Sky drawBoundarySky path (both overloads): rejections preserve predication; accepted draws
    //    render actual sky gradient and leave predication unbound.
    {
        expectRejectedKeepsPredication(
            FALSE,
            [&]() {
                return submitter.drawBoundarySky(
                    prodTarget, kSkyZenithColor, std::numeric_limits<float>::quiet_NaN());
            },
            "Rejected drawBoundarySky(horizonY) preserves predication");
        expectRejectedKeepsPredication(
            TRUE,
            [&]() { return submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.f, 0.f); },
            "Rejected drawBoundarySky(pitch, fov) preserves predication");

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.5f),
                      "drawBoundarySky(horizonY) under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback skyFrame = harness.readback();
        BR_EXPECT_RGB(skyFrame.pixel(cx, 0u), expectedSkyTopRgb, 3,
                      "drawBoundarySky(horizonY) renders top gradient despite inherited predication");
        BR_EXPECT_RGB(skyFrame.pixel(cx, 192u), solidFogRgb, 2,
                      "drawBoundarySky(horizonY) renders below-horizon fog despite predication");

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(submitter.drawBoundarySky(prodTarget, kSkyZenithColor, 0.f, halfPiF),
                      "drawBoundarySky(pitch, fov) under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback pitchSkyFrame = harness.readback();
        BR_EXPECT_RGB(pitchSkyFrame.pixel(cx, 0u), expectedSkyTopRgb, 3,
                      "drawBoundarySky(pitch, fov) renders top gradient despite predication");
        BR_EXPECT_RGB(pitchSkyFrame.pixel(cx, 192u), solidFogRgb, 2,
                      "drawBoundarySky(pitch, fov) renders below-horizon fog despite predication");
    }

    // 4. Skybox drawBoundarySkybox path: rejection preserves predication; accepted draw renders
    //    both the fallback sky and textured Front face and leaves predication unbound.
    {
        pp::d3d11::BoundarySkyboxParams badSkyParams = skyParams;
        badSkyParams.verticalFovRadians = 0.f;
        expectRejectedKeepsPredication(
            FALSE,
            [&]() { return submitter.drawBoundarySkybox(prodTarget, badSkyParams); },
            "Rejected drawBoundarySkybox preserves predication");

        harness.clear(kClearColor);
        bindSuppressingPredicate();
        BR_REQUIRE_HR(submitter.drawBoundarySkybox(prodTarget, skyParams),
                      "drawBoundarySkybox under inherited predication");
        requirePredication(nullptr, FALSE);
        const FrameReadback skyboxFrame = harness.readback();
        BR_EXPECT_RGB(skyboxFrame.pixel(cx, 64u), (Rgb8{255u, 255u, 255u}), 2,
                      "drawBoundarySkybox renders Front face despite inherited predication");
        BR_EXPECT_RGB(skyboxFrame.pixel(cx, 192u), solidFogRgb, 2,
                      "drawBoundarySkybox renders fallback below-horizon fog despite predication");
    }
}

void testInheritedCsUavOverlappingPsSrvT0OnAcceptedDraw(WarpHarness& harness) {
    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    auto clearCsUavs = [&]() noexcept {
        std::array<ID3D11UnorderedAccessView*, D3D11_PS_CS_UAV_REGISTER_COUNT> nullUavs{};
        context->CSSetUnorderedAccessViews(
            0u, static_cast<UINT>(nullUavs.size()), nullUavs.data(), nullptr);
    };
    auto clearOmTargetsAndUavs = [&]() noexcept {
        context->OMSetRenderTargets(0u, nullptr, nullptr);
    };
    struct CsUavResetGuard {
        ID3D11DeviceContext* ctx = nullptr;
        ~CsUavResetGuard() noexcept {
            if (ctx) {
                std::array<ID3D11UnorderedAccessView*, D3D11_PS_CS_UAV_REGISTER_COUNT> nullUavs{};
                ctx->CSSetUnorderedAccessViews(
                    0u, static_cast<UINT>(nullUavs.size()), nullUavs.data(), nullptr);
                ctx->OMSetRenderTargets(0u, nullptr, nullptr);
            }
        }
    } csUavGuard{context};

    // Synthetic 1x1 RGBA8 texture usable as both CS UAV and PS SRV t0 (distinct from black and clear).
    constexpr Rgb8 kSampleTexRgb{48u, 224u, 96u};
    constexpr std::array<std::uint8_t, 4> kSampleTexPixel{
        kSampleTexRgb[0], kSampleTexRgb[1], kSampleTexRgb[2], 255u};
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = 1u;
    texDesc.Height = 1u;
    texDesc.MipLevels = 1u;
    texDesc.ArraySize = 1u;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1u;
    texDesc.SampleDesc.Quality = 0u;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = kSampleTexPixel.data();
    initData.SysMemPitch = 4u;

    ComRef<ID3D11Texture2D> sharedTex;
    BR_REQUIRE_HR(device->CreateTexture2D(&texDesc, &initData, sharedTex.put()),
                  "CreateTexture2D(shared CS UAV + PS SRV)");

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0u;
    srvDesc.Texture2D.MipLevels = 1u;
    ComRef<ID3D11ShaderResourceView> sharedSrv;
    BR_REQUIRE_HR(device->CreateShaderResourceView(sharedTex.get(), &srvDesc, sharedSrv.put()),
                  "CreateShaderResourceView(shared CS UAV + PS SRV)");

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format = texDesc.Format;
    uavDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
    uavDesc.Texture2D.MipSlice = 0u;
    ComRef<ID3D11UnorderedAccessView> sharedUav;
    BR_REQUIRE_HR(device->CreateUnorderedAccessView(sharedTex.get(), &uavDesc, sharedUav.put()),
                  "CreateUnorderedAccessView(shared CS UAV + PS SRV)");

    // Self-check: verify an overlapping CS UAV causes D3D11 to force PS SRV t0 to NULL if
    // inherited CS UAV bindings are not cleared before PSSetShaderResources.
    {
        clearCsUavs();
        ID3D11UnorderedAccessView* rawUav = sharedUav.get();
        context->CSSetUnorderedAccessViews(0u, 1u, &rawUav, nullptr);
        ID3D11ShaderResourceView* rawSrv = sharedSrv.get();
        context->PSSetShaderResources(0u, 1u, &rawSrv);
        ComRef<ID3D11ShaderResourceView> boundSrv;
        context->PSGetShaderResources(0u, 1u, boundSrv.put());
        ID3D11ShaderResourceView* nullSrv = nullptr;
        context->PSSetShaderResources(0u, 1u, &nullSrv);
        clearCsUavs();
        BR_REQUIRE(!boundSrv);
    }

    const std::uint32_t cx = kWidth / 2u;
    const std::uint32_t cy = kHeight / 2u;
    const pp::d3d11::OffscreenPassTarget baseTarget = harness.makeBaseTarget();
    const pp::Point eye{0.f, 0.f, 0.f};
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, 1.f, 500.f);
    const pp::DrawBatch quad = makeCameraFacingQuad(
        eye, cam, 50.f, 25.f, 25.f, Rgb8{255u, 255u, 255u}, pp::FogParams{});

    // Clean baseline with no inherited CS or OM UAVs bound.
    clearCsUavs();
    clearOmTargetsAndUavs();
    harness.clear(kClearColor);
    BR_REQUIRE_HR(harness.submitWithSrv(baseTarget, quad, sharedSrv.get()),
                  "submitWithSrv(clean baseline without CS UAV)");
    const FrameReadback baseline = harness.readback();
    BR_EXPECT_RGB(baseline.pixel(cx, cy), kSampleTexRgb, 1,
                  "Clean baseline samples synthetic texture via PS SRV t0");
    BR_EXPECT_RGB(baseline.pixel(4u, 4u), kClearRgb, 1,
                  "Clean baseline preserves outer clear margin");
    if (baseline.hasDepth) {
        BR_REQUIRE(baseline.depthAt(cx, cy) < 1.f);
    }

    // Accepted draw with inherited overlapping CS UAV bound (test u0 and highest FL11.0 slot).
    constexpr std::array<UINT, 2> kTestUavSlots{
        0u,
        static_cast<UINT>(D3D11_PS_CS_UAV_REGISTER_COUNT - 1u),
    };
    for (const UINT uavSlot : kTestUavSlots) {
        clearCsUavs();
        harness.clear(kClearColor);

        ID3D11UnorderedAccessView* rawUav = sharedUav.get();
        context->CSSetUnorderedAccessViews(uavSlot, 1u, &rawUav, nullptr);
        ComRef<ID3D11UnorderedAccessView> boundUav;
        context->CSGetUnorderedAccessViews(uavSlot, 1u, boundUav.put());
        BR_REQUIRE(boundUav.get() == sharedUav.get());

        BR_REQUIRE_HR(harness.submitWithSrv(baseTarget, quad, sharedSrv.get()),
                      "submitWithSrv(with inherited overlapping CS UAV)");
        clearCsUavs();

        const FrameReadback actual = harness.readback();
        const std::string slotTag = "CS UAV slot " + std::to_string(uavSlot);
        BR_EXPECT_RGB(actual.pixel(cx, cy), kSampleTexRgb, 1,
                      slotTag + " accepted draw samples texture via PS SRV t0");
        BR_EXPECT_RGB(actual.pixel(4u, 4u), kClearRgb, 1,
                      slotTag + " accepted draw preserves outer clear margin");
        BR_REQUIRE(actual.color == baseline.color);
        if (baseline.hasDepth && actual.hasDepth) {
            BR_REQUIRE(actual.depth == baseline.depth);
        }
    }

    // Accepted draw with inherited overlapping Output Merger UAV bound at slot 7 (highest
    // FL11.0 slot) and, on FL11.1, the highest supported UAV slot (slot 63).
    constexpr UINT kFl11_0UavSlotCount = static_cast<UINT>(D3D11_PS_CS_UAV_REGISTER_COUNT);
#ifdef D3D11_1_UAV_SLOT_COUNT
    constexpr UINT kFl11_1UavSlotCount = static_cast<UINT>(D3D11_1_UAV_SLOT_COUNT);
#else
    constexpr UINT kFl11_1UavSlotCount = 64u;
#endif
    static_assert(kFl11_0UavSlotCount == 8u, "FL11.0 OM UAV slot count must be 8 (max slot 7)");
    static_assert(kFl11_1UavSlotCount >= kFl11_0UavSlotCount,
                  "FL11.1 OM UAV slot count must cover FL11.0");

    std::vector<UINT> omUavSlots;
    omUavSlots.push_back(kFl11_0UavSlotCount - 1u);
    if (device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_1 &&
        kFl11_1UavSlotCount > kFl11_0UavSlotCount) {
        omUavSlots.push_back(kFl11_1UavSlotCount - 1u);
    }

    const UINT keepUavInitialCount = static_cast<UINT>(-1);
    for (const UINT uavSlot : omUavSlots) {
        // Self-check: verify an overlapping OM UAV at uavSlot causes D3D11 to force PS SRV t0
        // to NULL if inherited OM UAV bindings are not cleared before PSSetShaderResources.
        {
            clearCsUavs();
            clearOmTargetsAndUavs();
            ID3D11RenderTargetView* rawRtv = baseTarget.colorTarget;
            ID3D11UnorderedAccessView* rawUav = sharedUav.get();
            context->OMSetRenderTargetsAndUnorderedAccessViews(
                1u, &rawRtv, baseTarget.depthTarget, uavSlot, 1u, &rawUav, &keepUavInitialCount);
            ComRef<ID3D11UnorderedAccessView> boundUav;
            context->OMGetRenderTargetsAndUnorderedAccessViews(
                0u, nullptr, nullptr, uavSlot, 1u, boundUav.put());
            BR_REQUIRE(boundUav.get() == sharedUav.get());

            ID3D11ShaderResourceView* rawSrv = sharedSrv.get();
            context->PSSetShaderResources(0u, 1u, &rawSrv);
            ComRef<ID3D11ShaderResourceView> boundSrv;
            context->PSGetShaderResources(0u, 1u, boundSrv.put());
            ID3D11ShaderResourceView* nullSrv = nullptr;
            context->PSSetShaderResources(0u, 1u, &nullSrv);
            clearOmTargetsAndUavs();
            BR_REQUIRE(!boundSrv);
        }

        clearCsUavs();
        clearOmTargetsAndUavs();
        harness.clear(kClearColor);

        ID3D11RenderTargetView* rawRtv = baseTarget.colorTarget;
        ID3D11UnorderedAccessView* rawUav = sharedUav.get();
        context->OMSetRenderTargetsAndUnorderedAccessViews(
            1u, &rawRtv, baseTarget.depthTarget, uavSlot, 1u, &rawUav, &keepUavInitialCount);
        ComRef<ID3D11UnorderedAccessView> boundUav;
        context->OMGetRenderTargetsAndUnorderedAccessViews(
            0u, nullptr, nullptr, uavSlot, 1u, boundUav.put());
        BR_REQUIRE(boundUav.get() == sharedUav.get());

        BR_REQUIRE_HR(harness.submitWithSrv(baseTarget, quad, sharedSrv.get()),
                      "submitWithSrv(with inherited overlapping OM UAV)");
        ComRef<ID3D11UnorderedAccessView> postDrawUav;
        context->OMGetRenderTargetsAndUnorderedAccessViews(
            0u, nullptr, nullptr, uavSlot, 1u, postDrawUav.put());
        BR_REQUIRE(!postDrawUav);
        clearOmTargetsAndUavs();

        const FrameReadback actual = harness.readback();
        const std::string slotTag = "OM UAV slot " + std::to_string(uavSlot);
        BR_EXPECT_RGB(actual.pixel(cx, cy), kSampleTexRgb, 1,
                      slotTag + " accepted draw samples texture via PS SRV t0");
        BR_EXPECT_RGB(actual.pixel(4u, 4u), kClearRgb, 1,
                      slotTag + " accepted draw preserves outer clear margin");
        BR_REQUIRE(actual.color == baseline.color);
        if (baseline.hasDepth && actual.hasDepth) {
            BR_REQUIRE(actual.depth == baseline.depth);
        }
    }
}

void testFlyFrameCleanupRealD3D11Lifetime(WarpHarness& harness) {
    using pp::detail::FlyComRef;
    using pp::detail::FlyFrameCleanup;

    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    // Arbitrary test-only GUID for D3D11 SetPrivateDataInterface lifetime tracking.
    static constexpr GUID kLifetimeGuid{
        0x7c4b2f91u, 0x3a6du, 0x4e8bu, {0x92u, 0x54u, 0x18u, 0x6fu, 0xd0u, 0x41u, 0xb3u, 0x2au}};

    class ComLifetimeSentinel final : public IUnknown {
    public:
        ComLifetimeSentinel() noexcept = default;
        ComLifetimeSentinel(const ComLifetimeSentinel&) = delete;
        ComLifetimeSentinel& operator=(const ComLifetimeSentinel&) = delete;

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
            if (!ppvObject) {
                return E_POINTER;
            }
            if (IsEqualGUID(riid, __uuidof(IUnknown)) != 0) {
                *ppvObject = static_cast<IUnknown*>(this);
                AddRef();
                return S_OK;
            }
            *ppvObject = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override {
            ++addRefCalls_;
            return ++refCount_;
        }

        ULONG STDMETHODCALLTYPE Release() override {
            ++releaseCalls_;
            if (refCount_ == 0u) {
                return 0u;
            }
            return --refCount_;
        }

        bool heldByD3D11() const noexcept { return addRefCalls_ > 0u && refCount_ > 1u; }
        bool releasedByD3D11() const noexcept {
            return addRefCalls_ > 0u && releaseCalls_ == addRefCalls_ && refCount_ == 1u;
        }

    private:
        ULONG refCount_ = 1u; // Stack owner holds baseline ref 1; never `delete this`.
        std::size_t addRefCalls_ = 0u;
        std::size_t releaseCalls_ = 0u;
    };

    auto queryComRefCount = [](IUnknown* obj) noexcept -> ULONG {
        if (!obj) {
            return 0u;
        }
        obj->AddRef();
        return obj->Release();
    };

    auto requireOmBound = [&](ID3D11RenderTargetView* expectedRtv,
                              ID3D11DepthStencilView* expectedDsv) {
        std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> rawRtvs{};
        ID3D11DepthStencilView* rawDsv = nullptr;
        context->OMGetRenderTargets(
            static_cast<UINT>(rawRtvs.size()), rawRtvs.data(), &rawDsv);
        std::array<ComRef<ID3D11RenderTargetView>, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> rtvs;
        for (std::size_t i = 0u; i < rawRtvs.size(); ++i) {
            *rtvs[i].put() = rawRtvs[i];
        }
        ComRef<ID3D11DepthStencilView> dsv;
        *dsv.put() = rawDsv;

        BR_REQUIRE(rtvs[0].get() == expectedRtv);
        for (std::size_t i = 1u; i < rtvs.size(); ++i) {
            BR_REQUIRE(!rtvs[i]);
        }
        BR_REQUIRE(dsv.get() == expectedDsv);
    };

    struct ScopedContextCleanup {
        ID3D11DeviceContext* ctx = nullptr;
        ~ScopedContextCleanup() noexcept {
            if (ctx) {
                ctx->OMSetRenderTargets(0u, nullptr, nullptr);
                ctx->Flush();
            }
        }
    };

    struct SimulatedFlyFrameError {};
    struct FlyCleanupCase {
        bool clearFlushFlag;
        bool invalidateFrame;
        bool throwInScope;
        bool dropDsvBeforeExit;
    };

    constexpr FlyCleanupCase kCases[] = {
        // 1. Normal exit (default flushContext == true): unbinds RTV+DSV, releases refs, flushes.
        {false, false, false, true},
        // 2. Normal exit (flushContext == false, valid frame): unbinds live RTV+DSV, releases refs.
        {true, false, false, false},
        // 3. Normal exit (flushContext == false, invalidated frame): validity forces Flush().
        {true, true, false, true},
        // 4. Exception exit (DSV dropped while bound): unwind unbinds, flushes, destroys resources.
        {false, false, true, true},
        // 5. Exception exit (live DSV kept): proves OMGetRenderTargets DSV unbind + RTV destruction.
        {false, false, true, false},
    };

    context->OMSetRenderTargets(0u, nullptr, nullptr);
    context->Flush();
    requireOmBound(nullptr, nullptr);

    D3D11_TEXTURE2D_DESC colorDesc{};
    colorDesc.Width = 16u;
    colorDesc.Height = 16u;
    colorDesc.MipLevels = 1u;
    colorDesc.ArraySize = 1u;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1u;
    colorDesc.Usage = D3D11_USAGE_DEFAULT;
    colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    rtvDesc.Format = colorDesc.Format;
    rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = 16u;
    depthDesc.Height = 16u;
    depthDesc.MipLevels = 1u;
    depthDesc.ArraySize = 1u;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1u;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = depthDesc.Format;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;

    for (const FlyCleanupCase& tc : kCases) {
        // Declare sentinels first and context cleanup second so even a failing assertion unwinds
        // all COM refs and flushes D3D11 before any stack sentinel is destroyed.
        ComLifetimeSentinel colorTexSentinel;
        ComLifetimeSentinel rtvSentinel;
        ComLifetimeSentinel depthTexSentinel;
        ComLifetimeSentinel dsvSentinel;
        ComLifetimeSentinel swapStandInSentinel;
        ScopedContextCleanup unwindGuard{context};

        ComRef<ID3D11Texture2D> colorTex;
        BR_REQUIRE_HR(device->CreateTexture2D(&colorDesc, nullptr, colorTex.put()),
                      "CreateTexture2D(FlyFrameCleanup color)");
        BR_REQUIRE_HR(colorTex->SetPrivateDataInterface(kLifetimeGuid, &colorTexSentinel),
                      "SetPrivateDataInterface(FlyFrameCleanup colorTex)");

        FlyComRef<ID3D11RenderTargetView> frameRtv;
        BR_REQUIRE_HR(device->CreateRenderTargetView(colorTex.get(), &rtvDesc, frameRtv.put()),
                      "CreateRenderTargetView(FlyFrameCleanup)");
        BR_REQUIRE_HR(frameRtv->SetPrivateDataInterface(kLifetimeGuid, &rtvSentinel),
                      "SetPrivateDataInterface(FlyFrameCleanup rtv)");

        ComRef<ID3D11Texture2D> depthTex;
        BR_REQUIRE_HR(device->CreateTexture2D(&depthDesc, nullptr, depthTex.put()),
                      "CreateTexture2D(FlyFrameCleanup depth)");
        BR_REQUIRE_HR(depthTex->SetPrivateDataInterface(kLifetimeGuid, &depthTexSentinel),
                      "SetPrivateDataInterface(FlyFrameCleanup depthTex)");

        ComRef<ID3D11DepthStencilView> dsv;
        BR_REQUIRE_HR(device->CreateDepthStencilView(depthTex.get(), &dsvDesc, dsv.put()),
                      "CreateDepthStencilView(FlyFrameCleanup)");
        BR_REQUIRE_HR(dsv->SetPrivateDataInterface(kLifetimeGuid, &dsvSentinel),
                      "SetPrivateDataInterface(FlyFrameCleanup dsv)");

        // Real offscreen D3D11 texture as SwapChainRef stand-in (no windows, no swapchain).
        ComRef<ID3D11Texture2D> ownerSwapStandIn;
        BR_REQUIRE_HR(device->CreateTexture2D(&colorDesc, nullptr, ownerSwapStandIn.put()),
                      "CreateTexture2D(FlyFrameCleanup swapStandIn)");
        BR_REQUIRE_HR(
            ownerSwapStandIn->SetPrivateDataInterface(kLifetimeGuid, &swapStandInSentinel),
            "SetPrivateDataInterface(FlyFrameCleanup swapStandIn)");
        FlyComRef<ID3D11Texture2D> frameSwapStandIn =
            FlyComRef<ID3D11Texture2D>::acquire(ownerSwapStandIn.get());

        // Drop local backing-texture refs so only frameRtv and dsv keep them alive.
        colorTex.reset();
        depthTex.reset();
        BR_REQUIRE(colorTexSentinel.heldByD3D11());
        BR_REQUIRE(rtvSentinel.heldByD3D11());
        BR_REQUIRE(depthTexSentinel.heldByD3D11());
        BR_REQUIRE(dsvSentinel.heldByD3D11());
        BR_REQUIRE(swapStandInSentinel.heldByD3D11());
        BR_REQUIRE(queryComRefCount(frameRtv.get()) == 1u);
        BR_REQUIRE(queryComRefCount(dsv.get()) == 1u);
        BR_REQUIRE(queryComRefCount(ownerSwapStandIn.get()) == 2u);

        const ULONG baselineContextRefs = queryComRefCount(context);
        BR_REQUIRE(baselineContextRefs >= 1u);
        FlyComRef<ID3D11DeviceContext> frameContext =
            FlyComRef<ID3D11DeviceContext>::acquire(context);
        BR_REQUIRE(queryComRefCount(context) == baselineContextRefs + 1u);

        bool frameValid = true;
        bool allHeldDuringCheck = false;
        std::size_t validChecks = 0u;
        bool caught = false;
        auto isFrameStillValid = [&]() noexcept -> bool {
            ++validChecks;
            allHeldDuringCheck = static_cast<bool>(frameContext) &&
                                 static_cast<bool>(frameSwapStandIn) &&
                                 static_cast<bool>(frameRtv);
            return frameValid && allHeldDuringCheck;
        };

        try {
            FlyFrameCleanup cleanup{
                frameContext, frameSwapStandIn, frameRtv, isFrameStillValid};
            static_assert(std::is_nothrow_destructible_v<decltype(cleanup)>,
                          "FlyFrameCleanup must be nothrow-destructible");
            BR_REQUIRE(cleanup.flushContext);

            ID3D11RenderTargetView* rawRtv = frameRtv.get();
            frameContext->OMSetRenderTargets(1u, &rawRtv, dsv.get());
            frameContext->ClearRenderTargetView(rawRtv, kClearColor.data());
            frameContext->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
            requireOmBound(rawRtv, dsv.get());

            if (tc.dropDsvBeforeExit) {
                // Dropping the sole external DSV ref and flushing while still bound proves
                // OM binding alone keeps dsv + depthTex alive until FlyFrameCleanup unbinds.
                dsv.reset();
                context->Flush();
                BR_REQUIRE(dsvSentinel.heldByD3D11());
                BR_REQUIRE(depthTexSentinel.heldByD3D11());
                BR_REQUIRE(rtvSentinel.heldByD3D11());
                BR_REQUIRE(colorTexSentinel.heldByD3D11());
                BR_REQUIRE(swapStandInSentinel.heldByD3D11());
            }

            if (tc.clearFlushFlag) {
                cleanup.flushContext = false;
            }
            if (tc.invalidateFrame) {
                frameValid = false;
            }
            if (tc.throwInScope) {
                throw SimulatedFlyFrameError{};
            }
        } catch (const SimulatedFlyFrameError&) {
            caught = true;
        }

        BR_REQUIRE(caught == tc.throwInScope);
        const std::size_t expectedValidChecks = tc.clearFlushFlag ? 1u : 0u;
        BR_REQUIRE(validChecks == expectedValidChecks);
        BR_REQUIRE(expectedValidChecks == 0u || allHeldDuringCheck);

        // Local frame COM handles are all released and context/swapStandIn refcounts restored.
        BR_REQUIRE(!frameContext && !frameSwapStandIn && !frameRtv);
        BR_REQUIRE(queryComRefCount(context) == baselineContextRefs);
        BR_REQUIRE(queryComRefCount(ownerSwapStandIn.get()) == 1u);

        // Both OM RTV slots and OM DSV slot are unbound on the real D3D11 context.
        requireOmBound(nullptr, nullptr);

        const bool cleanupFlushed = !tc.clearFlushFlag || tc.invalidateFrame;
        if (cleanupFlushed) {
            // Without any extra test-side Flush(), FlyFrameCleanup itself unbound OM, released
            // frameRtv, and flushed deferred destruction of RTV + backing color texture.
            BR_REQUIRE(rtvSentinel.releasedByD3D11());
            BR_REQUIRE(colorTexSentinel.releasedByD3D11());
            if (tc.dropDsvBeforeExit) {
                // Proves OM DSV unbind + Flush destroyed DSV + backing depth texture.
                BR_REQUIRE(dsvSentinel.releasedByD3D11());
                BR_REQUIRE(depthTexSentinel.releasedByD3D11());
            } else {
                BR_REQUIRE(queryComRefCount(dsv.get()) == 1u);
                BR_REQUIRE(dsvSentinel.heldByD3D11());
                BR_REQUIRE(depthTexSentinel.heldByD3D11());
                dsv.reset();
                context->Flush();
                BR_REQUIRE(dsvSentinel.releasedByD3D11());
                BR_REQUIRE(depthTexSentinel.releasedByD3D11());
            }
        } else {
            // Steady-state normal exit intentionally skips Flush(); verify live DSV stayed
            // solely test-owned, then release and flush to confirm zero leaked references.
            BR_REQUIRE(queryComRefCount(dsv.get()) == 1u);
            BR_REQUIRE(dsvSentinel.heldByD3D11());
            BR_REQUIRE(depthTexSentinel.heldByD3D11());
            dsv.reset();
            context->Flush();
            BR_REQUIRE(rtvSentinel.releasedByD3D11());
            BR_REQUIRE(colorTexSentinel.releasedByD3D11());
            BR_REQUIRE(dsvSentinel.releasedByD3D11());
            BR_REQUIRE(depthTexSentinel.releasedByD3D11());
        }

        ownerSwapStandIn.reset();
        context->Flush();
        BR_REQUIRE(swapStandInSentinel.releasedByD3D11());
    }
}

std::size_t gUnavailableGpuTests = 0u;

void reportUnavailableGpuTest(const char* testName,
                              const char* detail,
                              HRESULT hr,
                              const D3D11DeviceDiagnostics& diag) {
    ++gUnavailableGpuTests;
    std::ostringstream oss;
    oss << "BoundaryRenderTests unavailable [" << testName << "]: " << detail
        << " (HRESULT 0x"
        << std::hex << std::uppercase << std::setw(8) << std::setfill('0')
        << static_cast<std::uint32_t>(hr) << std::dec << ") ["
        << formatDeviceDiagnostics(diag, false) << "]\n";
    std::cout << oss.str() << std::flush;
}

void testFlyFrameCleanupCompositionSwapChain(WarpHarness& harness) {
    using pp::detail::FlyComRef;
    using pp::detail::FlyFrameCleanup;

    constexpr const char* kTestName = "testFlyFrameCleanupCompositionSwapChain";
    ID3D11Device* const device = harness.device();
    ID3D11DeviceContext* const context = harness.context();
    BR_REQUIRE(device != nullptr && context != nullptr);

    ComRef<IDXGIDevice> dxgiDevice;
    BR_REQUIRE_HR(
        device->QueryInterface(
            __uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgiDevice.put())),
        "QueryInterface(IDXGIDevice)");
    BR_REQUIRE(dxgiDevice.get() != nullptr);

    ComRef<IDXGIAdapter> adapter;
    BR_REQUIRE_HR(dxgiDevice->GetAdapter(adapter.put()), "IDXGIDevice::GetAdapter");
    BR_REQUIRE(adapter.get() != nullptr);

    ComRef<IDXGIFactory> factory;
    BR_REQUIRE_HR(
        adapter->GetParent(
            __uuidof(IDXGIFactory), reinterpret_cast<void**>(factory.put())),
        "IDXGIAdapter::GetParent(IDXGIFactory)");
    BR_REQUIRE(factory.get() != nullptr);

    ComRef<IDXGIFactory2> factory2;
    const HRESULT factory2Hr = factory->QueryInterface(
        __uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory2.put()));
    if (factory2Hr == E_NOINTERFACE) {
        reportUnavailableGpuTest(
            kTestName,
            "IDXGIFactory2 unavailable via QueryInterface",
            factory2Hr,
            harness.deviceDiagnostics());
        return;
    }
    BR_REQUIRE_HR(factory2Hr, "QueryInterface(IDXGIFactory2)");
    BR_REQUIRE(factory2.get() != nullptr);

    constexpr UINT kInitialWidth = 32u;
    constexpr UINT kInitialHeight = 32u;
    constexpr UINT kBufferCount = 2u;
    constexpr DXGI_FORMAT kSwapFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

    DXGI_SWAP_CHAIN_DESC1 swapDesc{};
    swapDesc.Width = kInitialWidth;
    swapDesc.Height = kInitialHeight;
    swapDesc.Format = kSwapFormat;
    swapDesc.Stereo = FALSE;
    swapDesc.SampleDesc.Count = 1u;
    swapDesc.SampleDesc.Quality = 0u;
    swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapDesc.BufferCount = kBufferCount;
    swapDesc.Scaling = DXGI_SCALING_STRETCH;
    swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    swapDesc.Flags = 0u;

    // Real offscreen DXGI composition swapchain: no HWND, no visual attachment, no Present.
    ComRef<IDXGISwapChain1> swapChain1;
    HRESULT createHr = factory2->CreateSwapChainForComposition(
        device, &swapDesc, nullptr, swapChain1.put());
    if (createHr == DXGI_ERROR_INVALID_CALL ||
        createHr == E_INVALIDARG ||
        createHr == DXGI_ERROR_UNSUPPORTED ||
        createHr == E_NOTIMPL) {
        swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        createHr = factory2->CreateSwapChainForComposition(
            device, &swapDesc, nullptr, swapChain1.put());
    }
    if (createHr == DXGI_ERROR_UNSUPPORTED || createHr == E_NOTIMPL) {
        reportUnavailableGpuTest(
            kTestName,
            "CreateSwapChainForComposition unavailable",
            createHr,
            harness.deviceDiagnostics());
        return;
    }
    BR_REQUIRE_HR(createHr, "IDXGIFactory2::CreateSwapChainForComposition");
    BR_REQUIRE(swapChain1.get() != nullptr);

    // Declare after swapChain1 so any failing assertion unbinds and flushes before swapChain1 dies.
    struct ScopedContextCleanup {
        ID3D11DeviceContext* ctx = nullptr;
        ~ScopedContextCleanup() noexcept {
            if (ctx) {
                ctx->OMSetRenderTargets(0u, nullptr, nullptr);
                ctx->Flush();
            }
        }
    } unwindGuard{context};

    auto queryComRefCount = [](IUnknown* obj) noexcept -> ULONG {
        if (!obj) {
            return 0u;
        }
        obj->AddRef();
        return obj->Release();
    };

    auto requireOmBound = [&](ID3D11RenderTargetView* expectedRtv) {
        std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> rawRtvs{};
        ID3D11DepthStencilView* rawDsv = nullptr;
        context->OMGetRenderTargets(
            static_cast<UINT>(rawRtvs.size()), rawRtvs.data(), &rawDsv);
        std::array<ComRef<ID3D11RenderTargetView>, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> rtvs;
        for (std::size_t i = 0u; i < rawRtvs.size(); ++i) {
            *rtvs[i].put() = rawRtvs[i];
        }
        ComRef<ID3D11DepthStencilView> dsv;
        *dsv.put() = rawDsv;

        BR_REQUIRE(rtvs[0].get() == expectedRtv);
        for (std::size_t i = 1u; i < rtvs.size(); ++i) {
            BR_REQUIRE(!rtvs[i]);
        }
        BR_REQUIRE(!dsv);
    };

    struct SimulatedCompositionFrameError {};
    struct CompositionCleanupCase {
        bool clearFlushFlag;
        bool invalidateFrame;
        bool throwInScope;
        UINT nextWidth;
        UINT nextHeight;
    };

    constexpr CompositionCleanupCase kCases[] = {
        // 1. Normal exit (default flushContext == true): unbinds real backbuffer + flushes.
        {false, false, false, 48u, 24u},
        // 2. Normal exit (flushContext == false, invalidated frame): validity forces Flush().
        {true, true, false, 20u, 40u},
        // 3. Exceptional exit: stack unwind unbinds real backbuffer, releases RTV, and flushes.
        {false, false, true, 64u, 32u},
    };

    context->OMSetRenderTargets(0u, nullptr, nullptr);
    context->Flush();
    requireOmBound(nullptr);

    UINT expectedWidth = kInitialWidth;
    UINT expectedHeight = kInitialHeight;

    for (const CompositionCleanupCase& tc : kCases) {
        const ULONG baselineContextRefs = queryComRefCount(context);
        const ULONG baselineSwapChainRefs = queryComRefCount(swapChain1.get());
        BR_REQUIRE(baselineContextRefs >= 1u);
        BR_REQUIRE(baselineSwapChainRefs >= 1u);

        FlyComRef<ID3D11RenderTargetView> frameRtv;
        {
            ComRef<ID3D11Texture2D> backBuffer;
            BR_REQUIRE_HR(
                swapChain1->GetBuffer(
                    0u, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(backBuffer.put())),
                "IDXGISwapChain1::GetBuffer(0)");
            BR_REQUIRE(backBuffer.get() != nullptr);

            D3D11_TEXTURE2D_DESC bbDesc{};
            backBuffer->GetDesc(&bbDesc);
            BR_REQUIRE(bbDesc.Width == expectedWidth && bbDesc.Height == expectedHeight);
            BR_REQUIRE(bbDesc.Format == kSwapFormat);

            BR_REQUIRE_HR(
                device->CreateRenderTargetView(backBuffer.get(), nullptr, frameRtv.put()),
                "CreateRenderTargetView(composition backbuffer)");
            BR_REQUIRE(frameRtv.get() != nullptr);
        }

        const ULONG preAcquireContextRefs = queryComRefCount(context);
        const ULONG preAcquireSwapChainRefs = queryComRefCount(swapChain1.get());
        FlyComRef<ID3D11DeviceContext> frameContext =
            FlyComRef<ID3D11DeviceContext>::acquire(context);
        FlyComRef<IDXGISwapChain> frameSwapChain =
            FlyComRef<IDXGISwapChain>::acquire(swapChain1.get());
        BR_REQUIRE(frameContext && frameSwapChain);
        BR_REQUIRE(queryComRefCount(context) == preAcquireContextRefs + 1u);
        BR_REQUIRE(queryComRefCount(swapChain1.get()) == preAcquireSwapChainRefs + 1u);

        bool frameValid = true;
        bool allHeldDuringCheck = false;
        std::size_t validChecks = 0u;
        bool caught = false;
        auto isFrameStillValid = [&]() noexcept -> bool {
            ++validChecks;
            allHeldDuringCheck = static_cast<bool>(frameContext) &&
                                 static_cast<bool>(frameSwapChain) &&
                                 static_cast<bool>(frameRtv);
            return frameValid && allHeldDuringCheck;
        };

        try {
            FlyFrameCleanup cleanup{
                frameContext, frameSwapChain, frameRtv, isFrameStillValid};
            static_assert(std::is_nothrow_destructible_v<decltype(cleanup)>,
                          "FlyFrameCleanup with IDXGISwapChain must be nothrow-destructible");
            BR_REQUIRE(cleanup.flushContext);

            ID3D11RenderTargetView* rawRtv = frameRtv.get();
            frameContext->OMSetRenderTargets(1u, &rawRtv, nullptr);
            frameContext->ClearRenderTargetView(rawRtv, kClearColor.data());
            requireOmBound(rawRtv);

            if (tc.clearFlushFlag) {
                cleanup.flushContext = false;
            }
            if (tc.invalidateFrame) {
                frameValid = false;
            }
            if (tc.throwInScope) {
                throw SimulatedCompositionFrameError{};
            }
        } catch (const SimulatedCompositionFrameError&) {
            caught = true;
        }

        BR_REQUIRE(caught == tc.throwInScope);
        const std::size_t expectedValidChecks = tc.clearFlushFlag ? 1u : 0u;
        BR_REQUIRE(validChecks == expectedValidChecks);
        BR_REQUIRE(expectedValidChecks == 0u || allHeldDuringCheck);

        // Local frame handles released, refcounts restored, and real backbuffer unbound.
        BR_REQUIRE(!frameContext && !frameSwapChain && !frameRtv);
        BR_REQUIRE(queryComRefCount(context) == baselineContextRefs);
        BR_REQUIRE(queryComRefCount(swapChain1.get()) == baselineSwapChainRefs);
        requireOmBound(nullptr);

        // Immediate ResizeBuffers without any extra test-side OM unbind or Flush proves
        // FlyFrameCleanup released and flushed every backbuffer reference.
        BR_REQUIRE_HR(
            swapChain1->ResizeBuffers(
                kBufferCount, tc.nextWidth, tc.nextHeight, kSwapFormat, 0u),
            "IDXGISwapChain1::ResizeBuffers after FlyFrameCleanup");

        DXGI_SWAP_CHAIN_DESC1 resizedDesc{};
        BR_REQUIRE_HR(swapChain1->GetDesc1(&resizedDesc), "IDXGISwapChain1::GetDesc1");
        BR_REQUIRE(resizedDesc.Width == tc.nextWidth && resizedDesc.Height == tc.nextHeight);
        BR_REQUIRE(resizedDesc.Format == kSwapFormat);

        expectedWidth = tc.nextWidth;
        expectedHeight = tc.nextHeight;
    }

    // Confirm the final post-exception ResizeBuffers produced a live, usable backbuffer.
    {
        ComRef<ID3D11Texture2D> finalBackBuffer;
        BR_REQUIRE_HR(
            swapChain1->GetBuffer(
                0u,
                __uuidof(ID3D11Texture2D),
                reinterpret_cast<void**>(finalBackBuffer.put())),
            "IDXGISwapChain1::GetBuffer(0) after final ResizeBuffers");
        BR_REQUIRE(finalBackBuffer.get() != nullptr);

        D3D11_TEXTURE2D_DESC finalDesc{};
        finalBackBuffer->GetDesc(&finalDesc);
        BR_REQUIRE(finalDesc.Width == expectedWidth && finalDesc.Height == expectedHeight);
        BR_REQUIRE(finalDesc.Format == kSwapFormat);

        ComRef<ID3D11RenderTargetView> finalRtv;
        BR_REQUIRE_HR(
            device->CreateRenderTargetView(finalBackBuffer.get(), nullptr, finalRtv.put()),
            "CreateRenderTargetView(final resized composition backbuffer)");
        BR_REQUIRE(finalRtv.get() != nullptr);
    }
}

void testAnimatedTriangleWarpMotionAndRewind(WarpHarness& harness) {
    struct PixelMetrics {
        std::size_t coveredPixels = 0u;
        std::uint32_t minX = kWidth;
        std::uint32_t maxX = 0u;
        std::uint32_t minY = kHeight;
        std::uint32_t maxY = 0u;
        double centroidX = 0.0;
        double centroidY = 0.0;
        float minDepth = 1.0f;
        float maxDepth = 0.0f;
        std::size_t submittedBatches = 0u;
    };

    pp::ActorPlaybackScene playback = pp_test::makeAnimatedTriangle();
    BR_REQUIRE(playback.actorCount() == 1u && playback.animatedActorCount() == 1u);

    // Frame a fixed camera from the union world bounds across t = 0, 0.5, 1.0 s.
    pp::Bounds unionBounds{};
    bool hasUnionBounds = false;
    auto expandUnion = [&](const pp::Point& p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return;
        }
        if (!hasUnionBounds) {
            unionBounds.min = p;
            unionBounds.max = p;
            hasUnionBounds = true;
            return;
        }
        unionBounds.min.x = std::min(unionBounds.min.x, p.x);
        unionBounds.min.y = std::min(unionBounds.min.y, p.y);
        unionBounds.min.z = std::min(unionBounds.min.z, p.z);
        unionBounds.max.x = std::max(unionBounds.max.x, p.x);
        unionBounds.max.y = std::max(unionBounds.max.y, p.y);
        unionBounds.max.z = std::max(unionBounds.max.z, p.z);
    };

    for (const double sampleTime : {0.0, 0.5, 1.0}) {
        playback.evaluateAtTime(sampleTime);
        playback.updateFrame(pp::identityMatrix(), pp::Point{0.f, 0.f, 0.f});
        std::size_t seen = 0u;
        playback.forEachVisibleBatchWhile(
            pp::ModelPassFilter::OpaqueOnly,
            [&](const pp::PlacedModelBatch& b) -> bool {
                BR_REQUIRE(b.batch.vertices.size() >= 3u && b.batch.indices.size() >= 3u);
                for (const pp::SceneVertex& v : b.batch.vertices) {
                    expandUnion(pp::transformPoint(v.position, b.batch.world));
                }
                ++seen;
                return true;
            });
        BR_REQUIRE(seen == 1u);
    }
    BR_REQUIRE(hasUnionBounds);

    const pp::Point center{
        0.5f * (unionBounds.min.x + unionBounds.max.x),
        0.5f * (unionBounds.min.y + unionBounds.max.y),
        0.5f * (unionBounds.min.z + unionBounds.max.z),
    };
    const float spanX = std::max(0.0f, unionBounds.max.x - unionBounds.min.x);
    const float spanY = std::max(0.0f, unionBounds.max.y - unionBounds.min.y);
    const float spanZ = std::max(0.0f, unionBounds.max.z - unionBounds.min.z);
    const float maxExtent = std::max({spanX, spanY, spanZ, 0.1f});
    const float camDistance = maxExtent * 1.25f;
    const pp::Point eye{center.x, center.y, unionBounds.min.z - camDistance};
    const float nearPlane = std::max(0.05f, camDistance * 0.1f);
    const float farPlane = camDistance + spanZ + maxExtent * 10.0f;
    const pp::CameraMatrices cam = makeTestCamera(eye, pp::Point{0.f, 0.f, 1.f}, nearPlane, farPlane);
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    auto isClearPixel = [](const Rgba8& px) noexcept -> bool {
        return std::abs(static_cast<int>(px[0]) - static_cast<int>(kClearRgb[0])) <= 1 &&
               std::abs(static_cast<int>(px[1]) - static_cast<int>(kClearRgb[1])) <= 1 &&
               std::abs(static_cast<int>(px[2]) - static_cast<int>(kClearRgb[2])) <= 1;
    };

    auto sampleAndRender = [&](double t, const char* label, FrameReadback& outFrame) -> PixelMetrics {
        playback.evaluateAtTime(t);
        playback.updateFrame(cam.viewProjection, eye);
        harness.clear();

        PixelMetrics m{};
        playback.forEachVisibleBatchWhile(
            pp::ModelPassFilter::OpaqueOnly,
            [&](const pp::PlacedModelBatch& b) -> bool {
                BR_REQUIRE(b.batch.vertices.size() >= 3u && b.batch.indices.size() >= 3u);
                BR_REQUIRE_HR(harness.submit(target, b.batch), label);
                ++m.submittedBatches;
                return true;
            });
        BR_REQUIRE(m.submittedBatches == 1u);

        outFrame = harness.readback();
        double sumX = 0.0;
        double sumY = 0.0;
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8& px = outFrame.pixel(x, y);
                const bool colorHit = !isClearPixel(px);
                const bool depthHit = outFrame.hasDepth && (outFrame.depthAt(x, y) < 1.0f);
                if (!colorHit && !depthHit) {
                    continue;
                }
                ++m.coveredPixels;
                m.minX = std::min(m.minX, x);
                m.maxX = std::max(m.maxX, x);
                m.minY = std::min(m.minY, y);
                m.maxY = std::max(m.maxY, y);
                sumX += static_cast<double>(x);
                sumY += static_cast<double>(y);
                if (outFrame.hasDepth) {
                    const float d = outFrame.depthAt(x, y);
                    m.minDepth = std::min(m.minDepth, d);
                    m.maxDepth = std::max(m.maxDepth, d);
                }
            }
        }
        if (m.coveredPixels > 0u) {
            m.centroidX = sumX / static_cast<double>(m.coveredPixels);
            m.centroidY = sumY / static_cast<double>(m.coveredPixels);
        }

        std::cout << "animated_triangle_warp sample=" << label
                  << " time=" << std::fixed << std::setprecision(2) << t
                  << " batches=" << m.submittedBatches
                  << " pixels=" << m.coveredPixels;
        if (m.coveredPixels > 0u) {
            std::cout << " bbox=[" << m.minX << ".." << m.maxX << "," << m.minY << ".." << m.maxY << "]"
                      << " centroid=(" << std::setprecision(2) << m.centroidX << "," << m.centroidY << ")";
            if (outFrame.hasDepth) {
                std::cout << " depth=[" << std::setprecision(4) << m.minDepth << ".." << m.maxDepth << "]";
            }
        }
        std::cout << '\n';
        return m;
    };

    FrameReadback frame0{};
    FrameReadback frame05{};
    FrameReadback frame1{};
    FrameReadback frameRewind{};

    const PixelMetrics m0 = sampleAndRender(0.0, "t0", frame0);
    const PixelMetrics m05 = sampleAndRender(0.5, "t0.5", frame05);
    const PixelMetrics m1 = sampleAndRender(1.0, "t1", frame1);
    const PixelMetrics mRewind = sampleAndRender(0.0, "rewind_t0", frameRewind);

    // Visible pixel coverage across all samples.
    BR_REQUIRE(m0.coveredPixels >= 50u);
    BR_REQUIRE(m05.coveredPixels >= 50u);
    BR_REQUIRE(m1.coveredPixels >= 50u);
    BR_REQUIRE(mRewind.coveredPixels == m0.coveredPixels);

    // Expected upward world +Y motion maps to decreasing screen Y in D3D top-down coordinates.
    BR_REQUIRE(m0.centroidY > m05.centroidY && m05.centroidY > m1.centroidY);
    BR_REQUIRE(m0.minY > m05.minY && m05.minY > m1.minY);
    BR_REQUIRE(m0.maxY > m05.maxY && m05.maxY > m1.maxY);
    BR_REQUIRE(std::abs(m05.centroidX - m0.centroidX) < 3.0);
    BR_REQUIRE(std::abs(m1.centroidX - m0.centroidX) < 3.0);
    BR_REQUIRE(m05.coveredPixels > m0.coveredPixels && m1.coveredPixels > m05.coveredPixels);

    BR_REQUIRE(frame0.color != frame05.color);
    BR_REQUIRE(frame05.color != frame1.color);
    BR_REQUIRE(frame0.color != frame1.color);

    // Exact repeat after rewinding from t = 1.0 s back to t = 0.0 s.
    BR_REQUIRE(frameRewind.color == frame0.color);
    BR_REQUIRE(frameRewind.hasDepth == frame0.hasDepth);
    if (frameRewind.hasDepth) {
        BR_REQUIRE(frameRewind.depth == frame0.depth);
    }
}

void testFieldScreenFlashBatchAndTimer() {
    pp::d3d11::FieldScreenFlashTimer timer;
    BR_REQUIRE(!timer.active());
    BR_REQUIRE(timer.params().alpha == 0.f);

    // SPlayer::vtable[37] (0x004B669C) constants: arg0=1.125f, rgba=(1,0,0,0.8f)
    timer.trigger(1.125f, 1.0f, 0.0f, 0.0f, 0.8f);
    BR_REQUIRE(timer.active());
    const pp::d3d11::FieldScreenFlashParams initial = timer.params();
    BR_REQUIRE(std::fabs(initial.r - 1.0f) < 1e-5f);
    BR_REQUIRE(std::fabs(initial.g - 0.0f) < 1e-5f);
    BR_REQUIRE(std::fabs(initial.b - 0.0f) < 1e-5f);
    BR_REQUIRE(std::fabs(initial.alpha - 0.8f) < 1e-5f);

    pp::Viewport vp{0.f, 0.f, 640.f, 360.f};
    pp::DrawBatch batch{};
    BR_REQUIRE(pp::d3d11::buildFieldScreenFlashBatch(vp, initial, batch));
    BR_REQUIRE(batch.vertices.size() == 4u && batch.indices.size() == 6u);
    BR_REQUIRE(batch.state.depth == pp::DepthMode::Disabled);
    BR_REQUIRE(batch.state.alpha == pp::AlphaMode::AlphaBlend);
    BR_REQUIRE(!batch.fog.enabled);
    BR_REQUIRE(batch.vertices[0].color[0] == 255u && batch.vertices[0].color[1] == 0u &&
               batch.vertices[0].color[2] == 0u && batch.vertices[0].alpha == 204u);

    timer.advance(0.5625f);
    BR_REQUIRE(timer.active());
    BR_REQUIRE(std::fabs(timer.params().alpha - 0.4f) < 1e-4f);

    timer.advance(0.5625f);
    BR_REQUIRE(!timer.active());
    BR_REQUIRE(timer.params().alpha == 0.f);

    pp::DrawBatch emptyBatch{};
    BR_REQUIRE(pp::d3d11::buildFieldScreenFlashBatch(vp, timer.params(), emptyBatch));
    BR_REQUIRE(emptyBatch.indices.empty());

    timer.trigger(0.f, 1.f, 0.f, 0.f, 0.8f);
    BR_REQUIRE(!timer.active());
}

void testFieldOutOfBoundsBannerBatchAndTimer() {
    pp::d3d11::FieldOutOfBoundsBannerTimer timer;
    BR_REQUIRE(!timer.active());
    BR_REQUIRE(timer.params().opacity == 0.f);
    BR_REQUIRE(timer.messageKey() == nullptr);

    // SPlayer::vtable[26] (0x004B6BD0..0x004B6BE1): "screens.scr:outofbounds", 5000 ms
    static constexpr const char* kKey = "screens.scr:outofbounds";
    timer.trigger(5.0f, kKey);
    BR_REQUIRE(timer.active());
    BR_REQUIRE(timer.messageKey() == kKey);
    const pp::d3d11::FieldOutOfBoundsBannerParams initial = timer.params();
    BR_REQUIRE(std::fabs(initial.opacity - 1.0f) < 1e-5f);
    BR_REQUIRE(initial.messageKey == kKey);

    pp::Viewport vp{0.f, 0.f, 640.f, 360.f};
    pp::DrawBatch batch{};
    BR_REQUIRE(pp::d3d11::buildFieldOutOfBoundsBannerBatch(vp, initial, batch));
    // Backdrop + 4 border strips (5 quads) + centered 5x7 shadow+foreground glyph runs for "OUT OF BOUNDS".
    BR_REQUIRE(batch.vertices.size() > 24u && batch.indices.size() > 36u);
    BR_REQUIRE((batch.vertices.size() % 4u) == 0u && (batch.indices.size() % 6u) == 0u);
    BR_REQUIRE(batch.state.depth == pp::DepthMode::Disabled);
    BR_REQUIRE(batch.state.alpha == pp::AlphaMode::AlphaBlend);
    BR_REQUIRE(!batch.fog.enabled);

    // Explicit displayText override (ready for localized screens.scr strings).
    pp::d3d11::FieldOutOfBoundsBannerParams overrideParams = initial;
    overrideParams.displayText = "STOP";
    pp::DrawBatch overrideBatch{};
    BR_REQUIRE(pp::d3d11::buildFieldOutOfBoundsBannerBatch(vp, overrideParams, overrideBatch));
    BR_REQUIRE(overrideBatch.vertices.size() > 24u && overrideBatch.vertices.size() < batch.vertices.size());

    // Without any messageKey/displayText, falls back to the 6-quad indicator bar (24 verts, 36 indices).
    pp::d3d11::FieldOutOfBoundsBannerParams fallbackParams = initial;
    fallbackParams.messageKey = nullptr;
    fallbackParams.displayText = nullptr;
    pp::DrawBatch fallbackBatch{};
    BR_REQUIRE(pp::d3d11::buildFieldOutOfBoundsBannerBatch(vp, fallbackParams, fallbackBatch));
    BR_REQUIRE(fallbackBatch.vertices.size() == 24u && fallbackBatch.indices.size() == 36u);

    // Still solid before final 0.5s fade window.
    timer.advance(4.25f);
    BR_REQUIRE(timer.active());
    BR_REQUIRE(std::fabs(timer.params().opacity - 1.0f) < 1e-5f);

    // Halfway through the 0.5s fade window.
    timer.advance(0.5f);
    BR_REQUIRE(timer.active());
    BR_REQUIRE(std::fabs(timer.params().opacity - 0.5f) < 1e-4f);

    // Expired at 5.0s.
    timer.advance(0.25f);
    BR_REQUIRE(!timer.active());
    BR_REQUIRE(timer.params().opacity == 0.f);
    BR_REQUIRE(timer.messageKey() == nullptr);

    pp::DrawBatch emptyBatch{};
    BR_REQUIRE(pp::d3d11::buildFieldOutOfBoundsBannerBatch(vp, timer.params(), emptyBatch));
    BR_REQUIRE(emptyBatch.indices.empty());

    timer.trigger(0.f, kKey);
    BR_REQUIRE(!timer.active());
}

void testFieldHudTextBatchAndGlyphs() {
    // Uppercase/lowercase folding and punctuation coverage.
    const std::uint8_t* gA = pp::d3d11::field_reticle_detail::lookupGlyph5x7('A');
    const std::uint8_t* ga = pp::d3d11::field_reticle_detail::lookupGlyph5x7('a');
    const std::uint8_t* g0 = pp::d3d11::field_reticle_detail::lookupGlyph5x7('0');
    const std::uint8_t* gSpace = pp::d3d11::field_reticle_detail::lookupGlyph5x7(' ');
    BR_REQUIRE(gA == ga && gA != nullptr && g0 != nullptr && gSpace != nullptr);
    BR_REQUIRE(gSpace[0] == 0u && gSpace[3] == 0u && gSpace[6] == 0u);

    pp::Viewport vp{0.f, 0.f, 640.f, 360.f};
    pp::d3d11::FieldHudTextParams params{};
    params.text = "AMMO 5/20";
    params.xPx = 16.f;
    params.yPx = 20.f;
    params.pixelSize = 2.f;
    params.shadow = false;

    pp::DrawBatch batchNoShadow{};
    BR_REQUIRE(pp::d3d11::buildFieldHudTextBatch(vp, params, batchNoShadow));
    BR_REQUIRE(!batchNoShadow.vertices.empty());
    BR_REQUIRE((batchNoShadow.vertices.size() % 4u) == 0u);
    BR_REQUIRE(batchNoShadow.indices.size() == (batchNoShadow.vertices.size() / 4u) * 6u);
    BR_REQUIRE(batchNoShadow.state.depth == pp::DepthMode::Disabled);
    BR_REQUIRE(batchNoShadow.state.alpha == pp::AlphaMode::AlphaBlend);
    BR_REQUIRE(!batchNoShadow.fog.enabled);

    // Shadow doubles vertex count cleanly.
    params.shadow = true;
    pp::DrawBatch batchWithShadow{};
    BR_REQUIRE(pp::d3d11::buildFieldHudTextBatch(vp, params, batchWithShadow));
    BR_REQUIRE(batchWithShadow.vertices.size() == batchNoShadow.vertices.size() * 2u);

    // Centered X produces symmetric NDC bounds around 0.
    params.centeredX = true;
    params.shadow = false;
    pp::DrawBatch batchCentered{};
    BR_REQUIRE(pp::d3d11::buildFieldHudTextBatch(vp, params, batchCentered));
    float minX = 1e9f;
    float maxX = -1e9f;
    for (const pp::SceneVertex& v : batchCentered.vertices) {
        if (v.position.x < minX) minX = v.position.x;
        if (v.position.x > maxX) maxX = v.position.x;
    }
    BR_REQUIRE(std::fabs(minX + maxX) < 0.02f);

    // Empty / disabled / zero-opacity skip cleanly.
    params.text = "";
    pp::DrawBatch emptyBatch{};
    BR_REQUIRE(pp::d3d11::buildFieldHudTextBatch(vp, params, emptyBatch));
    BR_REQUIRE(emptyBatch.indices.empty());

    // Invalid pixelSize rejected.
    params.text = "OK";
    params.pixelSize = 0.f;
    BR_REQUIRE(!pp::d3d11::buildFieldHudTextBatch(vp, params, emptyBatch));
}

void testFieldHudTextAndBannerWarp(WarpHarness& harness) {
    pp::d3d11::FieldReticleOverlay overlay{};
    BR_REQUIRE(SUCCEEDED(overlay.initialize(harness.device())));
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    auto isClearPixel = [](const Rgba8& px) noexcept -> bool {
        return std::abs(static_cast<int>(px[0]) - static_cast<int>(kClearRgb[0])) <= 1 &&
               std::abs(static_cast<int>(px[1]) - static_cast<int>(kClearRgb[1])) <= 1 &&
               std::abs(static_cast<int>(px[2]) - static_cast<int>(kClearRgb[2])) <= 1;
    };

    // 1. Render HUD status lines (top-left wind, bottom-left weapon/ammo/zoom) on a clear target.
    harness.clear();
    pp::d3d11::FieldHudTextParams windParams{};
    windParams.text = "WIND NE 045  5.2 MPS";
    windParams.xPx = 16.f;
    windParams.yPx = 16.f;
    windParams.pixelSize = 2.f;
    windParams.color = pp::d3d11::FieldReticleColor{226u, 240u, 250u, 236u};
    BR_REQUIRE(SUCCEEDED(overlay.drawHudText(harness.renderer(), target, windParams)));

    pp::d3d11::FieldHudTextParams ammoParams{};
    ammoParams.text = "RIFLE [DMG]  5/20  Z2";
    ammoParams.xPx = 16.f;
    ammoParams.yPx = static_cast<float>(kHeight) - 14.f - 16.f;
    ammoParams.pixelSize = 2.f;
    ammoParams.color = pp::d3d11::FieldReticleColor{246u, 250u, 220u, 244u};
    BR_REQUIRE(SUCCEEDED(overlay.drawHudText(harness.renderer(), target, ammoParams)));

    const FrameReadback hudFrame = harness.readback();
    std::size_t topBandNonClear = 0u;
    std::size_t midBandNonClear = 0u;
    std::size_t bottomBandNonClear = 0u;
    for (std::uint32_t y = 0u; y < kHeight; ++y) {
        for (std::uint32_t x = 0u; x < kWidth; ++x) {
            if (isClearPixel(hudFrame.pixel(x, y))) {
                continue;
            }
            if (y < 48u) {
                ++topBandNonClear;
            } else if (y >= 96u && y < 160u) {
                ++midBandNonClear;
            } else if (y >= kHeight - 48u) {
                ++bottomBandNonClear;
            }
        }
    }
    BR_REQUIRE(topBandNonClear >= 50u);
    BR_REQUIRE(bottomBandNonClear >= 50u);
    BR_REQUIRE(midBandNonClear == 0u);

    // 2. Render SPlayer[26] OOB banner with centered shadowed bitmap text.
    harness.clear();
    pp::d3d11::FieldOutOfBoundsBannerParams banner{};
    banner.opacity = 1.0f;
    banner.displayText = "OUT OF BOUNDS";
    BR_REQUIRE(SUCCEEDED(overlay.drawOutOfBoundsBanner(harness.renderer(), target, banner)));

    const FrameReadback bannerFrame = harness.readback();
    std::size_t bannerNonClear = 0u;
    std::size_t brightTextPixels = 0u;
    std::size_t topCornerNonClear = 0u;
    for (std::uint32_t y = 0u; y < kHeight; ++y) {
        for (std::uint32_t x = 0u; x < kWidth; ++x) {
            const Rgba8 px = bannerFrame.pixel(x, y);
            if (isClearPixel(px)) {
                continue;
            }
            if (y < 24u && x < 24u) {
                ++topCornerNonClear;
            }
            if (y >= 16u && y < kHeight - 16u) {
                ++bannerNonClear;
                // Text glyph foreground is brighter than the banner fill.
                if (px[0] >= 220u && px[1] >= 210u && px[2] >= 200u) {
                    ++brightTextPixels;
                }
            }
        }
    }
    BR_REQUIRE(bannerNonClear >= 200u);
    BR_REQUIRE(brightTextPixels >= 40u);
    BR_REQUIRE(topCornerNonClear == 0u);
}

void testFieldRailTrailBatch() {
    pp::d3d11::FieldRailTrailRenderParams params{};
    params.viewProjection = pp::identityMatrix();
    params.cameraEye = pp::Point{0.f, 0.f, -2.f};
    params.outerHalfWidth = 0.08f;
    params.coreHalfWidth = 0.025f;
    params.useDepthReadOnly = true;

    pp::DrawBatch batch{};
    // Empty input emits zero vertices.
    BR_REQUIRE(pp::d3d11::buildFieldRailTrailBatch(nullptr, 0u, params, batch));
    BR_REQUIRE(batch.vertices.empty());
    BR_REQUIRE(batch.indices.empty());

    // Invalid/expired frames and degenerate zero-length segment are skipped.
    const pp::d3d11::FieldRailTrailSegment skipped[] = {
        {pp::Point{-0.5f, 0.f, 0.f}, pp::Point{0.5f, 0.f, 0.f}, -1},
        {pp::Point{-0.5f, 0.f, 0.f}, pp::Point{0.5f, 0.f, 0.f}, 11},
        {pp::Point{0.f, 0.f, 0.f}, pp::Point{0.f, 0.f, 0.f}, 0},
    };
    BR_REQUIRE(pp::d3d11::buildFieldRailTrailBatch(skipped, 3u, params, batch));
    BR_REQUIRE(batch.vertices.empty());
    BR_REQUIRE(batch.indices.empty());

    // Valid frame 0 emits outer glow quad + core quad (8 verts, 12 indices), DepthMode::ReadOnly.
    const pp::d3d11::FieldRailTrailSegment f0{pp::Point{-0.6f, 0.f, 0.f}, pp::Point{0.6f, 0.f, 0.f}, 0};
    BR_REQUIRE(pp::d3d11::buildFieldRailTrailBatch(&f0, 1u, params, batch));
    BR_REQUIRE(batch.vertices.size() == 8u);
    BR_REQUIRE(batch.indices.size() == 12u);
    BR_REQUIRE(batch.state.depth == pp::DepthMode::ReadOnly);
    const std::uint8_t a0Outer = batch.vertices[0].alpha;
    const std::uint8_t a0Core = batch.vertices[4].alpha;

    // Frame 9 fades monotonically relative to frame 0.
    const pp::d3d11::FieldRailTrailSegment f9{pp::Point{-0.6f, 0.f, 0.f}, pp::Point{0.6f, 0.f, 0.f}, 9};
    BR_REQUIRE(pp::d3d11::buildFieldRailTrailBatch(&f9, 1u, params, batch));
    BR_REQUIRE(batch.vertices.size() == 8u);
    const std::uint8_t a9Outer = batch.vertices[0].alpha;
    const std::uint8_t a9Core = batch.vertices[4].alpha;
    BR_REQUIRE(a0Outer > a9Outer);
    BR_REQUIRE(a0Core > a9Core);
    BR_REQUIRE(a9Core > 0u);

    // selectRailTrailFrameSrv picks exact slot SRV or falls back for null / out-of-range.
    auto* dummyFallback = reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<std::uintptr_t>(0x100u));
    auto* dummyFrame0 = reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<std::uintptr_t>(0x200u));
    auto* dummyFrame10 = reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<std::uintptr_t>(0x300u));
    std::array<ID3D11ShaderResourceView*, pp::d3d11::kRailTrailSrvFrameCount> srvs{};
    srvs[0] = dummyFrame0;
    srvs[10] = dummyFrame10;
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(0, nullptr, dummyFallback) == dummyFallback);
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(0, &srvs, dummyFallback) == dummyFrame0);
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(1, &srvs, dummyFallback) == dummyFallback);
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(10, &srvs, dummyFallback) == dummyFrame10);
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(-1, &srvs, dummyFallback) == dummyFallback);
    BR_REQUIRE(pp::d3d11::selectRailTrailFrameSrv(11, &srvs, dummyFallback) == dummyFallback);

    // Corpus STX basename mapping matches SRailTrail frame count (0x005F3FAC..0x005F3E6C).
    BR_REQUIRE(pp::railTrailFrameStxBasename(0) != nullptr);
    BR_REQUIRE(std::strcmp(pp::railTrailFrameStxBasename(0), "rail_trail0000.stx") == 0);
    BR_REQUIRE(std::strcmp(pp::railTrailFrameStxBasename(10), "rail_trail0010.stx") == 0);
    BR_REQUIRE(pp::railTrailFrameStxBasename(-1) == nullptr);
    BR_REQUIRE(pp::railTrailFrameStxBasename(11) == nullptr);
}

void testFieldRailTrailWarp(WarpHarness& harness) {
    pp::d3d11::FieldReticleOverlay overlay{};
    BR_REQUIRE(SUCCEEDED(overlay.initialize(harness.device())));
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    auto rgbDeltaSum = [](const FrameReadback& frame, std::size_t& outNonClear,
                          std::size_t& outTopCorner) -> std::uint64_t {
        std::uint64_t sum = 0u;
        outNonClear = 0u;
        outTopCorner = 0u;
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8 px = frame.pixel(x, y);
                const int dr = std::abs(static_cast<int>(px[0]) - static_cast<int>(kClearRgb[0]));
                const int dg = std::abs(static_cast<int>(px[1]) - static_cast<int>(kClearRgb[1]));
                const int db = std::abs(static_cast<int>(px[2]) - static_cast<int>(kClearRgb[2]));
                if (dr > 1 || dg > 1 || db > 1) {
                    ++outNonClear;
                    sum += static_cast<std::uint64_t>(dr + dg + db);
                    if (x < 24u && y < 24u) {
                        ++outTopCorner;
                    }
                }
            }
        }
        return sum;
    };

    pp::d3d11::FieldRailTrailRenderParams params{};
    params.viewProjection = pp::identityMatrix();
    params.cameraEye = pp::Point{0.f, 0.f, -2.f};
    params.outerHalfWidth = 0.08f;
    params.coreHalfWidth = 0.025f;
    params.useDepthReadOnly = false;

    // 1. Frame 0 renders a bright horizontal beam across the center, leaving top-left clear.
    harness.clear();
    const pp::d3d11::FieldRailTrailSegment f0{pp::Point{-0.7f, 0.f, 0.f}, pp::Point{0.7f, 0.f, 0.f}, 0};
    BR_REQUIRE(SUCCEEDED(overlay.drawRailTrails(harness.renderer(), target, &f0, 1u, params)));
    std::size_t nonClear0 = 0u;
    std::size_t corner0 = 0u;
    const std::uint64_t energy0 = rgbDeltaSum(harness.readback(), nonClear0, corner0);
    BR_REQUIRE(nonClear0 >= 500u);
    BR_REQUIRE(corner0 == 0u);

    // 2. Frame 9 fades strictly dimmer than frame 0.
    harness.clear();
    const pp::d3d11::FieldRailTrailSegment f9{pp::Point{-0.7f, 0.f, 0.f}, pp::Point{0.7f, 0.f, 0.f}, 9};
    BR_REQUIRE(SUCCEEDED(overlay.drawRailTrails(harness.renderer(), target, &f9, 1u, params)));
    std::size_t nonClear9 = 0u;
    std::size_t corner9 = 0u;
    const std::uint64_t energy9 = rgbDeltaSum(harness.readback(), nonClear9, corner9);
    BR_REQUIRE(nonClear9 > 0u);
    BR_REQUIRE(energy9 < energy0);
    BR_REQUIRE(corner9 == 0u);

    // 3. Expired frame (>= 11) leaves target completely clear.
    harness.clear();
    const pp::d3d11::FieldRailTrailSegment fExp{pp::Point{-0.7f, 0.f, 0.f}, pp::Point{0.7f, 0.f, 0.f}, 11};
    BR_REQUIRE(SUCCEEDED(overlay.drawRailTrails(harness.renderer(), target, &fExp, 1u, params)));
    std::size_t nonClearExp = 0u;
    std::size_t cornerExp = 0u;
    (void)rgbDeltaSum(harness.readback(), nonClearExp, cornerExp);
    BR_REQUIRE(nonClearExp == 0u);

    // 4. Stored per-frame SRV binding modulates frame 0 automatically when params.frameSrvs is null.
    BR_REQUIRE(overlay.loadedRailTrailFrameCount() == 0u);
    BR_REQUIRE(overlay.railTrailFrameSrvs() == nullptr);
    BR_REQUIRE(!overlay.setRailTrailFrameSrv(pp::d3d11::kRailTrailSrvFrameCount, {}));

    D3D11_TEXTURE2D_DESC redDesc{};
    redDesc.Width = 1u;
    redDesc.Height = 1u;
    redDesc.MipLevels = 1u;
    redDesc.ArraySize = 1u;
    redDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    redDesc.SampleDesc.Count = 1u;
    redDesc.Usage = D3D11_USAGE_IMMUTABLE;
    redDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const std::uint32_t redPixel = 0xFF0000FFu; // R=255, G=0, B=0, A=255
    D3D11_SUBRESOURCE_DATA redInit{};
    redInit.pSysMem = &redPixel;
    redInit.SysMemPitch = sizeof(redPixel);
    pp::d3d11::ComRef<ID3D11Texture2D> redTex;
    BR_REQUIRE(SUCCEEDED(harness.device()->CreateTexture2D(&redDesc, &redInit, redTex.put())));
    D3D11_SHADER_RESOURCE_VIEW_DESC redSrvDesc{};
    redSrvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    redSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    redSrvDesc.Texture2D.MipLevels = 1u;
    pp::d3d11::ComRef<ID3D11ShaderResourceView> redSrv;
    BR_REQUIRE(SUCCEEDED(harness.device()->CreateShaderResourceView(redTex.get(), &redSrvDesc, redSrv.put())));

    BR_REQUIRE(overlay.setRailTrailFrameSrv(0u, std::move(redSrv)));
    BR_REQUIRE(overlay.loadedRailTrailFrameCount() == 1u);
    BR_REQUIRE(overlay.railTrailFrameSrvs() != nullptr);

    harness.clear();
    BR_REQUIRE(SUCCEEDED(overlay.drawRailTrails(harness.renderer(), target, &f0, 1u, params)));
    const FrameReadback redFrame = harness.readback();
    std::uint64_t blueSumWhite = 0u;
    std::uint64_t blueSumRed = 0u;
    // Compare center-line blue channel against cleared background (blue channel stays near clear when red SRV bound).
    for (std::uint32_t x = kWidth / 4u; x < (3u * kWidth) / 4u; ++x) {
        const Rgba8 px = redFrame.pixel(x, kHeight / 2u);
        blueSumRed += static_cast<std::uint64_t>(std::abs(static_cast<int>(px[2]) - static_cast<int>(kClearRgb[2])));
        blueSumWhite += static_cast<std::uint64_t>(std::abs(static_cast<int>(px[0]) - static_cast<int>(kClearRgb[0])));
    }
    BR_REQUIRE(blueSumWhite > 0u);
    BR_REQUIRE(blueSumRed == 0u);

    overlay.clearRailTrailFrameSrvs();
    BR_REQUIRE(overlay.loadedRailTrailFrameCount() == 0u);
    BR_REQUIRE(overlay.railTrailFrameSrvs() == nullptr);
}

void testFieldNightVisionOverlayWarp(WarpHarness& harness) {
    pp::d3d11::FieldReticleOverlay overlay{};
    BR_REQUIRE(SUCCEEDED(overlay.initialize(harness.device())));
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();

    // 1. Inactive overlay leaves center pixel identical to clear color.
    harness.clear();
    const auto offParams = pp::d3d11::makeNightVisionOverlayParams(false, true);
    BR_REQUIRE(SUCCEEDED(overlay.drawScreenFlash(harness.renderer(), target, offParams)));
    const Rgba8 pxOff = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    BR_REQUIRE(std::abs(static_cast<int>(pxOff[0]) - static_cast<int>(kClearRgb[0])) <= 1);
    BR_REQUIRE(std::abs(static_cast<int>(pxOff[1]) - static_cast<int>(kClearRgb[1])) <= 1);
    BR_REQUIRE(std::abs(static_cast<int>(pxOff[2]) - static_cast<int>(kClearRgb[2])) <= 1);

    // 2. Disabled overlay leaves center pixel identical to clear color even if active.
    harness.clear();
    const auto disabledParams = pp::d3d11::makeNightVisionOverlayParams(true, false);
    BR_REQUIRE(SUCCEEDED(overlay.drawScreenFlash(harness.renderer(), target, disabledParams)));
    const Rgba8 pxDisabled = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    BR_REQUIRE(std::abs(static_cast<int>(pxDisabled[0]) - static_cast<int>(kClearRgb[0])) <= 1);
    BR_REQUIRE(std::abs(static_cast<int>(pxDisabled[1]) - static_cast<int>(kClearRgb[1])) <= 1);
    BR_REQUIRE(std::abs(static_cast<int>(pxDisabled[2]) - static_cast<int>(kClearRgb[2])) <= 1);

    // 3. Active overlay tints viewport green over clear color.
    harness.clear();
    const auto onParams = pp::d3d11::makeNightVisionOverlayParams(true, true);
    BR_REQUIRE(SUCCEEDED(overlay.drawScreenFlash(harness.renderer(), target, onParams)));
    const Rgba8 pxOn = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    const int dR = static_cast<int>(pxOn[0]) - static_cast<int>(pxOff[0]);
    const int dG = static_cast<int>(pxOn[1]) - static_cast<int>(pxOff[1]);
    const int dB = static_cast<int>(pxOn[2]) - static_cast<int>(pxOff[2]);
    BR_REQUIRE(dG > 20);
    BR_REQUIRE(dG > dR && dG > dB);
}

void testNightVisionSceneTintWarp(WarpHarness& harness) {
    // SD3D6Parser::vtable[135]/[136] (0x005131F0..0x005132A0, vt=0x005C4AE4):
    // night vision forces scene RGB tint to (0.0f, 1.0f, 0.0f) on submitted batches.
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    const Rgb8 kTintSampleRgb{{200u, 180u, 160u}};
    const SyntheticSolidTexture sampleTex = createSolidRgba8Texture(
        harness.device(), kTintSampleRgb, "CreateTexture2D/SRV(night vision scene tint)");
    pp::DrawBatch batch{};
    batch.texture = pp::TextureRef{1u, true, "synthetic_nv_tint"};
    batch.world = pp::identityMatrix();
    batch.viewProjection = pp::identityMatrix();
    batch.state.depth = pp::DepthMode::Disabled;
    batch.state.cull = pp::CullMode::None;
    batch.state.alpha = pp::AlphaMode::Opaque;
    batch.state.vertexColor = pp::VertexColorMode::Ignore;
    batch.vertices = {
        {{-1.f, -1.f, 0.5f}, 0.f, 1.f, {255u, 255u, 255u}, 255u},
        {{-1.f,  1.f, 0.5f}, 0.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f,  1.f, 0.5f}, 1.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f, -1.f, 0.5f}, 1.f, 1.f, {255u, 255u, 255u}, 255u},
    };
    batch.indices = {0u, 1u, 2u, 0u, 2u, 3u};

    BR_REQUIRE(!harness.renderer().nightVisionActive());
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, batch, sampleTex.srv.get())));
    const Rgba8 pxNormal = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    BR_REQUIRE(std::abs(static_cast<int>(pxNormal[0]) - 200) <= 2);
    BR_REQUIRE(std::abs(static_cast<int>(pxNormal[1]) - 180) <= 2);
    BR_REQUIRE(std::abs(static_cast<int>(pxNormal[2]) - 160) <= 2);

    harness.renderer().setNightVisionActive(true);
    BR_REQUIRE(harness.renderer().nightVisionActive());
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, batch, sampleTex.srv.get())));
    const Rgba8 pxNv = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    // Night vision is now a green-amplified luminance tint: g = lum^1.15*0.78+0.015, r = 0.16g, b = 0.20g (dimmer phosphor).
    BR_REQUIRE(static_cast<int>(pxNv[1]) > static_cast<int>(pxNv[0]) + 40);
    BR_REQUIRE(static_cast<int>(pxNv[1]) > static_cast<int>(pxNv[2]) + 40);
    BR_REQUIRE(pxNv[1] >= 100u && pxNv[1] <= 175u);

    harness.renderer().setNightVisionActive(false);
    BR_REQUIRE(!harness.renderer().nightVisionActive());
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, batch, sampleTex.srv.get())));
    const Rgba8 pxRestored = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    BR_REQUIRE(pxRestored[0] == pxNormal[0] && pxRestored[1] == pxNormal[1] &&
               pxRestored[2] == pxNormal[2]);

    // Dynamic SD3D6Parser::vtable[135]/[136] handle table verification.
    BR_REQUIRE(harness.renderer().activeNightVisionEffectCount() == 0u);
    BR_REQUIRE(!harness.renderer().deactivateNightVisionEffect(-1));
    BR_REQUIRE(!harness.renderer().deactivateNightVisionEffect(0));
    const std::int32_t h0 = harness.renderer().activateNightVisionEffect();
    const std::int32_t h1 = harness.renderer().activateNightVisionEffect();
    BR_REQUIRE(h0 >= 0 && h1 >= 0 && h0 != h1);
    BR_REQUIRE(harness.renderer().activeNightVisionEffectCount() == 2u);
    BR_REQUIRE(harness.renderer().nightVisionActive());
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, batch, sampleTex.srv.get())));
    const Rgba8 pxHandleNv = harness.readback().pixel(kWidth / 2u, kHeight / 2u);
    BR_REQUIRE(static_cast<int>(pxHandleNv[1]) > static_cast<int>(pxHandleNv[0]) + 40);
    BR_REQUIRE(static_cast<int>(pxHandleNv[1]) > static_cast<int>(pxHandleNv[2]) + 40);
    BR_REQUIRE(pxHandleNv[1] >= 100u && pxHandleNv[1] <= 175u);
    BR_REQUIRE(harness.renderer().deactivateNightVisionEffect(h0));
    BR_REQUIRE(!harness.renderer().deactivateNightVisionEffect(h0));
    BR_REQUIRE(harness.renderer().activeNightVisionEffectCount() == 1u);
    BR_REQUIRE(harness.renderer().nightVisionActive());
    BR_REQUIRE(harness.renderer().deactivateNightVisionEffect(h1));
    BR_REQUIRE(harness.renderer().activeNightVisionEffectCount() == 0u);
    BR_REQUIRE(!harness.renderer().nightVisionActive());
}

void testBloodDropDecalBatchBuilder() {
    pp::DrawBatch batch{};
    pp::BloodDropDecalBatchOptions opts{};
    opts.texture = pp::TextureRef{7u, true, "synthetic_blood_drop"};
    opts.baseHalfExtent = 0.5f;
    opts.yOffset = 0.03f;

    // Empty input returns false and clears output.
    std::vector<pp::FieldBloodDropEvent> emptyDrops;
    BR_REQUIRE(!pp::buildBloodDropDecalBatch(emptyDrops, opts, batch));
    BR_REQUIRE(batch.vertices.empty() && batch.indices.empty());

    // Invalid (non-finite / non-positive scale) drops are skipped; valid drop emits 1 quad.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<pp::FieldBloodDropEvent> drops;
    drops.push_back(pp::FieldBloodDropEvent{1u, 0u, pp::Point{nan, 0.f, 0.f}, 1.0f});
    drops.push_back(pp::FieldBloodDropEvent{2u, 0u, pp::Point{0.f, 0.f, 0.f}, 0.0f});
    drops.push_back(pp::FieldBloodDropEvent{3u, 0u, pp::Point{0.f, 0.f, 0.f}, -0.5f});
    drops.push_back(pp::FieldBloodDropEvent{4u, 1u, pp::Point{2.f, 1.f, -3.f}, 0.6f});

    BR_REQUIRE(pp::buildBloodDropDecalBatch(drops, opts, batch));
    BR_REQUIRE(batch.vertices.size() == 4u);
    BR_REQUIRE(batch.indices.size() == 6u);
    BR_REQUIRE(batch.state.depth == pp::DepthMode::ReadOnly);
    BR_REQUIRE(batch.state.alpha == pp::AlphaMode::AlphaBlend);
    BR_REQUIRE(batch.state.vertexColor == pp::VertexColorMode::ModulateRgba);
    BR_REQUIRE(batch.texture.id == 7u && batch.texture.bound);

    // half = 0.5 * 0.6 = 0.3, y = 1.0 + 0.03 = 1.03.
    BR_REQUIRE(std::fabs(batch.vertices[0].position.x - 1.7f) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[0].position.y - 1.03f) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[0].position.z - (-3.3f)) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[2].position.x - 2.3f) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[2].position.z - (-2.7f)) < 1e-5f);
    BR_REQUIRE(batch.vertices[0].u == 0.f && batch.vertices[0].v == 0.f);
    BR_REQUIRE(batch.vertices[2].u == 1.f && batch.vertices[2].v == 1.f);

    // Disabled depth test propagates to DepthMode::Disabled.
    opts.enableDepthTest = false;
    BR_REQUIRE(pp::buildBloodDropDecalBatch(drops, opts, batch));
    BR_REQUIRE(batch.state.depth == pp::DepthMode::Disabled);
}

void testBloodDropDecalBatchWarp(WarpHarness& harness) {
    // SDinosaur::vtable[42] (0x0044F08A..0x0044F148) -> decal spawn 0x004500F7.
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    const SyntheticSolidTexture whiteTex = createSolidRgba8Texture(
        harness.device(), Rgb8{{255u, 255u, 255u}}, "CreateTexture2D/SRV(blood drop white)");
    const SyntheticSolidTexture groundTex = createSolidRgba8Texture(
        harness.device(), Rgb8{{40u, 140u, 40u}}, "CreateTexture2D/SRV(blood drop ground)");

    // Top-down row-vector projection: x'=x, y'=z, z'=-0.25*y + 0.5, w'=1.
    const pp::Matrix topDownVp{{
        {1.f, 0.f, 0.f, 0.f},
        {0.f, 0.f, -0.25f, 0.f},
        {0.f, 1.f, 0.f, 0.f},
        {0.f, 0.f, 0.5f, 1.f},
    }};

    pp::DrawBatch ground{};
    ground.texture = pp::TextureRef{1u, true, "synthetic_ground"};
    ground.world = pp::identityMatrix();
    ground.viewProjection = topDownVp;
    ground.state.depth = pp::DepthMode::ReadWrite;
    ground.state.cull = pp::CullMode::None;
    ground.state.alpha = pp::AlphaMode::Opaque;
    ground.state.vertexColor = pp::VertexColorMode::Ignore;
    ground.vertices = {
        {{-1.f, 0.f, -1.f}, 0.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f, 0.f, -1.f}, 1.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f, 0.f,  1.f}, 1.f, 1.f, {255u, 255u, 255u}, 255u},
        {{-1.f, 0.f,  1.f}, 0.f, 1.f, {255u, 255u, 255u}, 255u},
    };
    ground.indices = {0u, 1u, 2u, 0u, 2u, 3u};

    auto countRedDecalPixels = [](const FrameReadback& frame, std::size_t& outCorner) {
        std::size_t count = 0u;
        outCorner = 0u;
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8 px = frame.pixel(x, y);
                if (px[0] > px[1] + 40 && px[0] > px[2] + 40) {
                    ++count;
                    if (x < 16u && y < 16u) ++outCorner;
                }
            }
        }
        return count;
    };

    pp::BloodDropDecalBatchOptions opts{};
    opts.texture = pp::TextureRef{2u, true, "synthetic_blood_drop"};
    opts.viewProjection = topDownVp;
    opts.baseHalfExtent = 0.4f;
    opts.yOffset = 0.03f;
    opts.color = {200u, 16u, 16u};
    opts.alpha = 230u;
    opts.enableDepthTest = true;

    // 1. Small decal (scale = 0.5) renders crimson pixels on ground, leaving corner green.
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch smallBatch{};
    const std::vector<pp::FieldBloodDropEvent> smallDrops{
        pp::FieldBloodDropEvent{100u, 0u, pp::Point{0.f, 0.f, 0.f}, 0.5f}};
    BR_REQUIRE(pp::buildBloodDropDecalBatch(smallDrops, opts, smallBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, smallBatch, whiteTex.srv.get())));
    std::size_t cornerSmall = 0u;
    const std::size_t redSmall = countRedDecalPixels(harness.readback(), cornerSmall);
    BR_REQUIRE(redSmall >= 500u);
    BR_REQUIRE(cornerSmall == 0u);

    // 2. Larger decal (scale = 1.0) covers strictly more pixels than scale = 0.5.
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch largeBatch{};
    const std::vector<pp::FieldBloodDropEvent> largeDrops{
        pp::FieldBloodDropEvent{100u, 0u, pp::Point{0.f, 0.f, 0.f}, 1.0f}};
    BR_REQUIRE(pp::buildBloodDropDecalBatch(largeDrops, opts, largeBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, largeBatch, whiteTex.srv.get())));
    std::size_t cornerLarge = 0u;
    const std::size_t redLarge = countRedDecalPixels(harness.readback(), cornerLarge);
    BR_REQUIRE(redLarge > redSmall * 3u);
    BR_REQUIRE(cornerLarge == 0u);

    // 3. Decal beneath the ground (y = -0.5) is rejected by ReadOnly depth test.
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch hiddenBatch{};
    const std::vector<pp::FieldBloodDropEvent> hiddenDrops{
        pp::FieldBloodDropEvent{100u, 0u, pp::Point{0.f, -0.5f, 0.f}, 1.0f}};
    BR_REQUIRE(pp::buildBloodDropDecalBatch(hiddenDrops, opts, hiddenBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, hiddenBatch, whiteTex.srv.get())));
    std::size_t cornerHidden = 0u;
    const std::size_t redHidden = countRedDecalPixels(harness.readback(), cornerHidden);
    BR_REQUIRE(redHidden == 0u);
}

void testFootprintDecalBatchBuilder() {
    pp::DrawBatch batch{};
    pp::FootprintDecalBatchOptions opts{};
    opts.texture = pp::TextureRef{8u, true, "synthetic_footprint"};
    opts.baseHalfExtent = 0.5f;
    opts.yOffset = 0.025f;

    // Empty input returns false and clears output.
    std::vector<pp::FieldFootprintEvent> emptyPrints;
    BR_REQUIRE(!pp::buildFootprintDecalBatch(emptyPrints, opts, batch));
    BR_REQUIRE(batch.vertices.empty() && batch.indices.empty());

    // Invalid (non-finite / non-positive scale) prints are skipped; valid prints emit quads.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<pp::FieldFootprintEvent> prints;
    prints.push_back(pp::FieldFootprintEvent{1u, 0u, pp::Point{nan, 0.f, 0.f}, 0.f, 1.0f, false});
    prints.push_back(pp::FieldFootprintEvent{2u, 0u, pp::Point{0.f, 0.f, 0.f}, nan, 1.0f, false});
    prints.push_back(pp::FieldFootprintEvent{3u, 0u, pp::Point{0.f, 0.f, 0.f}, 0.f, 0.0f, false});
    // Right foot at yaw=0.
    prints.push_back(pp::FieldFootprintEvent{4u, 1u, pp::Point{1.f, 2.f, 3.f}, 0.f, 0.8f, false});
    // Left foot at yaw=pi/2 (mirrors U horizontally).
    constexpr float kHalfPi = 1.57079632679f;
    prints.push_back(pp::FieldFootprintEvent{5u, 1u, pp::Point{0.f, 0.f, 0.f}, kHalfPi, 1.0f, true});

    BR_REQUIRE(pp::buildFootprintDecalBatch(prints, opts, batch));
    BR_REQUIRE(batch.vertices.size() == 8u);
    BR_REQUIRE(batch.indices.size() == 12u);
    BR_REQUIRE(batch.state.depth == pp::DepthMode::ReadOnly);
    BR_REQUIRE(batch.state.alpha == pp::AlphaMode::AlphaBlend);
    BR_REQUIRE(batch.state.vertexColor == pp::VertexColorMode::ModulateRgba);
    BR_REQUIRE(batch.texture.id == 8u && batch.texture.bound);

    // Quad 0 (yaw=0, half=0.4, right foot): U is 0 -> 1.
    BR_REQUIRE(std::fabs(batch.vertices[0].position.x - 0.6f) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[0].position.y - 2.025f) < 1e-5f);
    BR_REQUIRE(std::fabs(batch.vertices[0].position.z - 2.6f) < 1e-5f);
    BR_REQUIRE(batch.vertices[0].u == 0.f && batch.vertices[1].u == 1.f);

    // Quad 1 (yaw=pi/2, left foot): U mirrored 1 -> 0.
    BR_REQUIRE(batch.vertices[4].u == 1.f && batch.vertices[5].u == 0.f);

    // Disabled depth test propagates to DepthMode::Disabled.
    opts.enableDepthTest = false;
    BR_REQUIRE(pp::buildFootprintDecalBatch(prints, opts, batch));
    BR_REQUIRE(batch.state.depth == pp::DepthMode::Disabled);

    // Per-species stock texture mapping round-trip (incl. stock spellings & flyer exclusion).
    const pp::DinosaurSpecies kWalkingSpecies[] = {
        pp::DinosaurSpecies::Gastonia,
        pp::DinosaurSpecies::Utahraptor,
        pp::DinosaurSpecies::Styracosaurus,
        pp::DinosaurSpecies::Iguanodon,
        pp::DinosaurSpecies::Troodon,
        pp::DinosaurSpecies::Triceratops,
        pp::DinosaurSpecies::Lambeosaurus,
        pp::DinosaurSpecies::TRex,
    };
    for (pp::DinosaurSpecies sp : kWalkingSpecies) {
        const char* label = pp::footprintTextureLabelForSpecies(sp);
        BR_REQUIRE(label != nullptr);
        BR_REQUIRE(pp::speciesFromFootprintTextureLabel(label) == sp);
    }
    BR_REQUIRE(std::string_view(pp::footprintTextureLabelForSpecies(pp::DinosaurSpecies::Styracosaurus)) ==
               "footprint_styrachosaurus.stx");
    BR_REQUIRE(std::string_view(pp::footprintTextureLabelForSpecies(pp::DinosaurSpecies::Iguanodon)) ==
               "footprint_iguanadon.stx");
    BR_REQUIRE(pp::footprintTextureLabelForSpecies(pp::DinosaurSpecies::Quetzalcoatlus) == nullptr);
    BR_REQUIRE(pp::speciesFromFootprintTextureLabel("footprint_hunter.stx") == pp::DinosaurSpecies::Unknown);
    BR_REQUIRE(pp::isHunterFootprintTextureLabel("footprint_hunter.stx"));
    BR_REQUIRE(!pp::isHunterFootprintTextureLabel("footprint_trex.stx"));
    BR_REQUIRE(pp::speciesFromFootprintTextureLabel("footprint_raptor.stx") == pp::DinosaurSpecies::Unknown);

    // Species-filtered and hunter-filtered batch emission.
    prints.clear();
    prints.push_back(pp::FieldFootprintEvent{
        6u, 2u, pp::Point{0.f, 0.f, 0.f}, 0.f, 1.0f, false, pp::DinosaurSpecies::TRex, false});
    prints.push_back(pp::FieldFootprintEvent{
        7u, 3u, pp::Point{2.f, 0.f, 0.f}, 0.f, 1.0f, true, pp::DinosaurSpecies::Gastonia, false});
    prints.push_back(pp::FieldFootprintEvent{
        8u, 0u, pp::Point{4.f, 0.f, 0.f}, 0.f, 1.0f, true, pp::DinosaurSpecies::Unknown, true});
    BR_REQUIRE(pp::buildFootprintDecalBatchForSpecies(
        prints, pp::DinosaurSpecies::TRex, opts, batch));
    BR_REQUIRE(batch.vertices.size() == 4u && batch.indices.size() == 6u);
    BR_REQUIRE(pp::buildFootprintDecalBatchForSpecies(
        prints, pp::DinosaurSpecies::Gastonia, opts, batch));
    BR_REQUIRE(batch.vertices.size() == 4u && batch.indices.size() == 6u);
    BR_REQUIRE(batch.vertices[0].u == 1.f);
    BR_REQUIRE(!pp::buildFootprintDecalBatchForSpecies(
        prints, pp::DinosaurSpecies::Unknown, opts, batch));
    BR_REQUIRE(pp::buildHunterFootprintDecalBatch(prints, opts, batch));
    BR_REQUIRE(batch.vertices.size() == 4u && batch.indices.size() == 6u);
    BR_REQUIRE(batch.vertices[0].u == 1.f);
    BR_REQUIRE(!pp::buildFootprintDecalBatchForSpecies(
        prints, pp::DinosaurSpecies::Triceratops, opts, batch));
    BR_REQUIRE(batch.vertices.empty() && batch.indices.empty());
}

void testFootprintDecalBatchWarp(WarpHarness& harness) {
    const pp::d3d11::OffscreenPassTarget target = harness.makeBaseTarget();
    const SyntheticSolidTexture whiteTex = createSolidRgba8Texture(
        harness.device(), Rgb8{{255u, 255u, 255u}}, "CreateTexture2D/SRV(footprint white)");
    const SyntheticSolidTexture groundTex = createSolidRgba8Texture(
        harness.device(), Rgb8{{40u, 140u, 40u}}, "CreateTexture2D/SRV(footprint ground)");

    const pp::Matrix topDownVp{{
        {1.f, 0.f, 0.f, 0.f},
        {0.f, 0.f, -0.25f, 0.f},
        {0.f, 1.f, 0.f, 0.f},
        {0.f, 0.f, 0.5f, 1.f},
    }};

    pp::DrawBatch ground{};
    ground.texture = pp::TextureRef{1u, true, "synthetic_ground"};
    ground.world = pp::identityMatrix();
    ground.viewProjection = topDownVp;
    ground.state.depth = pp::DepthMode::ReadWrite;
    ground.state.cull = pp::CullMode::None;
    ground.state.alpha = pp::AlphaMode::Opaque;
    ground.state.vertexColor = pp::VertexColorMode::Ignore;
    ground.vertices = {
        {{-1.f, 0.f, -1.f}, 0.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f, 0.f, -1.f}, 1.f, 0.f, {255u, 255u, 255u}, 255u},
        {{ 1.f, 0.f,  1.f}, 1.f, 1.f, {255u, 255u, 255u}, 255u},
        {{-1.f, 0.f,  1.f}, 0.f, 1.f, {255u, 255u, 255u}, 255u},
    };
    ground.indices = {0u, 1u, 2u, 0u, 2u, 3u};

    auto countBluePrintPixels = [](const FrameReadback& frame, std::size_t& outCorner) {
        std::size_t count = 0u;
        outCorner = 0u;
        for (std::uint32_t y = 0u; y < kHeight; ++y) {
            for (std::uint32_t x = 0u; x < kWidth; ++x) {
                const Rgba8 px = frame.pixel(x, y);
                if (px[2] > px[1] + 40 && px[2] > px[0] + 40) {
                    ++count;
                    if (x < 16u && y < 16u) ++outCorner;
                }
            }
        }
        return count;
    };

    pp::FootprintDecalBatchOptions opts{};
    opts.texture = pp::TextureRef{2u, true, "synthetic_footprint"};
    opts.viewProjection = topDownVp;
    opts.baseHalfExtent = 0.4f;
    opts.yOffset = 0.025f;
    opts.color = {20u, 40u, 210u};
    opts.alpha = 230u;
    opts.enableDepthTest = true;

    // 1. Small footprint (scale = 0.5).
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch smallBatch{};
    const std::vector<pp::FieldFootprintEvent> smallPrints{
        pp::FieldFootprintEvent{100u, 0u, pp::Point{0.f, 0.f, 0.f}, 0.f, 0.5f, false}};
    BR_REQUIRE(pp::buildFootprintDecalBatch(smallPrints, opts, smallBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, smallBatch, whiteTex.srv.get())));
    std::size_t cornerSmall = 0u;
    const std::size_t blueSmall = countBluePrintPixels(harness.readback(), cornerSmall);
    BR_REQUIRE(blueSmall >= 500u);
    BR_REQUIRE(cornerSmall == 0u);

    // 2. Large footprint (scale = 1.0) covers strictly more pixels than scale = 0.5.
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch largeBatch{};
    const std::vector<pp::FieldFootprintEvent> largePrints{
        pp::FieldFootprintEvent{100u, 0u, pp::Point{0.f, 0.f, 0.f}, 0.5f, 1.0f, true}};
    BR_REQUIRE(pp::buildFootprintDecalBatch(largePrints, opts, largeBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, largeBatch, whiteTex.srv.get())));
    std::size_t cornerLarge = 0u;
    const std::size_t blueLarge = countBluePrintPixels(harness.readback(), cornerLarge);
    BR_REQUIRE(blueLarge > blueSmall * 3u);
    BR_REQUIRE(cornerLarge == 0u);

    // 3. Footprint beneath ground (y = -0.5) is rejected by ReadOnly depth test.
    harness.clear();
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, ground, groundTex.srv.get())));
    pp::DrawBatch hiddenBatch{};
    const std::vector<pp::FieldFootprintEvent> hiddenPrints{
        pp::FieldFootprintEvent{100u, 0u, pp::Point{0.f, -0.5f, 0.f}, 0.f, 1.0f, false}};
    BR_REQUIRE(pp::buildFootprintDecalBatch(hiddenPrints, opts, hiddenBatch));
    BR_REQUIRE(SUCCEEDED(harness.renderer().submitBatch(target, hiddenBatch, whiteTex.srv.get())));
    std::size_t cornerHidden = 0u;
    const std::size_t blueHidden = countBluePrintPixels(harness.readback(), cornerHidden);
    BR_REQUIRE(blueHidden == 0u);
}

} // namespace

int main() {
    struct GpuTestCase {
        const char* name;
        void (*fn)(WarpHarness&);
    };
    struct CpuTestCase {
        const char* name;
        void (*fn)();
    };

    const GpuTestCase kGpuTests[] = {
        {"testContractDefaultsAndInvalidCamera", &testContractDefaultsAndInvalidCamera},
        {"testWallVsInteriorSingleQuadAndBothAxes", &testWallVsInteriorSingleQuadAndBothAxes},
        {"testConcavePolygonBayPerPixel", &testConcavePolygonBayPerPixel},
        {"testViewExtensionAndFarClipProgression", &testViewExtensionAndFarClipProgression},
        {"testNullResetPreservesLegacyPath", &testNullResetPreservesLegacyPath},
        {"testClockwisePolygonAndPolicySwap", &testClockwisePolygonAndPolicySwap},
        {"testMultiBatchDepthCoherenceWithBoundaryWall", &testMultiBatchDepthCoherenceWithBoundaryWall},
        {"testTranslatedWorldNonzeroInteriorVsOutwardWallAndOrdinaryRestore",
         &testTranslatedWorldNonzeroInteriorVsOutwardWallAndOrdinaryRestore},
        {"testBoundarySkyPixelMathAndSubViewport", &testBoundarySkyPixelMathAndSubViewport},
        {"testBoundarySkyHorizonContinuityDepthAndSubsequentTerrain",
         &testBoundarySkyHorizonContinuityDepthAndSubsequentTerrain},
        {"testBoundarySkyInvalidInputRejection", &testBoundarySkyInvalidInputRejection},
        {"testStockHighFarClipBelowFogEndAndSmoothTransition",
         &testStockHighFarClipBelowFogEndAndSmoothTransition},
        {"testStockHighGpuClipActualRecedingGeometry", &testStockHighGpuClipActualRecedingGeometry},
        {"testClampedStockDayTerrain13FullDensityAtClipAndTransition",
         &testClampedStockDayTerrain13FullDensityAtClipAndTransition},
        {"testClampedTerrain24PreservedAndOtherTodViewWarp",
         &testClampedTerrain24PreservedAndOtherTodViewWarp},
        {"testMandatoryClampContractAndInvalidPolicyAllCallers",
         &testMandatoryClampContractAndInvalidPolicyAllCallers},
        {"testMandatoryClampSubmitBatchWithUnclampedPolicy",
         &testMandatoryClampSubmitBatchWithUnclampedPolicy},
        {"testMandatoryClampWaterBatchWithUnclampedPolicy",
         &testMandatoryClampWaterBatchWithUnclampedPolicy},
        {"testMandatoryClampSkyBothOverloadsAndFullFrameComposition",
         &testMandatoryClampSkyBothOverloadsAndFullFrameComposition},
        {"testProductionD3D11SubmitterContractAndRendering",
         &testProductionD3D11SubmitterContractAndRendering},
        {"testTightClipOpaqueWaterMatchesTerrainRgb", &testTightClipOpaqueWaterMatchesTerrainRgb},
        {"testFiveFaceSkyboxHeadingsBoundarySuppressionAndFallback",
         &testFiveFaceSkyboxHeadingsBoundarySuppressionAndFallback},
        {"testAdditiveBlendAndMaterialRoutingWarp", &testAdditiveBlendAndMaterialRoutingWarp},
        {"testAdditiveFogAttenuationWarp", &testAdditiveFogAttenuationWarp},
        {"testWaterModelDepthOcclusionWithTerrainDepthSnapshotWarp",
         &testWaterModelDepthOcclusionWithTerrainDepthSnapshotWarp},
        {"testPlacedModelAlphaSortingFreeFlyTreesAndWaterWarp",
         &testPlacedModelAlphaSortingFreeFlyTreesAndWaterWarp},
        {"testPlacedModelVisibilityCacheAndCulledPassWarp",
         &testPlacedModelVisibilityCacheAndCulledPassWarp},
        {"testPlacedModelVisibilityCacheHiddenReuseAndSubsetRebuild",
         &testPlacedModelVisibilityCacheHiddenReuseAndSubsetRebuild},
        {"testDynamicVertexPoseUpdatesReuseMeshStorageWarp",
         &testDynamicVertexPoseUpdatesReuseMeshStorageWarp},
        {"testDynamicBufferGrowthAndShrinkReuse", &testDynamicBufferGrowthAndShrinkReuse},
        {"testPlacedModelGpuCacheInPlaceUpdateReuseAndDeviceSwitch",
         &testPlacedModelGpuCacheInPlaceUpdateReuseAndDeviceSwitch},
        {"testConsecutiveAlternatingTargetsWithoutIntermediateReadback",
         &testConsecutiveAlternatingTargetsWithoutIntermediateReadback},
        {"testOffscreenTargetResizeAndReadbackResourceSafety",
         &testOffscreenTargetResizeAndReadbackResourceSafety},
        {"testInheritedD3D11PredicationIgnoredOnProductionDraws",
         &testInheritedD3D11PredicationIgnoredOnProductionDraws},
        {"testInheritedCsUavOverlappingPsSrvT0OnAcceptedDraw",
         &testInheritedCsUavOverlappingPsSrvT0OnAcceptedDraw},
        {"testFlyFrameCleanupRealD3D11Lifetime", &testFlyFrameCleanupRealD3D11Lifetime},
        {"testFlyFrameCleanupCompositionSwapChain", &testFlyFrameCleanupCompositionSwapChain},
        {"testAnimatedTriangleWarpMotionAndRewind", &testAnimatedTriangleWarpMotionAndRewind},
        {"testFieldHudTextAndBannerWarp", &testFieldHudTextAndBannerWarp},
        {"testFieldRailTrailWarp", &testFieldRailTrailWarp},
        {"testFieldNightVisionOverlayWarp", &testFieldNightVisionOverlayWarp},
        {"testNightVisionSceneTintWarp", &testNightVisionSceneTintWarp},
        {"testBloodDropDecalBatchWarp", &testBloodDropDecalBatchWarp},
        {"testFootprintDecalBatchWarp", &testFootprintDecalBatchWarp},
    };
    const CpuTestCase kCpuTests[] = {
        {"testTerrainTintRegression", &testTerrainTintRegression},
        {"testFieldScreenFlashBatchAndTimer", &testFieldScreenFlashBatchAndTimer},
        {"testFieldOutOfBoundsBannerBatchAndTimer", &testFieldOutOfBoundsBannerBatchAndTimer},
        {"testFieldHudTextBatchAndGlyphs", &testFieldHudTextBatchAndGlyphs},
        {"testFieldRailTrailBatch", &testFieldRailTrailBatch},
        {"testBloodDropDecalBatchBuilder", &testBloodDropDecalBatchBuilder},
        {"testFootprintDecalBatchBuilder", &testFootprintDecalBatchBuilder},
    };
    constexpr std::size_t kGpuTestCount = sizeof(kGpuTests) / sizeof(kGpuTests[0]);
    constexpr std::size_t kCpuTestCount = sizeof(kCpuTests) / sizeof(kCpuTests[0]);
    constexpr std::size_t kTotalTestCount = kGpuTestCount + kCpuTestCount;

    const D3D11BackendMode mode =
        envRequestsHardwareD3D11() ? D3D11BackendMode::Hardware : D3D11BackendMode::Warp;
    std::string deviceDiagSummary =
        std::string("mode=") + backendModeName(mode) + " driver=" + backendDriverTypeName(mode);
    const char* activePhase = "device initialization";
    std::size_t gpuPassed = 0u;
    std::size_t gpuUnavailable = 0u;
    std::size_t cpuPassed = 0u;
    gUnavailableGpuTests = 0u;

    try {
        D3D11TestHarness harness;
        harness.initialize(mode);
        deviceDiagSummary = formatDeviceDiagnostics(harness.deviceDiagnostics(), true);
        std::cout << "BoundaryRenderTests device: " << deviceDiagSummary << '\n' << std::flush;

        for (const GpuTestCase& test : kGpuTests) {
            activePhase = test.name;
            const std::size_t unavailableBefore = gUnavailableGpuTests;
            test.fn(harness);
            if (gUnavailableGpuTests != unavailableBefore) {
                ++gpuUnavailable;
            } else {
                ++gpuPassed;
            }
        }
        for (const CpuTestCase& test : kCpuTests) {
            activePhase = test.name;
            test.fn();
            ++cpuPassed;
        }

        const std::size_t totalPassed = gpuPassed + cpuPassed;
        std::cout << "BoundaryRenderTests passed ("
                  << gpuPassed << '/' << kGpuTestCount << " synthetic "
                  << backendModeName(mode) << " D3D11 checks";
        if (gpuUnavailable > 0u) {
            std::cout << ", " << gpuUnavailable << " unavailable";
        }
        std::cout << " + "
                  << cpuPassed << '/' << kCpuTestCount
                  << " CPU terrain tint check; total "
                  << totalPassed << '/' << kTotalTestCount;
        if (gpuUnavailable > 0u) {
            std::cout << ", " << gpuUnavailable << " unavailable";
        }
        std::cout << ")\n";
        return 0;
    } catch (const std::exception& error) {
        const std::size_t totalPassed = gpuPassed + cpuPassed;
        std::cerr << "BoundaryRenderTests failed during " << activePhase
                  << " (" << gpuPassed << '/' << kGpuTestCount << " synthetic "
                  << backendModeName(mode) << " D3D11 checks";
        if (gpuUnavailable > 0u) {
            std::cerr << ", " << gpuUnavailable << " unavailable";
        }
        std::cerr << " + "
                  << cpuPassed << '/' << kCpuTestCount
                  << " CPU terrain tint check; total "
                  << totalPassed << '/' << kTotalTestCount;
        if (gpuUnavailable > 0u) {
            std::cerr << ", " << gpuUnavailable << " unavailable";
        }
        std::cerr << ") ["
                  << deviceDiagSummary << "]: "
                  << error.what() << '\n';
        return 1;
    }
}
