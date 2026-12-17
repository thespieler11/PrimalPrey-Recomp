#pragma once
#if !defined(_WIN32) || !defined(_WIN64)
#error "PreyRendererD3D11 requires 64-bit Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d3d11.h>
#include "core/scene.hpp"
#include "core/boundary_fog.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace pp {
namespace d3d11 {

template <class T>
class ComRef {
public:
    ComRef() noexcept = default;
    ~ComRef() noexcept { reset(); }

    ComRef(const ComRef& other) noexcept : ptr_(other.ptr_) {
        if (ptr_) ptr_->AddRef();
    }
    ComRef& operator=(const ComRef& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            if (ptr_) ptr_->AddRef();
        }
        return *this;
    }

    ComRef(ComRef&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }
    ComRef& operator=(ComRef&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    static ComRef fromBorrowed(T* ptr) noexcept {
        ComRef ref;
        if (ptr) {
            ptr->AddRef();
            ref.ptr_ = ptr;
        }
        return ref;
    }

    void reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    T** put() noexcept {
        reset();
        return &ptr_;
    }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

inline constexpr std::size_t kMaxBoundaryPolygonVertices = 4096u;

struct OffscreenPassTarget {
    ID3D11RenderTargetView* colorTarget = nullptr;
    ID3D11DepthStencilView* depthTarget = nullptr; // required unless DepthMode::Disabled
    Viewport viewport{};
    const pp::BoundaryFogPolicy* boundaryFog = nullptr;
    pp::BoundaryPoint2D cameraXZ{};
};

// Offscreen-only D3D11 renderer requiring caller-owned device, immediate context,
// render target/depth views, and texture SRVs. Performs no device, window, or swapchain creation.
class D3D11Renderer {
public:
    D3D11Renderer() noexcept = default;
    ~D3D11Renderer() noexcept = default;

    D3D11Renderer(const D3D11Renderer&) = delete;
    D3D11Renderer& operator=(const D3D11Renderer&) = delete;
    D3D11Renderer(D3D11Renderer&&) = delete;
    D3D11Renderer& operator=(D3D11Renderer&&) = delete;

    // Explicit construction path: validates feature level >= 11.0, compiles inline HLSL,
    // and creates immutable state objects and the constant buffer.
    HRESULT initialize(ID3D11Device* device, ID3D11DeviceContext* immediateContext) noexcept;
    void reset() noexcept;

    bool isInitialized() const noexcept { return initialized_; }
    D3D_FEATURE_LEVEL featureLevel() const noexcept { return featureLevel_; }
    const std::string& lastError() const noexcept { return lastError_; }

    // Single textured, depth-tested, fogged indexed submission with explicit state boundaries.
    // Rejects invalid batches, unbound textures, or missing required surfaces before upload.
    HRESULT submitBatch(const OffscreenPassTarget& target,
                        const DrawBatch& batch,
                        ID3D11ShaderResourceView* textureSrv) noexcept;

    // Fullscreen viewport-only boundary sky pass intended before terrain submission.
    // Performs no depth test or depth writes; blends policy fog color to zenith by viewport y
    // relative to horizonY and boundary view blendFactor with alpha 1.
    // horizonY is the normalized projected horizon measured from the viewport top (0 = top,
    // 0.5 = center, 1 = bottom); any finite value is accepted, including offscreen values
    // (< 0 or > 1). Rejects invalid targets/policies/camera/zenith or non-finite horizonY
    // before any draws.
    HRESULT drawBoundarySky(const OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float horizonY = 0.5f) noexcept;

    // Convenience overload for a no-roll symmetric perspective camera with pitch positive up.
    // Units: pitchRadians is camera pitch in radians (0 = level, > 0 looking up, < 0 looking down);
    // verticalFovRadians is full vertical field of view in radians.
    // Limits: both inputs must be finite, pitchRadians strictly in (-pi/2, pi/2),
    // verticalFovRadians strictly in (0, pi), and the resulting normalized horizonY
    // (0.5 + 0.5 * tan(pitchRadians) / tan(verticalFovRadians * 0.5), evaluated in double)
    // must be representable as a finite float. Offscreen horizons (< 0 or > 1, when
    // |pitchRadians| > verticalFovRadians / 2) are accepted when finite.
    // Delegates to drawBoundarySky(target, zenith, horizonY) and rejects uninitialized state
    // (E_UNEXPECTED) or invalid inputs (E_INVALIDARG) before any draws.
    HRESULT drawBoundarySky(const OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float pitchRadians,
                            float verticalFovRadians) noexcept;

private:
    HRESULT ensureDynamicBuffer(ComRef<ID3D11Buffer>& buffer,
                                std::size_t& capacityBytes,
                                std::size_t requiredBytes,
                                UINT bindFlags) noexcept;
    HRESULT uploadDynamicBuffer(ID3D11Buffer* buffer,
                                const void* data,
                                std::size_t byteCount) noexcept;
    HRESULT ensureBoundaryEdgeBuffer(std::size_t requiredEdges) noexcept;

    bool initialized_ = false;
    D3D_FEATURE_LEVEL featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    std::string lastError_;

    ComRef<ID3D11Device> device_;
    ComRef<ID3D11DeviceContext> context_;
    ComRef<ID3D11VertexShader> vertexShader_;
    ComRef<ID3D11PixelShader> pixelShader_;
    ComRef<ID3D11VertexShader> boundaryVertexShader_;
    ComRef<ID3D11PixelShader> boundaryPixelShader_;
    ComRef<ID3D11VertexShader> skyVertexShader_;
    ComRef<ID3D11PixelShader> skyPixelShader_;
    ComRef<ID3D11InputLayout> inputLayout_;
    ComRef<ID3D11Buffer> constantBuffer_;
    ComRef<ID3D11Buffer> boundaryConstantBuffer_;
    ComRef<ID3D11Buffer> skyConstantBuffer_;
    ComRef<ID3D11Buffer> boundaryEdgeBuffer_;
    ComRef<ID3D11ShaderResourceView> boundaryEdgeSrv_;
    ComRef<ID3D11Buffer> vertexBuffer_;
    ComRef<ID3D11Buffer> indexBuffer_;
    std::size_t vertexCapacityBytes_ = 0u;
    std::size_t indexCapacityBytes_ = 0u;
    std::size_t boundaryEdgeCapacity_ = 0u;

    // Indexed by (addressU * 4 + addressV * 2 + filter).
    std::array<ComRef<ID3D11SamplerState>, 8> samplers_;
    // Indexed by DepthMode (ReadWrite, ReadOnly, Disabled).
    std::array<ComRef<ID3D11DepthStencilState>, 3> depthStates_;
    // Indexed by blend enabled (0 = Opaque, 1 = AlphaBlend).
    std::array<ComRef<ID3D11BlendState>, 2> blendStates_;
    // Indexed by (cull * 2 + frontCounterClockwise).
    std::array<ComRef<ID3D11RasterizerState>, 6> rasterizerStates_;
};

} // namespace d3d11
} // namespace pp
