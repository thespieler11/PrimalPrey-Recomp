#include "renderer/d3d11.hpp"
#include "renderer/scene_shaders.hpp"
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pp {
namespace d3d11 {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;

template <class Child>
bool belongsToDevice(Child* child, ID3D11Device* expectedDevice) noexcept {
    if (!child || !expectedDevice) {
        return false;
    }
    ComRef<ID3D11Device> owner;
    child->GetDevice(owner.put());
    return owner.get() == expectedDevice;
}

bool sameComObjectWithCachedIdentity(IUnknown* a,
                                     IUnknown* b,
                                     ComRef<IUnknown>& cachedUnkB,
                                     bool canMatchWhenDifferentPointers = true) noexcept {
    if (!a || !b) {
        return false;
    }
    if (a == b) {
        return true;
    }
    if (!canMatchWhenDifferentPointers) {
        return false;
    }
    ComRef<IUnknown> unkA;
    if (FAILED(a->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(unkA.put()))) ||
        !unkA) {
        return false;
    }
    if (!cachedUnkB) {
        if (FAILED(b->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(cachedUnkB.put()))) ||
            !cachedUnkB) {
            return false;
        }
    }
    return unkA.get() == cachedUnkB.get();
}

UINT mipDimension(UINT baseSize, UINT mipSlice) noexcept {
    if (baseSize == 0u) {
        return 0u;
    }
    if (mipSlice >= 32u) {
        return 1u;
    }
    const UINT shifted = baseSize >> mipSlice;
    return (shifted > 0u) ? shifted : 1u;
}

UINT resolveViewArraySize(UINT totalArraySize, UINT firstArraySlice, UINT viewArraySize) noexcept {
    if (firstArraySlice >= totalArraySize) {
        return 0u;
    }
    const UINT remaining = totalArraySize - firstArraySlice;
    if (viewArraySize == static_cast<UINT>(-1)) {
        return remaining;
    }
    return (viewArraySize <= remaining) ? viewArraySize : 0u;
}

struct RenderTargetSurfaceShape {
    enum class Kind : std::uint8_t {
        Texture1D = 0,
        Texture1DArray = 1,
        Texture2D = 2,
        Texture2DArray = 3,
        Texture2DMS = 4,
        Texture2DMSArray = 5,
    };

    Kind kind = Kind::Texture2D;
    UINT width = 0u;
    UINT height = 1u;
    UINT arraySize = 1u;
    UINT sampleCount = 1u;
    UINT sampleQuality = 0u;
    UINT bindFlags = 0u;

    bool matches(const RenderTargetSurfaceShape& other) const noexcept {
        return kind == other.kind &&
               width == other.width &&
               height == other.height &&
               arraySize == other.arraySize &&
               sampleCount == other.sampleCount &&
               sampleQuality == other.sampleQuality;
    }
};

bool extractRtvSurfaceShape(ID3D11Resource* resource,
                            const D3D11_RENDER_TARGET_VIEW_DESC& desc,
                            RenderTargetSurfaceShape& out) noexcept {
    out = RenderTargetSurfaceShape{};
    if (!resource) {
        return false;
    }
    switch (desc.ViewDimension) {
        case D3D11_RTV_DIMENSION_TEXTURE1D:
        case D3D11_RTV_DIMENSION_TEXTURE1DARRAY: {
            ComRef<ID3D11Texture1D> tex;
            if (FAILED(resource->QueryInterface(
                    __uuidof(ID3D11Texture1D),
                    reinterpret_cast<void**>(tex.put()))) ||
                !tex) {
                return false;
            }
            D3D11_TEXTURE1D_DESC texDesc{};
            tex->GetDesc(&texDesc);
            const bool isArray = (desc.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE1DARRAY);
            const UINT mipSlice = isArray ? desc.Texture1DArray.MipSlice : desc.Texture1D.MipSlice;
            const UINT arraySize = isArray
                ? resolveViewArraySize(texDesc.ArraySize,
                                       desc.Texture1DArray.FirstArraySlice,
                                       desc.Texture1DArray.ArraySize)
                : 1u;
            out.kind = isArray ? RenderTargetSurfaceShape::Kind::Texture1DArray
                               : RenderTargetSurfaceShape::Kind::Texture1D;
            out.width = mipDimension(texDesc.Width, mipSlice);
            out.height = 1u;
            out.arraySize = arraySize;
            out.sampleCount = 1u;
            out.sampleQuality = 0u;
            out.bindFlags = texDesc.BindFlags;
            return out.width > 0u && out.arraySize > 0u;
        }
        case D3D11_RTV_DIMENSION_TEXTURE2D:
        case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
        case D3D11_RTV_DIMENSION_TEXTURE2DMS:
        case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY: {
            ComRef<ID3D11Texture2D> tex;
            if (FAILED(resource->QueryInterface(
                    __uuidof(ID3D11Texture2D),
                    reinterpret_cast<void**>(tex.put()))) ||
                !tex) {
                return false;
            }
            D3D11_TEXTURE2D_DESC texDesc{};
            tex->GetDesc(&texDesc);
            UINT mipSlice = 0u;
            UINT arraySize = 1u;
            switch (desc.ViewDimension) {
                case D3D11_RTV_DIMENSION_TEXTURE2D:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2D;
                    mipSlice = desc.Texture2D.MipSlice;
                    break;
                case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DArray;
                    mipSlice = desc.Texture2DArray.MipSlice;
                    arraySize = resolveViewArraySize(texDesc.ArraySize,
                                                     desc.Texture2DArray.FirstArraySlice,
                                                     desc.Texture2DArray.ArraySize);
                    break;
                case D3D11_RTV_DIMENSION_TEXTURE2DMS:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DMS;
                    break;
                case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DMSArray;
                    arraySize = resolveViewArraySize(texDesc.ArraySize,
                                                     desc.Texture2DMSArray.FirstArraySlice,
                                                     desc.Texture2DMSArray.ArraySize);
                    break;
                default:
                    return false;
            }
            out.width = mipDimension(texDesc.Width, mipSlice);
            out.height = mipDimension(texDesc.Height, mipSlice);
            out.arraySize = arraySize;
            out.sampleCount = texDesc.SampleDesc.Count;
            out.sampleQuality = texDesc.SampleDesc.Quality;
            out.bindFlags = texDesc.BindFlags;
            return out.width > 0u && out.height > 0u && out.arraySize > 0u && out.sampleCount > 0u;
        }
        default:
            return false;
    }
}

bool extractDsvSurfaceShape(ID3D11Resource* resource,
                            const D3D11_DEPTH_STENCIL_VIEW_DESC& desc,
                            RenderTargetSurfaceShape& out) noexcept {
    out = RenderTargetSurfaceShape{};
    if (!resource) {
        return false;
    }
    switch (desc.ViewDimension) {
        case D3D11_DSV_DIMENSION_TEXTURE1D:
        case D3D11_DSV_DIMENSION_TEXTURE1DARRAY: {
            ComRef<ID3D11Texture1D> tex;
            if (FAILED(resource->QueryInterface(
                    __uuidof(ID3D11Texture1D),
                    reinterpret_cast<void**>(tex.put()))) ||
                !tex) {
                return false;
            }
            D3D11_TEXTURE1D_DESC texDesc{};
            tex->GetDesc(&texDesc);
            const bool isArray = (desc.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE1DARRAY);
            const UINT mipSlice = isArray ? desc.Texture1DArray.MipSlice : desc.Texture1D.MipSlice;
            const UINT arraySize = isArray
                ? resolveViewArraySize(texDesc.ArraySize,
                                       desc.Texture1DArray.FirstArraySlice,
                                       desc.Texture1DArray.ArraySize)
                : 1u;
            out.kind = isArray ? RenderTargetSurfaceShape::Kind::Texture1DArray
                               : RenderTargetSurfaceShape::Kind::Texture1D;
            out.width = mipDimension(texDesc.Width, mipSlice);
            out.height = 1u;
            out.arraySize = arraySize;
            out.sampleCount = 1u;
            out.sampleQuality = 0u;
            out.bindFlags = texDesc.BindFlags;
            return out.width > 0u && out.arraySize > 0u;
        }
        case D3D11_DSV_DIMENSION_TEXTURE2D:
        case D3D11_DSV_DIMENSION_TEXTURE2DARRAY:
        case D3D11_DSV_DIMENSION_TEXTURE2DMS:
        case D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY: {
            ComRef<ID3D11Texture2D> tex;
            if (FAILED(resource->QueryInterface(
                    __uuidof(ID3D11Texture2D),
                    reinterpret_cast<void**>(tex.put()))) ||
                !tex) {
                return false;
            }
            D3D11_TEXTURE2D_DESC texDesc{};
            tex->GetDesc(&texDesc);
            UINT mipSlice = 0u;
            UINT arraySize = 1u;
            switch (desc.ViewDimension) {
                case D3D11_DSV_DIMENSION_TEXTURE2D:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2D;
                    mipSlice = desc.Texture2D.MipSlice;
                    break;
                case D3D11_DSV_DIMENSION_TEXTURE2DARRAY:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DArray;
                    mipSlice = desc.Texture2DArray.MipSlice;
                    arraySize = resolveViewArraySize(texDesc.ArraySize,
                                                     desc.Texture2DArray.FirstArraySlice,
                                                     desc.Texture2DArray.ArraySize);
                    break;
                case D3D11_DSV_DIMENSION_TEXTURE2DMS:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DMS;
                    break;
                case D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY:
                    out.kind = RenderTargetSurfaceShape::Kind::Texture2DMSArray;
                    arraySize = resolveViewArraySize(texDesc.ArraySize,
                                                     desc.Texture2DMSArray.FirstArraySlice,
                                                     desc.Texture2DMSArray.ArraySize);
                    break;
                default:
                    return false;
            }
            out.width = mipDimension(texDesc.Width, mipSlice);
            out.height = mipDimension(texDesc.Height, mipSlice);
            out.arraySize = arraySize;
            out.sampleCount = texDesc.SampleDesc.Count;
            out.sampleQuality = texDesc.SampleDesc.Quality;
            out.bindFlags = texDesc.BindFlags;
            return out.width > 0u && out.height > 0u && out.arraySize > 0u && out.sampleCount > 0u;
        }
        default:
            return false;
    }
}

bool texture2DSrvContainsSliceMip(const D3D11_SHADER_RESOURCE_VIEW_DESC& srvDesc,
                                  UINT targetMip,
                                  UINT targetFirstArray,
                                  UINT targetArraySize) noexcept {
    if (srvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
        return true;
    }
    if (targetFirstArray != 0u || targetArraySize == 0u) {
        return false;
    }
    const UINT mostDetailedMip = srvDesc.Texture2D.MostDetailedMip;
    if (targetMip < mostDetailedMip) {
        return false;
    }
    const UINT mipLevels = srvDesc.Texture2D.MipLevels;
    if (mipLevels == static_cast<UINT>(-1)) {
        return true;
    }
    if (mipLevels == 0u) {
        return false;
    }
    return (targetMip - mostDetailedMip) < mipLevels;
}

bool rtvDescOverlapsTexture2DSrv(const D3D11_RENDER_TARGET_VIEW_DESC& rtvDesc,
                                 const D3D11_SHADER_RESOURCE_VIEW_DESC& srvDesc) noexcept {
    switch (rtvDesc.ViewDimension) {
        case D3D11_RTV_DIMENSION_TEXTURE2D:
            return texture2DSrvContainsSliceMip(srvDesc, rtvDesc.Texture2D.MipSlice, 0u, 1u);
        case D3D11_RTV_DIMENSION_TEXTURE2DARRAY: {
            const UINT arraySize = (rtvDesc.Texture2DArray.ArraySize == static_cast<UINT>(-1))
                                       ? 1u
                                       : rtvDesc.Texture2DArray.ArraySize;
            return texture2DSrvContainsSliceMip(
                srvDesc,
                rtvDesc.Texture2DArray.MipSlice,
                rtvDesc.Texture2DArray.FirstArraySlice,
                arraySize);
        }
        default:
            return true;
    }
}

bool rtvOverlapsTexture2DSrv(ID3D11Resource* rtvResource,
                             const D3D11_RENDER_TARGET_VIEW_DESC& rtvDesc,
                             ID3D11Resource* srvResource,
                             const D3D11_SHADER_RESOURCE_VIEW_DESC& srvDesc,
                             ComRef<IUnknown>& cachedSrvIdentity,
                             bool rtvCanBindAsSrv = true) noexcept {
    if (!rtvDescOverlapsTexture2DSrv(rtvDesc, srvDesc)) {
        return false;
    }
    return sameComObjectWithCachedIdentity(
        rtvResource, srvResource, cachedSrvIdentity, rtvCanBindAsSrv);
}

bool isStencilOnlySrvFormat(DXGI_FORMAT format) noexcept {
    return format == DXGI_FORMAT_X24_TYPELESS_G8_UINT ||
           format == DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
}

bool dsvDescHazardsTexture2DSrv(const D3D11_DEPTH_STENCIL_VIEW_DESC& dsvDesc,
                                const D3D11_SHADER_RESOURCE_VIEW_DESC& srvDesc) noexcept {
    const bool readOnlyForSrvPlane = isStencilOnlySrvFormat(srvDesc.Format)
        ? ((dsvDesc.Flags & D3D11_DSV_READ_ONLY_STENCIL) != 0u)
        : ((dsvDesc.Flags & D3D11_DSV_READ_ONLY_DEPTH) != 0u);
    if (readOnlyForSrvPlane) {
        return false;
    }
    switch (dsvDesc.ViewDimension) {
        case D3D11_DSV_DIMENSION_TEXTURE2D:
            return texture2DSrvContainsSliceMip(srvDesc, dsvDesc.Texture2D.MipSlice, 0u, 1u);
        case D3D11_DSV_DIMENSION_TEXTURE2DARRAY: {
            const UINT arraySize = (dsvDesc.Texture2DArray.ArraySize == static_cast<UINT>(-1))
                                       ? 1u
                                       : dsvDesc.Texture2DArray.ArraySize;
            return texture2DSrvContainsSliceMip(
                srvDesc,
                dsvDesc.Texture2DArray.MipSlice,
                dsvDesc.Texture2DArray.FirstArraySlice,
                arraySize);
        }
        default:
            return true;
    }
}

bool dsvHazardsTexture2DSrv(ID3D11Resource* dsvResource,
                            const D3D11_DEPTH_STENCIL_VIEW_DESC& dsvDesc,
                            ID3D11Resource* srvResource,
                            const D3D11_SHADER_RESOURCE_VIEW_DESC& srvDesc,
                            ComRef<IUnknown>& cachedSrvIdentity,
                            bool dsvCanBindAsSrv = true) noexcept {
    if (!dsvDescHazardsTexture2DSrv(dsvDesc, srvDesc)) {
        return false;
    }
    return sameComObjectWithCachedIdentity(
        dsvResource, srvResource, cachedSrvIdentity, dsvCanBindAsSrv);
}

bool isValidD3D11Viewport(const Viewport& viewport) noexcept {
    constexpr float kMinBound = static_cast<float>(D3D11_VIEWPORT_BOUNDS_MIN);
    constexpr float kMaxBound = static_cast<float>(D3D11_VIEWPORT_BOUNDS_MAX);
    if (viewport.x < kMinBound || viewport.x > kMaxBound ||
        viewport.y < kMinBound || viewport.y > kMaxBound) {
        return false;
    }
    if (viewport.width <= 0.f || viewport.width > kMaxBound ||
        viewport.height <= 0.f || viewport.height > kMaxBound) {
        return false;
    }
    const float right = viewport.x + viewport.width;
    const float bottom = viewport.y + viewport.height;
    if (!std::isfinite(right) || !std::isfinite(bottom) ||
        right > kMaxBound || bottom > kMaxBound) {
        return false;
    }
    if (viewport.minDepth < D3D11_MIN_DEPTH || viewport.maxDepth > D3D11_MAX_DEPTH ||
        viewport.minDepth > viewport.maxDepth) {
        return false;
    }
    return true;
}

void assignErrorSafely(std::string& dst, const char* data, std::size_t length) noexcept {
    try {
        if (data && length > 0u) {
            dst.assign(data, length);
        } else {
            dst.clear();
        }
    } catch (...) {
        dst.clear();
    }
}

HRESULT compileInlineShader(const char* entryPoint, const char* target,
                            ComRef<ID3DBlob>& bytecode, std::string& errorText) noexcept {
    ComRef<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(
        kSceneShaderSource, kSceneShaderSourceLength, kSceneShaderSourceName,
        nullptr, nullptr, entryPoint, target,
        kSceneShaderCompileFlags, kSceneShaderEffectFlags,
        bytecode.put(), errors.put());
    if (FAILED(hr) && errors) {
        assignErrorSafely(errorText,
                          static_cast<const char*>(errors->GetBufferPointer()),
                          errors->GetBufferSize());
    }
    if (SUCCEEDED(hr) && (!bytecode || !bytecode->GetBufferPointer() || bytecode->GetBufferSize() == 0u)) {
        return E_FAIL;
    }
    return hr;
}

std::size_t samplerIndex(AddressMode u, AddressMode v, FilterMode filter) noexcept {
    return (static_cast<std::size_t>(u) * 4u) +
           (static_cast<std::size_t>(v) * 2u) +
           static_cast<std::size_t>(filter);
}

std::size_t depthIndex(DepthMode mode) noexcept {
    return static_cast<std::size_t>(mode);
}

constexpr std::size_t kBlendOpaqueIndex = 0u;
constexpr std::size_t kBlendStandardAlphaIndex = 1u;
constexpr std::size_t kBlendAdditiveIndex = 2u;

bool isBlendedAlphaMode(AlphaMode mode) noexcept {
    return mode == AlphaMode::AlphaBlend || mode == AlphaMode::AlphaTestAndBlend;
}

bool shouldSortTransparentModelTriangles(const DrawBatch& batch, BlendMode blendMode) noexcept {
    return batch.source == BatchSourceKind::Model &&
           blendMode == BlendMode::Standard &&
           isBlendedAlphaMode(batch.state.alpha) &&
           batch.indices.size() >= 6u;
}

struct Matrix4d {
    std::array<std::array<double, 4u>, 4u> m{};
};

Matrix4d multiplyMatricesD(const Matrix& a, const Matrix& b) noexcept {
    Matrix4d out{};
    for (std::size_t r = 0u; r < 4u; ++r) {
        for (std::size_t c = 0u; c < 4u; ++c) {
            double sum = 0.0;
            for (std::size_t k = 0u; k < 4u; ++k) {
                sum += static_cast<double>(a[r][k]) * static_cast<double>(b[k][c]);
            }
            out.m[r][c] = sum;
        }
    }
    return out;
}

std::size_t blendIndex(AlphaMode mode, BlendMode blendMode = BlendMode::Standard) noexcept {
    if (!isBlendedAlphaMode(mode)) {
        return kBlendOpaqueIndex;
    }
    return (blendMode == BlendMode::Additive)
               ? kBlendAdditiveIndex
               : kBlendStandardAlphaIndex;
}

std::size_t rasterizerIndex(CullMode cull, bool frontCounterClockwise) noexcept {
    return (static_cast<std::size_t>(cull) * 2u) + (frontCounterClockwise ? 1u : 0u);
}

D3D11_TEXTURE_ADDRESS_MODE toD3DAddress(AddressMode mode) noexcept {
    return mode == AddressMode::Clamp ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
}

D3D11_FILTER toD3DFilter(FilterMode mode) noexcept {
    return mode == FilterMode::Point ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
}

D3D11_CULL_MODE toD3DCull(CullMode mode) noexcept {
    if (mode == CullMode::Back) return D3D11_CULL_BACK;
    if (mode == CullMode::Front) return D3D11_CULL_FRONT;
    return D3D11_CULL_NONE;
}

// Small positive D32_FLOAT depth bias (12 ULPs, clamped <= 7.5e-7f, zero slope scale) paired
// with strict D3D11_COMPARISON_LESS in submitWaterBatch so coplanar floating vegetation
// (e.g. lily pads placed at exact waterY) cannot Z-fight or be washed out by Pass 2 shoreline
// alpha-blending while preserving terrain shoreline depth and submerged-model occlusion (< 1e-6f).
constexpr INT kWaterCoplanarDepthBias = 12;
constexpr float kWaterCoplanarDepthBiasClamp = 7.5e-7f;
constexpr float kWaterCoplanarSlopeScaledDepthBias = 0.f;

HRESULT createWaterRasterizerState(ID3D11Device* device,
                                   CullMode cull,
                                   bool frontCounterClockwise,
                                   ComRef<ID3D11RasterizerState>& outState) noexcept {
    if (!device) {
        return E_UNEXPECTED;
    }
    D3D11_RASTERIZER_DESC desc{};
    desc.FillMode = D3D11_FILL_SOLID;
    desc.CullMode = toD3DCull(cull);
    desc.FrontCounterClockwise = frontCounterClockwise ? TRUE : FALSE;
    desc.DepthBias = kWaterCoplanarDepthBias;
    desc.DepthBiasClamp = kWaterCoplanarDepthBiasClamp;
    desc.SlopeScaledDepthBias = kWaterCoplanarSlopeScaledDepthBias;
    desc.DepthClipEnable = TRUE;
    return device->CreateRasterizerState(&desc, outState.put());
}

HRESULT createWaterDepthStencilState(ID3D11Device* device,
                                     bool writeDepth,
                                     ComRef<ID3D11DepthStencilState>& outState) noexcept {
    if (!device) {
        return E_UNEXPECTED;
    }
    D3D11_DEPTH_STENCIL_DESC desc{};
    desc.DepthEnable = TRUE;
    desc.DepthWriteMask = writeDepth ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    desc.DepthFunc = D3D11_COMPARISON_LESS;
    desc.StencilEnable = FALSE;
    desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    const D3D11_DEPTH_STENCILOP_DESC keepOp{
        D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP,
        D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
    desc.FrontFace = keepOp;
    desc.BackFace = keepOp;
    return device->CreateDepthStencilState(&desc, outState.put());
}

bool isAffineRowMajorMatrix(const Matrix& m) noexcept {
    return m[0][3] == 0.f && m[1][3] == 0.f &&
           m[2][3] == 0.f && m[3][3] == 1.f;
}

bool isNormalizedRgb(const std::array<float, 3>& color) noexcept {
    for (float channel : color) {
        if (!std::isfinite(channel) || channel < 0.f || channel > 1.f) {
            return false;
        }
    }
    return true;
}

struct WaterCameraDepthParams {
    bool valid = false;
    float negZTrans = 0.f;
    float qMinusOne = 0.f;
    float eyeY = 0.f;
    bool hasEyeY = false;
};

double det3d(const std::array<double, 3>& c0,
             const std::array<double, 3>& c1,
             const std::array<double, 3>& c2) noexcept {
    return c0[0] * (c1[1] * c2[2] - c1[2] * c2[1]) -
           c1[0] * (c0[1] * c2[2] - c0[2] * c2[1]) +
           c2[0] * (c0[1] * c1[2] - c0[2] * c1[1]);
}

WaterCameraDepthParams extractWaterCameraDepthParams(const Matrix& vp) noexcept {
    WaterCameraDepthParams out{};
    const double c2x = static_cast<double>(vp[0][2]);
    const double c2y = static_cast<double>(vp[1][2]);
    const double c2z = static_cast<double>(vp[2][2]);
    const double c3x = static_cast<double>(vp[0][3]);
    const double c3y = static_cast<double>(vp[1][3]);
    const double c3z = static_cast<double>(vp[2][3]);

    const double c3LenSq = c3x * c3x + c3y * c3y + c3z * c3z;
    if (!std::isfinite(c3LenSq) || !(c3LenSq > 1e-12)) {
        return out;
    }
    const double q = (c2x * c3x + c2y * c3y + c2z * c3z) / c3LenSq;
    if (!std::isfinite(q) || !(q > 1.0)) {
        return out;
    }

    const double rx = c2x - q * c3x;
    const double ry = c2y - q * c3y;
    const double rz = c2z - q * c3z;
    const double resSq = rx * rx + ry * ry + rz * rz;
    if (!std::isfinite(resSq) || resSq > 1e-6 * q * q * c3LenSq) {
        return out;
    }

    const double zTrans = static_cast<double>(vp[3][2]) - q * static_cast<double>(vp[3][3]);
    const double negZTransD = -zTrans;
    const double qMinusOneD = q - 1.0;
    if (!std::isfinite(negZTransD) || !(negZTransD > 0.0) ||
        !std::isfinite(qMinusOneD) || !(qMinusOneD > 0.0)) {
        return out;
    }

    const float negZTransF = static_cast<float>(negZTransD);
    const float qMinusOneF = static_cast<float>(qMinusOneD);
    if (!std::isfinite(negZTransF) || !(negZTransF > 0.f) ||
        !std::isfinite(qMinusOneF) || !(qMinusOneF > 0.f)) {
        return out;
    }

    out.valid = true;
    out.negZTrans = negZTransF;
    out.qMinusOne = qMinusOneF;

    const std::array<double, 3> a0{
        static_cast<double>(vp[0][0]),
        static_cast<double>(vp[0][1]),
        static_cast<double>(vp[0][3]),
    };
    const std::array<double, 3> a1{
        static_cast<double>(vp[1][0]),
        static_cast<double>(vp[1][1]),
        static_cast<double>(vp[1][3]),
    };
    const std::array<double, 3> a2{
        static_cast<double>(vp[2][0]),
        static_cast<double>(vp[2][1]),
        static_cast<double>(vp[2][3]),
    };
    const std::array<double, 3> rhs{
        -static_cast<double>(vp[3][0]),
        -static_cast<double>(vp[3][1]),
        -static_cast<double>(vp[3][3]),
    };
    const double det = det3d(a0, a1, a2);
    if (std::isfinite(det) && std::abs(det) > 1e-12) {
        const double eyeYD = det3d(a0, rhs, a2) / det;
        const float eyeYF = static_cast<float>(eyeYD);
        if (std::isfinite(eyeYD) && std::isfinite(eyeYF)) {
            out.eyeY = eyeYF;
            out.hasEyeY = true;
        }
    }
    return out;
}

BoundaryViewFogResult evaluateBoundaryViewFogForTarget(
    const BoundaryFogPolicy& policy,
    BoundaryPoint2D cameraXZ,
    BoundaryFogRangePolicy rangePolicy) {
    if (!isValidBoundaryFogRangePolicy(rangePolicy)) {
        throw std::invalid_argument("invalid boundary fog range policy");
    }
    const BoundaryViewFogConfig& rawConfig = policy.viewConfig();
    validateBoundaryFarClipConstraint(rawConfig.farClipConstraint);
    if (rangePolicy == BoundaryFogRangePolicy::RespectPolicyConstraint) {
        return policy.evaluateViewFog(cameraXZ);
    }
    if (rawConfig.farClipConstraint == BoundaryFarClipConstraint::AtLeastFogEnd &&
        rawConfig.original.fogEnd <= rawConfig.original.farClip &&
        rawConfig.custom.fogEnd <= rawConfig.custom.farClip) {
        return policy.evaluateViewFog(cameraXZ);
    }

    // Enforce mandatory wall fog (fogEnd <= farClip) before interpolation when the
    // caller selects EnforceMandatoryClamp, preserving valid interior ranges that
    // already satisfy fogEnd <= farClip.
    BoundaryViewFogConfig effectiveConfig = rawConfig;
    if (effectiveConfig.original.fogEnd > effectiveConfig.original.farClip) {
        effectiveConfig.original = clampBoundaryFogRange(effectiveConfig.original);
    }
    if (effectiveConfig.custom.fogEnd > effectiveConfig.custom.farClip) {
        effectiveConfig.custom = clampBoundaryFogRange(effectiveConfig.custom);
    }
    effectiveConfig.farClipConstraint = BoundaryFarClipConstraint::AtLeastFogEnd;
    return evaluateBoundaryViewFog(policy.polygon(), effectiveConfig, cameraXZ);
}

bool isValidFogRangePair(float start, float end) noexcept {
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

bool isProductionBoundaryFogRange(const BoundaryFogRange& range) noexcept {
    if (!std::isfinite(range.fogStart) ||
        !std::isfinite(range.fogEnd) ||
        !std::isfinite(range.farClip)) {
        return false;
    }
    if (!isValidFogRangePair(range.fogStart, range.fogEnd)) {
        return false;
    }
    return range.farClip >= range.fogEnd && range.farClip > 0.f;
}

struct PipelineUnbindGuard {
    ID3D11DeviceContext* context = nullptr;

    ~PipelineUnbindGuard() noexcept {
        if (context) {
            ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
            ID3D11Buffer* nullCbs[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
            context->PSSetShaderResources(0u, 3u, nullSrvs);
            context->PSSetConstantBuffers(0u, 5u, nullCbs);
            context->VSSetConstantBuffers(0u, 5u, nullCbs);
            context->OMSetRenderTargets(0u, nullptr, nullptr);
        }
    }
};

void clearComputeShaderUavs(ID3D11DeviceContext* context,
                            D3D_FEATURE_LEVEL featureLevel) noexcept {
    if (!context) {
        return;
    }
    constexpr UINT kFl11_0CsUavSlotCount = static_cast<UINT>(D3D11_PS_CS_UAV_REGISTER_COUNT);
#ifdef D3D11_1_UAV_SLOT_COUNT
    constexpr UINT kFl11_1CsUavSlotCount = static_cast<UINT>(D3D11_1_UAV_SLOT_COUNT);
#else
    constexpr UINT kFl11_1CsUavSlotCount = 64u;
#endif
    static_assert(kFl11_1CsUavSlotCount >= kFl11_0CsUavSlotCount,
                  "FL11.1 CS UAV slot count must cover FL11.0");
    static ID3D11UnorderedAccessView* const kNullUavs[kFl11_1CsUavSlotCount] = {};
    const UINT slotCount = (featureLevel >= D3D_FEATURE_LEVEL_11_1)
                               ? kFl11_1CsUavSlotCount
                               : kFl11_0CsUavSlotCount;
    context->CSSetUnorderedAccessViews(0u, slotCount, kNullUavs, nullptr);
}

bool buildSkyboxViewProjection(const pp::SkyCameraBasis& basis,
                               float verticalFovRadians,
                               float aspectRatio,
                               Matrix& outViewProjection) noexcept {
    if (!pp::isValidSkyCameraBasis(basis) ||
        !std::isfinite(verticalFovRadians) ||
        !std::isfinite(aspectRatio)) {
        return false;
    }
    const double fov = static_cast<double>(verticalFovRadians);
    const double aspect = static_cast<double>(aspectRatio);
    if (!(fov > 0.0 && fov < kPi) || !(aspect >= 1e-6 && aspect <= 1e6)) {
        return false;
    }
    const double tanHalfFov = std::tan(0.5 * fov);
    if (!std::isfinite(tanHalfFov) || !(tanHalfFov >= 1e-6 && tanHalfFov <= 1e6)) {
        return false;
    }

    constexpr double kSkyNear = 0.1;
    constexpr double kSkyFar = 10.0;
    const double yScale = 1.0 / tanHalfFov;
    const double xScale = yScale / aspect;
    const double q = kSkyFar / (kSkyFar - kSkyNear);
    const double zTrans = -kSkyNear * q;

    const double rx = static_cast<double>(basis.right.x);
    const double ry = static_cast<double>(basis.right.y);
    const double rz = static_cast<double>(basis.right.z);
    const double ux = static_cast<double>(basis.up.x);
    const double uy = static_cast<double>(basis.up.y);
    const double uz = static_cast<double>(basis.up.z);
    const double fx = static_cast<double>(basis.forward.x);
    const double fy = static_cast<double>(basis.forward.y);
    const double fz = static_cast<double>(basis.forward.z);

    const std::array<std::array<double, 4>, 4> m{{
        {rx * xScale, ux * yScale, fx * q, fx},
        {ry * xScale, uy * yScale, fy * q, fy},
        {rz * xScale, uz * yScale, fz * q, fz},
        {0.0,         0.0,         zTrans, 0.0},
    }};

    Matrix result{};
    for (std::size_t r = 0u; r < 4u; ++r) {
        for (std::size_t c = 0u; c < 4u; ++c) {
            const double val = m[r][c];
            if (!std::isfinite(val) ||
                std::abs(val) > static_cast<double>((std::numeric_limits<float>::max)())) {
                return false;
            }
            const float narrowed = static_cast<float>(val);
            if (!std::isfinite(narrowed)) {
                return false;
            }
            result[r][c] = (narrowed == 0.f) ? 0.f : narrowed;
        }
    }
    outViewProjection = result;
    return true;
}

bool computeFallbackSkyHorizonY(const pp::SkyCameraBasis& basis,
                                float verticalFovRadians,
                                float& outHorizonY) noexcept {
    if (!pp::isValidSkyCameraBasis(basis) || !std::isfinite(verticalFovRadians)) {
        return false;
    }
    const double fov = static_cast<double>(verticalFovRadians);
    if (!(fov > 0.0 && fov < kPi)) {
        return false;
    }
    const double fwdY = std::clamp(static_cast<double>(basis.forward.y), -1.0, 1.0);
    const double pitchD = std::asin(fwdY);
    if (std::isfinite(pitchD) && std::abs(pitchD) < (kHalfPi - 1e-6)) {
        const std::optional<float> horizon =
            pp::skyHorizonViewportY(static_cast<float>(pitchD), verticalFovRadians);
        if (horizon.has_value()) {
            outHorizonY = *horizon;
            return true;
        }
    }
    outHorizonY = (fwdY >= 0.0) ? 1.0e6f : -1.0e6f;
    return true;
}

HRESULT prepareBatchConstants(const OffscreenPassTarget& target,
                              const DrawBatch& batch,
                              BlendMode blendMode,
                              bool nightVisionActive,
                              bool thermalVisionActive,
                              bool actorBatchSubmission,
                              BatchConstants& outConstants,
                              BoundaryFogConstants& outBoundaryConstants,
                              std::vector<BoundaryEdgeGpu>& outBoundaryEdges,
                              std::size_t& outVertexBytes,
                              std::size_t& outIndexBytes) noexcept {
    const bool useBoundaryFog = (target.boundaryFog != nullptr);
    FogParams effectiveFog = batch.fog;
    float invFogRange = 0.f;
    outBoundaryConstants = BoundaryFogConstants{};
    outBoundaryEdges.clear();

    if (!isValidBoundaryFogRangePolicy(target.boundaryFogRangePolicy)) {
        return E_INVALIDARG;
    }

    if (useBoundaryFog) {
        if (!isAffineRowMajorMatrix(batch.world)) {
            return DXGI_ERROR_UNSUPPORTED;
        }

        const auto& vertices = target.boundaryFog->polygon().vertices();
        if (vertices.size() < 3u) {
            return E_INVALIDARG;
        }
        if (vertices.size() > kMaxBoundaryPolygonVertices) {
            return DXGI_ERROR_UNSUPPORTED;
        }

        BoundaryViewFogResult viewFog{};
        try {
            viewFog = evaluateBoundaryViewFogForTarget(
                *target.boundaryFog, target.cameraXZ, target.boundaryFogRangePolicy);
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (const std::exception&) {
            return E_INVALIDARG;
        }

        const float wallFadeWidth = target.boundaryFog->wallFadeWidth();
        if (!std::isfinite(wallFadeWidth) || !(wallFadeWidth > 0.f)) {
            return E_INVALIDARG;
        }
        const bool requireFarAtLeastFogEnd =
            (target.boundaryFogRangePolicy == BoundaryFogRangePolicy::EnforceMandatoryClamp) ||
            (target.boundaryFog->viewConfig().farClipConstraint ==
             BoundaryFarClipConstraint::AtLeastFogEnd);
        if (!viewFog.fog.enabled || !std::isfinite(viewFog.farClip) ||
            !(viewFog.farClip > 0.f) ||
            (requireFarAtLeastFogEnd && !(viewFog.farClip >= viewFog.fog.end))) {
            return E_INVALIDARG;
        }

        effectiveFog = viewFog.fog;
        invFogRange = 1.f / (effectiveFog.end - effectiveFog.start);
        if (!std::isfinite(invFogRange) || invFogRange <= 0.f) {
            return E_INVALIDARG;
        }

        ResolvedBoundaryFarClipGuard resolvedGuard{};
        if (!resolveBoundaryFarClipGuard(
                target.farClipGuard, viewFog.farClip, effectiveFog.end, resolvedGuard)) {
            return E_INVALIDARG;
        }

        try {
            outBoundaryEdges.reserve(vertices.size());
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }

        double minX = static_cast<double>(vertices[0].x);
        double maxX = minX;
        double minY = static_cast<double>(vertices[0].y);
        double maxY = minY;

        for (std::size_t i = 0u; i < vertices.size(); ++i) {
            const BoundaryPoint2D& a = vertices[i];
            const BoundaryPoint2D& b = vertices[(i + 1u == vertices.size()) ? 0u : (i + 1u)];
            if (!std::isfinite(a.x) || !std::isfinite(a.y) ||
                !std::isfinite(b.x) || !std::isfinite(b.y)) {
                return E_INVALIDARG;
            }
            const double ax = static_cast<double>(a.x);
            const double ay = static_cast<double>(a.y);
            const double bx = static_cast<double>(b.x);
            const double by = static_cast<double>(b.y);
            if (ax < minX) minX = ax;
            if (ax > maxX) maxX = ax;
            if (ay < minY) minY = ay;
            if (ay > maxY) maxY = ay;

            const double dx = bx - ax;
            const double dy = by - ay;
            const double len = std::hypot(dx, dy);
            if (!(len > 0.0) || !std::isfinite(len)) {
                return E_INVALIDARG;
            }
            const float lenF = static_cast<float>(len);
            const float dirX = static_cast<float>(dx / len);
            const float dirY = static_cast<float>(dy / len);
            if (!std::isfinite(lenF) || !(lenF > 0.f) ||
                !std::isfinite(dirX) || !std::isfinite(dirY)) {
                return E_INVALIDARG;
            }

            BoundaryEdgeGpu edge{};
            edge.ab = {a.x, a.y, b.x, b.y};
            edge.dirLen = {dirX, dirY, lenF, 0.f};
            outBoundaryEdges.push_back(edge);
        }

        outBoundaryConstants.boundaryParams = {
            viewFog.farClip,
            wallFadeWidth,
            resolvedGuard.active ? resolvedGuard.guardStart : 0.f,
            resolvedGuard.active ? resolvedGuard.invGuardRange : 0.f,
        };
        outBoundaryConstants.boundaryBounds = {
            static_cast<float>(minX),
            static_cast<float>(minY),
            static_cast<float>(maxX),
            static_cast<float>(maxY),
        };
        outBoundaryConstants.boundaryFlags = {
            1u,
            static_cast<std::uint32_t>(outBoundaryEdges.size()),
            resolvedGuard.active ? 1u : 0u,
            0u,
        };
    } else {
        invFogRange = effectiveFog.enabled ? (1.f / (effectiveFog.end - effectiveFog.start)) : 0.f;
        if (effectiveFog.enabled && (!std::isfinite(invFogRange) || invFogRange <= 0.f)) {
            return E_INVALIDARG;
        }
    }

    constexpr std::size_t kMaxUint = static_cast<std::size_t>(std::numeric_limits<UINT>::max());
    if (batch.vertices.size() > kMaxUint / sizeof(SceneVertex) ||
        batch.indices.size() > kMaxUint / sizeof(std::uint32_t) ||
        batch.indices.size() > kMaxUint) {
        return E_INVALIDARG;
    }
    outVertexBytes = batch.vertices.size() * sizeof(SceneVertex);
    outIndexBytes = batch.indices.size() * sizeof(std::uint32_t);

    outConstants = BatchConstants{};
    outConstants.world = batch.world;
    outConstants.viewProjection = batch.viewProjection;
    outConstants.fogParams = {
        effectiveFog.start,
        invFogRange,
        effectiveFog.enabled ? 1.f : 0.f,
        batch.state.alphaReference,
    };
    outConstants.fogColor = {effectiveFog.color[0], effectiveFog.color[1], effectiveFog.color[2], 0.f};
    const bool alphaTest = batch.state.alpha == AlphaMode::AlphaTest ||
                           batch.state.alpha == AlphaMode::AlphaTestAndBlend;
    std::uint32_t blendFlags =
        (blendMode == BlendMode::Additive && isBlendedAlphaMode(batch.state.alpha))
            ? kBatchFlagAdditiveBlend
            : 0u;
    if (thermalVisionActive) {
        blendFlags |= kBatchFlagThermalVision;
        if (actorBatchSubmission) {
            blendFlags |= kBatchFlagActorBatch;
        }
    } else if (nightVisionActive) {
        blendFlags |= kBatchFlagNightVision;
    }
    outConstants.flags = {
        static_cast<std::uint32_t>(batch.state.colorOrder),
        static_cast<std::uint32_t>(batch.state.vertexColor),
        alphaTest ? 1u : 0u,
        blendFlags,
    };
    return S_OK;
}

std::size_t computeDynamicBufferTargetBytes(std::size_t requiredBytes) noexcept {
    constexpr std::size_t kMaxBytes =
        static_cast<std::size_t>(std::numeric_limits<UINT>::max());
    constexpr std::size_t kMinBytes = 4096u;
    constexpr std::size_t kAlignBytes = 4096u;
    constexpr std::size_t kMaxHeadroomBytes = std::size_t{8u} * 1024u * 1024u;

    if (requiredBytes >= kMaxBytes) {
        return kMaxBytes;
    }
    const std::size_t maxAdditional = kMaxBytes - requiredBytes;
    const std::size_t headroomCap = std::min(kMaxHeadroomBytes, maxAdditional);
    const std::size_t geometricHeadroom = std::min(requiredBytes / 2u, headroomCap);
    std::size_t target = requiredBytes + geometricHeadroom;
    if (target < kMinBytes) {
        target = kMinBytes;
    }
    const std::size_t remainder = target % kAlignBytes;
    if (remainder != 0u) {
        const std::size_t pad = kAlignBytes - remainder;
        const std::size_t currentHeadroom = target - requiredBytes;
        if (currentHeadroom <= headroomCap && pad <= headroomCap - currentHeadroom) {
            target += pad;
        }
    }
    return target;
}

} // namespace

void D3D11Renderer::setUploadTiming(bool enabled) noexcept {
    uploadTimingEnabled_ = enabled;
    uploadNanoseconds_ = 0u;
    uploadBytes_ = 0u;
}

void D3D11Renderer::reset() noexcept {
    initialized_ = false;
    featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    vertexCapacityBytes_ = 0u;
    indexCapacityBytes_ = 0u;
    skyboxVertexCapacityBytes_ = 0u;
    skyboxIndexCapacityBytes_ = 0u;
    skyboxGeometryCache_ = SkyboxGeometryCacheKey{};
    boundaryEdgeCapacity_ = 0u;
    nightVisionActive_ = false;
    nextNightVisionEffectHandle_ = 0;
    nightVisionEffectHandles_.clear();
    uploadNanoseconds_ = 0u;
    uploadBytes_ = 0u;
    sortedIndicesScratch_.clear();
    transparentTriangleScratch_.clear();
    for (auto& state : rasterizerStates_) state.reset();
    for (auto& state : blendStates_) state.reset();
    for (auto& state : depthStates_) state.reset();
    for (auto& state : samplers_) state.reset();
    for (auto& state : anisoSamplers_) state.reset();
    staticGeoCache_.clear();
    modernConstantBuffer_.reset();
    shadowSampler_.reset();
    shadowVertexShader_.reset();
    shadowPixelShader_.reset();
    shadowSrv_.reset();
    shadowDsv_.reset();
    shadowTexture_.reset();
    shadowRasterizer_.reset();
    shadowSize_ = 0u;
    skyboxIndexBuffer_.reset();
    skyboxVertexBuffer_.reset();
    indexBuffer_.reset();
    vertexBuffer_.reset();
    boundaryEdgeSrv_.reset();
    boundaryEdgeBuffer_.reset();
    skyboxConstantBuffer_.reset();
    skyConstantBuffer_.reset();
    waterConstantBuffer_.reset();
    boundaryConstantBuffer_.reset();
    constantBuffer_.reset();
    skyboxInputLayout_.reset();
    inputLayout_.reset();
    skyboxPixelShader_.reset();
    skyboxVertexShader_.reset();
    skyPixelShader_.reset();
    skyVertexShader_.reset();
    boundaryWaterPixelShader_.reset();
    waterPixelShader_.reset();
    waterVertexShader_.reset();
    boundaryPixelShader_.reset();
    boundaryVertexShader_.reset();
    pixelShader_.reset();
    vertexShader_.reset();
    context_.reset();
    device_.reset();
}

HRESULT D3D11Renderer::initialize(ID3D11Device* device, ID3D11DeviceContext* immediateContext) noexcept {
    reset();
    lastError_.clear();

    if (!device || !immediateContext) {
        return E_INVALIDARG;
    }
    const D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
    if (level < D3D_FEATURE_LEVEL_11_0) {
        return DXGI_ERROR_UNSUPPORTED;
    }
    if (immediateContext->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        return E_INVALIDARG;
    }
    if (!belongsToDevice(immediateContext, device)) {
        return E_INVALIDARG;
    }

    device_ = ComRef<ID3D11Device>::fromBorrowed(device);
    context_ = ComRef<ID3D11DeviceContext>::fromBorrowed(immediateContext);
    featureLevel_ = level;

    ComRef<ID3DBlob> vsBlob;
    HRESULT hr = compileInlineShader(kSceneVsEntry, kSceneVsProfile, vsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> psBlob;
    hr = compileInlineShader(kScenePsEntry, kScenePsProfile, psBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> boundaryVsBlob;
    hr = compileInlineShader(kBoundarySceneVsEntry, kSceneVsProfile, boundaryVsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> boundaryPsBlob;
    hr = compileInlineShader(kBoundaryScenePsEntry, kScenePsProfile, boundaryPsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> waterVsBlob;
    hr = compileInlineShader(kWaterSceneVsEntry, kSceneVsProfile, waterVsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> waterPsBlob;
    hr = compileInlineShader(kWaterScenePsEntry, kScenePsProfile, waterPsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> boundaryWaterPsBlob;
    hr = compileInlineShader(kBoundaryWaterScenePsEntry, kScenePsProfile, boundaryWaterPsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> skyVsBlob;
    hr = compileInlineShader(kBoundarySkyVsEntry, kSceneVsProfile, skyVsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> skyPsBlob;
    hr = compileInlineShader(kBoundarySkyPsEntry, kScenePsProfile, skyPsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> skyboxVsBlob;
    hr = compileInlineShader(kBoundarySkyboxVsEntry, kSceneVsProfile, skyboxVsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> skyboxPsBlob;
    hr = compileInlineShader(kBoundarySkyboxPsEntry, kScenePsProfile, skyboxPsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                     nullptr, vertexShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                    nullptr, pixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreateVertexShader(boundaryVsBlob->GetBufferPointer(), boundaryVsBlob->GetBufferSize(),
                                     nullptr, boundaryVertexShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(boundaryPsBlob->GetBufferPointer(), boundaryPsBlob->GetBufferSize(),
                                    nullptr, boundaryPixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreateVertexShader(waterVsBlob->GetBufferPointer(), waterVsBlob->GetBufferSize(),
                                     nullptr, waterVertexShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(waterPsBlob->GetBufferPointer(), waterPsBlob->GetBufferSize(),
                                    nullptr, waterPixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(boundaryWaterPsBlob->GetBufferPointer(), boundaryWaterPsBlob->GetBufferSize(),
                                    nullptr, boundaryWaterPixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreateVertexShader(skyVsBlob->GetBufferPointer(), skyVsBlob->GetBufferSize(),
                                     nullptr, skyVertexShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(skyPsBlob->GetBufferPointer(), skyPsBlob->GetBufferSize(),
                                    nullptr, skyPixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreateVertexShader(skyboxVsBlob->GetBufferPointer(), skyboxVsBlob->GetBufferSize(),
                                     nullptr, skyboxVertexShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    hr = device_->CreatePixelShader(skyboxPsBlob->GetBufferPointer(), skyboxPsBlob->GetBufferSize(),
                                    nullptr, skyboxPixelShader_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    const D3D11_INPUT_ELEMENT_DESC inputElements[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u,
         static_cast<UINT>(offsetof(SceneVertex, position)), D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u,
         static_cast<UINT>(offsetof(SceneVertex, u)), D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u,
         static_cast<UINT>(offsetof(SceneVertex, color)), D3D11_INPUT_PER_VERTEX_DATA, 0u},
    };
    hr = device_->CreateInputLayout(
        inputElements, static_cast<UINT>(sizeof(inputElements) / sizeof(inputElements[0])),
        vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), inputLayout_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    const D3D11_INPUT_ELEMENT_DESC skyboxInputElements[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u,
         static_cast<UINT>(offsetof(SceneVertex, position)), D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u,
         static_cast<UINT>(offsetof(SceneVertex, u)), D3D11_INPUT_PER_VERTEX_DATA, 0u},
    };
    hr = device_->CreateInputLayout(
        skyboxInputElements,
        static_cast<UINT>(sizeof(skyboxInputElements) / sizeof(skyboxInputElements[0])),
        skyboxVsBlob->GetBufferPointer(), skyboxVsBlob->GetBufferSize(), skyboxInputLayout_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<UINT>(sizeof(BatchConstants));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&cbDesc, nullptr, constantBuffer_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    D3D11_BUFFER_DESC boundaryCbDesc{};
    boundaryCbDesc.ByteWidth = static_cast<UINT>(sizeof(BoundaryFogConstants));
    boundaryCbDesc.Usage = D3D11_USAGE_DYNAMIC;
    boundaryCbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    boundaryCbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&boundaryCbDesc, nullptr, boundaryConstantBuffer_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    D3D11_BUFFER_DESC waterCbDesc{};
    waterCbDesc.ByteWidth = static_cast<UINT>(sizeof(WaterShorelineConstants));
    waterCbDesc.Usage = D3D11_USAGE_DYNAMIC;
    waterCbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    waterCbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&waterCbDesc, nullptr, waterConstantBuffer_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    D3D11_BUFFER_DESC skyCbDesc{};
    skyCbDesc.ByteWidth = static_cast<UINT>(sizeof(BoundarySkyConstants));
    skyCbDesc.Usage = D3D11_USAGE_DYNAMIC;
    skyCbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    skyCbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&skyCbDesc, nullptr, skyConstantBuffer_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    D3D11_BUFFER_DESC skyboxCbDesc{};
    skyboxCbDesc.ByteWidth = static_cast<UINT>(sizeof(BoundarySkyboxConstants));
    skyboxCbDesc.Usage = D3D11_USAGE_DYNAMIC;
    skyboxCbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    skyboxCbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&skyboxCbDesc, nullptr, skyboxConstantBuffer_.put());
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    for (AddressMode addrU : {AddressMode::Wrap, AddressMode::Clamp}) {
        for (AddressMode addrV : {AddressMode::Wrap, AddressMode::Clamp}) {
            for (FilterMode filter : {FilterMode::Point, FilterMode::Linear}) {
                D3D11_SAMPLER_DESC desc{};
                desc.Filter = toD3DFilter(filter);
                desc.AddressU = toD3DAddress(addrU);
                desc.AddressV = toD3DAddress(addrV);
                desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                desc.MaxAnisotropy = 1u;
                desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
                desc.MinLOD = 0.f;
                desc.MaxLOD = D3D11_FLOAT32_MAX;
                hr = device_->CreateSamplerState(
                    &desc, samplers_[samplerIndex(addrU, addrV, filter)].put());
                if (FAILED(hr)) {
                    reset();
                    return hr;
                }
            }
        }
    }

    for (DepthMode mode : {DepthMode::ReadWrite, DepthMode::ReadOnly, DepthMode::Disabled}) {
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable = (mode != DepthMode::Disabled) ? TRUE : FALSE;
        desc.DepthWriteMask = (mode == DepthMode::ReadWrite)
                                  ? D3D11_DEPTH_WRITE_MASK_ALL
                                  : D3D11_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = (mode != DepthMode::Disabled)
                             ? D3D11_COMPARISON_LESS_EQUAL
                             : D3D11_COMPARISON_ALWAYS;
        desc.StencilEnable = FALSE;
        desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
        desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
        const D3D11_DEPTH_STENCILOP_DESC keepOp{
            D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP,
            D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
        desc.FrontFace = keepOp;
        desc.BackFace = keepOp;
        hr = device_->CreateDepthStencilState(&desc, depthStates_[depthIndex(mode)].put());
        if (FAILED(hr)) {
            reset();
            return hr;
        }
    }

    for (std::size_t slot = 0u; slot < blendStates_.size(); ++slot) {
        D3D11_BLEND_DESC desc{};
        desc.AlphaToCoverageEnable = FALSE;
        desc.IndependentBlendEnable = FALSE;
        auto& rt = desc.RenderTarget[0];
        if (slot == kBlendAdditiveIndex) {
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D11_BLEND_ONE;
            rt.DestBlend = D3D11_BLEND_ONE;
            rt.BlendOp = D3D11_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE;
            rt.DestBlendAlpha = D3D11_BLEND_ONE;
            rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        } else {
            rt.BlendEnable = (slot == kBlendStandardAlphaIndex) ? TRUE : FALSE;
            rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D11_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE;
            rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        }
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = device_->CreateBlendState(&desc, blendStates_[slot].put());
        if (FAILED(hr)) {
            reset();
            return hr;
        }
    }

    for (CullMode cull : {CullMode::None, CullMode::Back, CullMode::Front}) {
        for (bool frontCCW : {false, true}) {
            D3D11_RASTERIZER_DESC desc{};
            desc.FillMode = D3D11_FILL_SOLID;
            desc.CullMode = toD3DCull(cull);
            desc.FrontCounterClockwise = frontCCW ? TRUE : FALSE;
            desc.DepthClipEnable = TRUE;
            hr = device_->CreateRasterizerState(
                &desc, rasterizerStates_[rasterizerIndex(cull, frontCCW)].put());
            if (FAILED(hr)) {
                reset();
                return hr;
            }
        }
    }

    initialized_ = true;
    return S_OK;
}

HRESULT D3D11Renderer::ensureDynamicBuffer(ComRef<ID3D11Buffer>& buffer,
                                           std::size_t& capacityBytes,
                                           std::size_t requiredBytes,
                                           UINT bindFlags) noexcept {
    if (!device_) {
        return E_UNEXPECTED;
    }
    if (requiredBytes == 0u || requiredBytes > static_cast<std::size_t>(std::numeric_limits<UINT>::max())) {
        return E_INVALIDARG;
    }
    if (buffer && capacityBytes >= requiredBytes) {
        return S_OK;
    }

    std::size_t allocatedBytes = computeDynamicBufferTargetBytes(requiredBytes);

    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(allocatedBytes);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = bindFlags;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    ComRef<ID3D11Buffer> replacement;
    HRESULT hr = device_->CreateBuffer(&desc, nullptr, replacement.put());
    if ((FAILED(hr) || !replacement) && allocatedBytes > requiredBytes) {
        allocatedBytes = requiredBytes;
        desc.ByteWidth = static_cast<UINT>(allocatedBytes);
        hr = device_->CreateBuffer(&desc, nullptr, replacement.put());
    }
    if (FAILED(hr)) {
        return hr;
    }
    if (!replacement) {
        return E_FAIL;
    }

    buffer = std::move(replacement);
    capacityBytes = allocatedBytes;
    return S_OK;
}

HRESULT D3D11Renderer::uploadDynamicBuffer(ID3D11Buffer* buffer,
                                           const void* data,
                                           std::size_t byteCount,
                                           bool recordUploadTiming) noexcept {
    if (!context_) {
        return E_UNEXPECTED;
    }
    if (!buffer || !data || byteCount == 0u) {
        return E_INVALIDARG;
    }
    const bool timeUpload = recordUploadTiming && uploadTimingEnabled_;
    std::chrono::steady_clock::time_point startTime{};
    if (timeUpload) {
        startTime = std::chrono::steady_clock::now();
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = context_->Map(buffer, 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr)) {
        return hr;
    }
    if (!mapped.pData) {
        context_->Unmap(buffer, 0u);
        return E_FAIL;
    }
    std::memcpy(mapped.pData, data, byteCount);
    context_->Unmap(buffer, 0u);
    if (timeUpload) {
        const auto endTime = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::nanoseconds>(endTime - startTime);
        constexpr std::uint64_t kMaxU64 = (std::numeric_limits<std::uint64_t>::max)();
        if (elapsed.count() > 0) {
            const auto deltaNs = static_cast<std::uint64_t>(elapsed.count());
            uploadNanoseconds_ = (deltaNs > kMaxU64 - uploadNanoseconds_)
                                     ? kMaxU64
                                     : (uploadNanoseconds_ + deltaNs);
        }
        const auto deltaBytes = static_cast<std::uint64_t>(byteCount);
        uploadBytes_ = (deltaBytes > kMaxU64 - uploadBytes_)
                           ? kMaxU64
                           : (uploadBytes_ + deltaBytes);
    }
    return S_OK;
}

HRESULT D3D11Renderer::ensureBoundaryEdgeBuffer(std::size_t requiredEdges) noexcept {
    if (!device_) {
        return E_UNEXPECTED;
    }
    if (requiredEdges < 3u) {
        return E_INVALIDARG;
    }
    if (requiredEdges > kMaxBoundaryPolygonVertices) {
        return DXGI_ERROR_UNSUPPORTED;
    }
    constexpr std::size_t kMaxUint = static_cast<std::size_t>(std::numeric_limits<UINT>::max());
    if (requiredEdges > kMaxUint / sizeof(BoundaryEdgeGpu)) {
        return E_INVALIDARG;
    }
    if (boundaryEdgeBuffer_ && boundaryEdgeSrv_ && boundaryEdgeCapacity_ >= requiredEdges) {
        return S_OK;
    }

    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(requiredEdges * sizeof(BoundaryEdgeGpu));
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    desc.StructureByteStride = static_cast<UINT>(sizeof(BoundaryEdgeGpu));

    ComRef<ID3D11Buffer> replacementBuffer;
    HRESULT hr = device_->CreateBuffer(&desc, nullptr, replacementBuffer.put());
    if (FAILED(hr)) {
        return hr;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.FirstElement = 0u;
    srvDesc.Buffer.NumElements = static_cast<UINT>(requiredEdges);

    ComRef<ID3D11ShaderResourceView> replacementSrv;
    hr = device_->CreateShaderResourceView(replacementBuffer.get(), &srvDesc, replacementSrv.put());
    if (FAILED(hr)) {
        return hr;
    }

    boundaryEdgeBuffer_ = std::move(replacementBuffer);
    boundaryEdgeSrv_ = std::move(replacementSrv);
    boundaryEdgeCapacity_ = requiredEdges;
    return S_OK;
}

HRESULT D3D11Renderer::prepareSortedTransparentModelIndices(
    const DrawBatch& batch,
    const std::uint32_t*& outIndicesPtr) noexcept {
    outIndicesPtr = batch.indices.data();
    const std::size_t indexCount = batch.indices.size();
    if (indexCount < 6u || (indexCount % 3u) != 0u) {
        return S_OK;
    }

    const Matrix4d wvp = multiplyMatricesD(batch.world, batch.viewProjection);
    for (std::size_t r = 0u; r < 4u; ++r) {
        if (!std::isfinite(wvp.m[r][2]) || !std::isfinite(wvp.m[r][3])) {
            return S_OK;
        }
    }

    const double wDirMag =
        std::abs(wvp.m[0][3]) + std::abs(wvp.m[1][3]) + std::abs(wvp.m[2][3]);
    const bool useClipW = (wDirMag > 1e-12);
    const double orthoInvW = (!useClipW && std::abs(wvp.m[3][3]) > 1e-12)
                                 ? (1.0 / wvp.m[3][3])
                                 : 0.0;
    if (!useClipW && (!std::isfinite(orthoInvW) || orthoInvW == 0.0)) {
        return S_OK;
    }

    const std::size_t triCount = indexCount / 3u;
    try {
        transparentTriangleScratch_.clear();
        transparentTriangleScratch_.reserve(triCount);

        bool alreadySorted = true;
        double prevDepth = 0.0;
        for (std::size_t t = 0u; t < triCount; ++t) {
            const std::size_t base = t * 3u;
            const Point& p0 = batch.vertices[batch.indices[base + 0u]].position;
            const Point& p1 = batch.vertices[batch.indices[base + 1u]].position;
            const Point& p2 = batch.vertices[batch.indices[base + 2u]].position;
            const double cx = (static_cast<double>(p0.x) +
                               static_cast<double>(p1.x) +
                               static_cast<double>(p2.x)) * (1.0 / 3.0);
            const double cy = (static_cast<double>(p0.y) +
                               static_cast<double>(p1.y) +
                               static_cast<double>(p2.y)) * (1.0 / 3.0);
            const double cz = (static_cast<double>(p0.z) +
                               static_cast<double>(p1.z) +
                               static_cast<double>(p2.z)) * (1.0 / 3.0);
            const double depth = useClipW
                ? (cx * wvp.m[0][3] + cy * wvp.m[1][3] + cz * wvp.m[2][3] + wvp.m[3][3])
                : ((cx * wvp.m[0][2] + cy * wvp.m[1][2] + cz * wvp.m[2][2] + wvp.m[3][2]) * orthoInvW);
            if (!std::isfinite(depth)) {
                return S_OK;
            }
            transparentTriangleScratch_.push_back(
                TransparentTriangleSortEntry{depth, static_cast<std::uint32_t>(base)});
            if (t > 0u && prevDepth < depth) {
                alreadySorted = false;
            }
            prevDepth = depth;
        }

        if (alreadySorted) {
            return S_OK;
        }

        std::stable_sort(
            transparentTriangleScratch_.begin(),
            transparentTriangleScratch_.end(),
            [](const TransparentTriangleSortEntry& a,
               const TransparentTriangleSortEntry& b) noexcept {
                return a.depth > b.depth;
            });

        sortedIndicesScratch_.clear();
        sortedIndicesScratch_.reserve(indexCount);
        for (const TransparentTriangleSortEntry& entry : transparentTriangleScratch_) {
            const std::size_t base = static_cast<std::size_t>(entry.firstIndex);
            sortedIndicesScratch_.push_back(batch.indices[base + 0u]);
            sortedIndicesScratch_.push_back(batch.indices[base + 1u]);
            sortedIndicesScratch_.push_back(batch.indices[base + 2u]);
        }
        outIndicesPtr = sortedIndicesScratch_.data();
        return S_OK;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}

HRESULT D3D11Renderer::submitBatch(const OffscreenPassTarget& target,
                                   const DrawBatch& batch,
                                   ID3D11ShaderResourceView* textureSrv,
                                   BlendMode blendMode) noexcept {
    if (!initialized_ || !device_ || !context_ || !vertexShader_ || !pixelShader_ ||
        !boundaryVertexShader_ || !boundaryPixelShader_ ||
        !constantBuffer_ || !boundaryConstantBuffer_) {
        return E_UNEXPECTED;
    }
    if (!target.colorTarget || !textureSrv) {
        return E_INVALIDARG;
    }
    if (!isValidBlendMode(blendMode)) {
        return E_INVALIDARG;
    }
    const bool useStaticCache =
        (batch.staticGeometryKey != 0u) &&
        !shouldSortTransparentModelTriangles(batch, blendMode);
    const bool staticCacheHit = useStaticCache && [&]() noexcept {
        const auto it = staticGeoCache_.find(batch.staticGeometryKey);
        return it != staticGeoCache_.end() &&
               it->second.vertexCount == batch.vertices.size() &&
               it->second.indexCount == batch.indices.size();
    }();
    try {
        validateViewport(target.viewport);
        if (!staticCacheHit) {
            validateDrawBatch(batch, true);
        }
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }
    if (blendMode == BlendMode::Additive && !isBlendedAlphaMode(batch.state.alpha)) {
        return E_INVALIDARG;
    }
    if (!isValidD3D11Viewport(target.viewport)) {
        return E_INVALIDARG;
    }
    if (batch.state.depth != DepthMode::Disabled && !target.depthTarget) {
        return E_INVALIDARG;
    }
    if (!belongsToDevice(target.colorTarget, device_.get()) ||
        !belongsToDevice(textureSrv, device_.get())) {
        return E_INVALIDARG;
    }
    if (target.depthTarget && !belongsToDevice(target.depthTarget, device_.get())) {
        return E_INVALIDARG;
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    target.colorTarget->GetDesc(&rtvDesc);
    if (rtvDesc.ViewDimension == D3D11_RTV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    ComRef<ID3D11Resource> rtvResource;
    target.colorTarget->GetResource(rtvResource.put());
    if (!rtvResource) {
        return E_INVALIDARG;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    textureSrv->GetDesc(&srvDesc);
    if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    if (srvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
        return DXGI_ERROR_UNSUPPORTED;
    }
    ComRef<ID3D11Resource> srvResource;
    textureSrv->GetResource(srvResource.put());
    if (!srvResource) {
        return E_INVALIDARG;
    }

    ComRef<IUnknown> srvIdentity;
    if (batch.state.depth != DepthMode::Disabled) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        target.depthTarget->GetDesc(&dsvDesc);
        if (dsvDesc.ViewDimension == D3D11_DSV_DIMENSION_UNKNOWN) {
            return E_INVALIDARG;
        }
        if (batch.state.depth == DepthMode::ReadWrite &&
            (dsvDesc.Flags & D3D11_DSV_READ_ONLY_DEPTH) != 0u) {
            return E_INVALIDARG;
        }
        ComRef<ID3D11Resource> dsvResource;
        target.depthTarget->GetResource(dsvResource.put());
        if (!dsvResource) {
            return E_INVALIDARG;
        }
        RenderTargetSurfaceShape rtvShape{};
        RenderTargetSurfaceShape dsvShape{};
        if (!extractRtvSurfaceShape(rtvResource.get(), rtvDesc, rtvShape) ||
            !extractDsvSurfaceShape(dsvResource.get(), dsvDesc, dsvShape) ||
            !rtvShape.matches(dsvShape)) {
            return E_INVALIDARG;
        }
        const bool rtvCanBindAsSrv = (rtvShape.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0u;
        if (rtvOverlapsTexture2DSrv(
                rtvResource.get(), rtvDesc, srvResource.get(), srvDesc, srvIdentity, rtvCanBindAsSrv)) {
            return E_INVALIDARG;
        }
        const bool dsvCanBindAsSrv = (dsvShape.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0u;
        if (dsvHazardsTexture2DSrv(
                dsvResource.get(), dsvDesc, srvResource.get(), srvDesc, srvIdentity, dsvCanBindAsSrv)) {
            return E_INVALIDARG;
        }
    } else if (rtvOverlapsTexture2DSrv(
                   rtvResource.get(), rtvDesc, srvResource.get(), srvDesc, srvIdentity, true)) {
        return E_INVALIDARG;
    }

    BatchConstants constants{};
    BoundaryFogConstants boundaryConstants{};
    std::vector<BoundaryEdgeGpu> boundaryEdges;
    std::size_t vertexBytes = 0u;
    std::size_t indexBytes = 0u;
    HRESULT hr = prepareBatchConstants(
        target, batch, blendMode, nightVisionActive(), thermalVisionActive_, actorBatchSubmission_, constants, boundaryConstants, boundaryEdges, vertexBytes, indexBytes);
    if (FAILED(hr)) {
        return hr;
    }

    const std::uint32_t* uploadIndicesPtr = batch.indices.data();
    if (shouldSortTransparentModelTriangles(batch, blendMode)) {
        hr = prepareSortedTransparentModelIndices(batch, uploadIndicesPtr);
        if (FAILED(hr)) {
            return hr;
        }
    }

    const bool useBoundaryFog = (target.boundaryFog != nullptr);
    ID3D11Buffer* activeVb = nullptr;
    ID3D11Buffer* activeIb = nullptr;
    if (useStaticCache) {
        hr = getOrCreateStaticGeometry(batch, activeVb, activeIb);
        if (FAILED(hr)) {
            return hr;
        }
    } else {
        hr = ensureDynamicBuffer(vertexBuffer_, vertexCapacityBytes_, vertexBytes,
                                 D3D11_BIND_VERTEX_BUFFER);
        if (FAILED(hr)) {
            return hr;
        }
        hr = ensureDynamicBuffer(indexBuffer_, indexCapacityBytes_, indexBytes,
                                 D3D11_BIND_INDEX_BUFFER);
        if (FAILED(hr)) {
            return hr;
        }
        hr = uploadDynamicBuffer(vertexBuffer_.get(), batch.vertices.data(), vertexBytes, true);
        if (FAILED(hr)) {
            return hr;
        }
        hr = uploadDynamicBuffer(indexBuffer_.get(), uploadIndicesPtr, indexBytes, true);
        if (FAILED(hr)) {
            return hr;
        }
        activeVb = vertexBuffer_.get();
        activeIb = indexBuffer_.get();
    }
    if (useBoundaryFog) {
        hr = ensureBoundaryEdgeBuffer(boundaryEdges.size());
        if (FAILED(hr)) {
            return hr;
        }
    }
    if (useBoundaryFog) {
        hr = uploadDynamicBuffer(boundaryEdgeBuffer_.get(), boundaryEdges.data(),
                                 boundaryEdges.size() * sizeof(BoundaryEdgeGpu));
        if (FAILED(hr)) {
            return hr;
        }
    }
    hr = uploadDynamicBuffer(constantBuffer_.get(), &constants, sizeof(constants));
    if (FAILED(hr)) {
        return hr;
    }
    if (useBoundaryFog) {
        hr = uploadDynamicBuffer(boundaryConstantBuffer_.get(), &boundaryConstants,
                                 sizeof(boundaryConstants));
        if (FAILED(hr)) {
            return hr;
        }
    }

    PipelineUnbindGuard unbindGuard{context_.get()};

    context_->SetPredication(nullptr, FALSE);
    clearComputeShaderUavs(context_.get(), featureLevel_);

    ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
    context_->PSSetShaderResources(0u, 3u, nullSrvs);

    ID3D11RenderTargetView* rtv = target.colorTarget;
    ID3D11DepthStencilView* dsv = (batch.state.depth == DepthMode::Disabled)
                                      ? nullptr
                                      : target.depthTarget;
    context_->OMSetRenderTargets(1u, &rtv, dsv);

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = target.viewport.x;
    vp.TopLeftY = target.viewport.y;
    vp.Width = target.viewport.width;
    vp.Height = target.viewport.height;
    vp.MinDepth = target.viewport.minDepth;
    vp.MaxDepth = target.viewport.maxDepth;
    context_->RSSetViewports(1u, &vp);

    const UINT stride = static_cast<UINT>(sizeof(SceneVertex));
    const UINT offset = 0u;
    ID3D11Buffer* vb = activeVb;
    context_->IASetInputLayout(inputLayout_.get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0u, 1u, &vb, &stride, &offset);
    context_->IASetIndexBuffer(activeIb, DXGI_FORMAT_R32_UINT, 0u);

    ID3D11VertexShader* activeVs = useBoundaryFog ? boundaryVertexShader_.get() : vertexShader_.get();
    ID3D11PixelShader* activePs = useBoundaryFog ? boundaryPixelShader_.get() : pixelShader_.get();
    ID3D11Buffer* cb = constantBuffer_.get();
    context_->VSSetShader(activeVs, nullptr, 0u);
    context_->VSSetConstantBuffers(0u, 1u, &cb);
    context_->HSSetShader(nullptr, nullptr, 0u);
    context_->DSSetShader(nullptr, nullptr, 0u);
    context_->GSSetShader(nullptr, nullptr, 0u);

    context_->RSSetState(
        rasterizerStates_[rasterizerIndex(batch.state.cull, batch.state.frontCounterClockwise)].get());

    ID3D11Buffer* psCbs[2] = {
        constantBuffer_.get(),
        useBoundaryFog ? boundaryConstantBuffer_.get() : nullptr,
    };
    ID3D11ShaderResourceView* psSrvs[3] = {
        textureSrv,
        useBoundaryFog ? boundaryEdgeSrv_.get() : nullptr,
        nullptr,
    };
    ID3D11SamplerState* sampler =
        samplers_[samplerIndex(batch.state.addressU, batch.state.addressV, batch.state.filter)].get();
    context_->PSSetShader(activePs, nullptr, 0u);
    context_->PSSetConstantBuffers(0u, 2u, psCbs);
    context_->PSSetShaderResources(0u, 3u, psSrvs);
    context_->PSSetSamplers(0u, 1u, &sampler);
    (void)bindModernGraphics(batch, false);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(batch.state.depth)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(batch.state.alpha, blendMode)].get(),
                              blendFactor, 0xFFFFFFFFu);

    context_->DrawIndexed(static_cast<UINT>(batch.indices.size()), 0u, 0u);
    return S_OK;
}

HRESULT D3D11Renderer::submitWaterBatch(const OffscreenPassTarget& target,
                                        const DrawBatch& batch,
                                        ID3D11ShaderResourceView* textureSrv,
                                        ID3D11ShaderResourceView* sceneDepthSrv,
                                        float fadeDepth) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !waterVertexShader_ || !waterPixelShader_ || !boundaryWaterPixelShader_ ||
        !constantBuffer_ || !boundaryConstantBuffer_ || !waterConstantBuffer_) {
        return E_UNEXPECTED;
    }
    if (!target.colorTarget || !target.depthTarget || !textureSrv || !sceneDepthSrv) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(fadeDepth) || !(fadeDepth > 0.f)) {
        return E_INVALIDARG;
    }
    const float invFadeDepth = 1.f / fadeDepth;
    const float maxNegH = fadeDepth * 3.0f;
    if (!std::isfinite(invFadeDepth) || !(invFadeDepth > 0.f) || !std::isfinite(maxNegH)) {
        return E_INVALIDARG;
    }
    try {
        validateViewport(target.viewport);
        validateDrawBatch(batch, true);
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }
    if (!isValidD3D11Viewport(target.viewport) ||
        target.viewport.minDepth != 0.f || target.viewport.maxDepth != 1.f) {
        return E_INVALIDARG;
    }
    if (batch.state.depth == DepthMode::Disabled) {
        return E_INVALIDARG;
    }
    if (!belongsToDevice(target.colorTarget, device_.get()) ||
        !belongsToDevice(target.depthTarget, device_.get()) ||
        !belongsToDevice(textureSrv, device_.get()) ||
        !belongsToDevice(sceneDepthSrv, device_.get())) {
        return E_INVALIDARG;
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    target.colorTarget->GetDesc(&rtvDesc);
    if (rtvDesc.ViewDimension == D3D11_RTV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    textureSrv->GetDesc(&srvDesc);
    if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    if (srvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
        return DXGI_ERROR_UNSUPPORTED;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC depthSrvDesc{};
    sceneDepthSrv->GetDesc(&depthSrvDesc);
    if (depthSrvDesc.ViewDimension == D3D11_SRV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    if (depthSrvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
        return DXGI_ERROR_UNSUPPORTED;
    }

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    target.depthTarget->GetDesc(&dsvDesc);
    if (dsvDesc.ViewDimension == D3D11_DSV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    const bool readOnlyDsv = (dsvDesc.Flags & D3D11_DSV_READ_ONLY_DEPTH) != 0u;
    if (batch.state.depth == DepthMode::ReadWrite && readOnlyDsv) {
        return E_INVALIDARG;
    }
    const bool allowOpaqueDepthWrite = (batch.state.depth == DepthMode::ReadWrite);

    ComRef<ID3D11Resource> depthSrvResource;
    sceneDepthSrv->GetResource(depthSrvResource.put());
    if (!depthSrvResource) {
        return E_INVALIDARG;
    }
    ComRef<ID3D11Texture2D> depthSrvTex;
    if (FAILED(depthSrvResource->QueryInterface(
            __uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(depthSrvTex.put()))) ||
        !depthSrvTex) {
        return DXGI_ERROR_UNSUPPORTED;
    }
    D3D11_TEXTURE2D_DESC depthSrvTexDesc{};
    depthSrvTex->GetDesc(&depthSrvTexDesc);
    if (depthSrvTexDesc.Width == 0u || depthSrvTexDesc.Height == 0u ||
        depthSrvTexDesc.SampleDesc.Count != 1u) {
        return DXGI_ERROR_UNSUPPORTED;
    }

    ComRef<ID3D11Resource> rtvResource;
    target.colorTarget->GetResource(rtvResource.put());
    if (!rtvResource) {
        return E_INVALIDARG;
    }

    ComRef<ID3D11Resource> srvResource;
    textureSrv->GetResource(srvResource.put());
    if (!srvResource) {
        return E_INVALIDARG;
    }

    ComRef<ID3D11Resource> dsvResource;
    target.depthTarget->GetResource(dsvResource.put());
    if (!dsvResource) {
        return E_INVALIDARG;
    }

    RenderTargetSurfaceShape rtvShape{};
    RenderTargetSurfaceShape dsvShape{};
    if (!extractRtvSurfaceShape(rtvResource.get(), rtvDesc, rtvShape) ||
        !extractDsvSurfaceShape(dsvResource.get(), dsvDesc, dsvShape) ||
        !rtvShape.matches(dsvShape)) {
        return E_INVALIDARG;
    }

    const bool rtvCanBindAsSrv = (rtvShape.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0u;
    const bool dsvCanBindAsSrv = (dsvShape.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0u;

    ComRef<IUnknown> srvIdentity;
    if (rtvOverlapsTexture2DSrv(
            rtvResource.get(), rtvDesc, srvResource.get(), srvDesc, srvIdentity, rtvCanBindAsSrv) ||
        dsvHazardsTexture2DSrv(
            dsvResource.get(), dsvDesc, srvResource.get(), srvDesc, srvIdentity, dsvCanBindAsSrv)) {
        return E_INVALIDARG;
    }

    const bool rtvCanAliasDepthSrv =
        rtvCanBindAsSrv && ((depthSrvTexDesc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0u);
    const bool dsvCanAliasDepthSrv =
        dsvCanBindAsSrv && ((depthSrvTexDesc.BindFlags & D3D11_BIND_DEPTH_STENCIL) != 0u);
    ComRef<IUnknown> depthSrvIdentity;
    if (rtvOverlapsTexture2DSrv(
            rtvResource.get(), rtvDesc, depthSrvResource.get(), depthSrvDesc,
            depthSrvIdentity, rtvCanAliasDepthSrv) ||
        dsvHazardsTexture2DSrv(
            dsvResource.get(), dsvDesc, depthSrvResource.get(), depthSrvDesc,
            depthSrvIdentity, dsvCanAliasDepthSrv)) {
        return E_INVALIDARG;
    }

    BatchConstants constants{};
    BoundaryFogConstants boundaryConstants{};
    std::vector<BoundaryEdgeGpu> boundaryEdges;
    std::size_t vertexBytes = 0u;
    std::size_t indexBytes = 0u;
    HRESULT hr = prepareBatchConstants(
        target, batch, BlendMode::Standard, nightVisionActive(), thermalVisionActive_, false, constants, boundaryConstants, boundaryEdges, vertexBytes, indexBytes);
    if (FAILED(hr)) {
        return hr;
    }

    const bool useBoundaryFog = (target.boundaryFog != nullptr);
    hr = ensureDynamicBuffer(vertexBuffer_, vertexCapacityBytes_, vertexBytes,
                             D3D11_BIND_VERTEX_BUFFER);
    if (FAILED(hr)) {
        return hr;
    }
    hr = ensureDynamicBuffer(indexBuffer_, indexCapacityBytes_, indexBytes,
                             D3D11_BIND_INDEX_BUFFER);
    if (FAILED(hr)) {
        return hr;
    }
    if (useBoundaryFog) {
        hr = ensureBoundaryEdgeBuffer(boundaryEdges.size());
        if (FAILED(hr)) {
            return hr;
        }
    }
    hr = uploadDynamicBuffer(vertexBuffer_.get(), batch.vertices.data(), vertexBytes, true);
    if (FAILED(hr)) {
        return hr;
    }
    hr = uploadDynamicBuffer(indexBuffer_.get(), batch.indices.data(), indexBytes, true);
    if (FAILED(hr)) {
        return hr;
    }
    if (useBoundaryFog) {
        hr = uploadDynamicBuffer(boundaryEdgeBuffer_.get(), boundaryEdges.data(),
                                 boundaryEdges.size() * sizeof(BoundaryEdgeGpu));
        if (FAILED(hr)) {
            return hr;
        }
    }
    hr = uploadDynamicBuffer(constantBuffer_.get(), &constants, sizeof(constants));
    if (FAILED(hr)) {
        return hr;
    }
    if (useBoundaryFog) {
        hr = uploadDynamicBuffer(boundaryConstantBuffer_.get(), &boundaryConstants,
                                 sizeof(boundaryConstants));
        if (FAILED(hr)) {
            return hr;
        }
    }

    const WaterCameraDepthParams camDepth = extractWaterCameraDepthParams(batch.viewProjection);
    const int texMaxX = static_cast<int>(depthSrvTexDesc.Width) - 1;
    const int texMaxY = static_cast<int>(depthSrvTexDesc.Height) - 1;
    const int vpMinX = std::clamp(
        static_cast<int>(std::floor(target.viewport.x)), 0, texMaxX);
    const int vpMinY = std::clamp(
        static_cast<int>(std::floor(target.viewport.y)), 0, texMaxY);
    const int vpMaxX = std::clamp(
        static_cast<int>(std::ceil(target.viewport.x + target.viewport.width)) - 1,
        vpMinX, texMaxX);
    const int vpMaxY = std::clamp(
        static_cast<int>(std::ceil(target.viewport.y + target.viewport.height)) - 1,
        vpMinY, texMaxY);

    WaterShorelineConstants waterConstants{};
    waterConstants.depthParams = {
        camDepth.valid ? camDepth.negZTrans : 0.f,
        camDepth.valid ? camDepth.qMinusOne : 0.f,
        invFadeDepth,
        camDepth.eyeY,
    };
    waterConstants.viewportBounds = {
        static_cast<float>(vpMinX),
        static_cast<float>(vpMinY),
        static_cast<float>(vpMaxX),
        static_cast<float>(vpMaxY),
    };
    waterConstants.shoreParams = {
        fadeDepth,
        0.15f,
        maxNegH,
        0.05f,
    };
    waterConstants.flags = {
        camDepth.valid ? 1u : 0u,
        (camDepth.valid && camDepth.hasEyeY) ? 1u : 0u,
        0u,
        (batch.state.alpha == AlphaMode::Opaque) ? 1u : 0u,
    };

    ComRef<ID3D11RasterizerState> waterRasterizerState;
    hr = createWaterRasterizerState(
        device_.get(), batch.state.cull, batch.state.frontCounterClockwise, waterRasterizerState);
    if (FAILED(hr) || !waterRasterizerState) {
        return FAILED(hr) ? hr : E_FAIL;
    }
    ComRef<ID3D11DepthStencilState> waterDepthReadOnlyState;
    hr = createWaterDepthStencilState(device_.get(), false, waterDepthReadOnlyState);
    if (FAILED(hr) || !waterDepthReadOnlyState) {
        return FAILED(hr) ? hr : E_FAIL;
    }
    ComRef<ID3D11DepthStencilState> waterDepthReadWriteState;
    if (allowOpaqueDepthWrite) {
        hr = createWaterDepthStencilState(device_.get(), true, waterDepthReadWriteState);
        if (FAILED(hr) || !waterDepthReadWriteState) {
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    PipelineUnbindGuard unbindGuard{context_.get()};
    struct WaterStateRestoreGuard {
        ID3D11DeviceContext* context = nullptr;
        ID3D11RasterizerState* rasterizerState = nullptr;
        ID3D11DepthStencilState* depthState = nullptr;

        ~WaterStateRestoreGuard() noexcept {
            if (context) {
                context->RSSetState(rasterizerState);
                context->OMSetDepthStencilState(depthState, 0u);
            }
        }
    } stateRestoreGuard{
        context_.get(),
        rasterizerStates_[rasterizerIndex(batch.state.cull, batch.state.frontCounterClockwise)].get(),
        depthStates_[depthIndex(batch.state.depth)].get(),
    };

    context_->SetPredication(nullptr, FALSE);
    clearComputeShaderUavs(context_.get(), featureLevel_);

    ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
    context_->PSSetShaderResources(0u, 3u, nullSrvs);

    ID3D11RenderTargetView* rtv = target.colorTarget;
    ID3D11DepthStencilView* dsv = target.depthTarget;
    context_->OMSetRenderTargets(1u, &rtv, dsv);

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = target.viewport.x;
    vp.TopLeftY = target.viewport.y;
    vp.Width = target.viewport.width;
    vp.Height = target.viewport.height;
    vp.MinDepth = target.viewport.minDepth;
    vp.MaxDepth = target.viewport.maxDepth;
    context_->RSSetViewports(1u, &vp);

    const UINT stride = static_cast<UINT>(sizeof(SceneVertex));
    const UINT offset = 0u;
    ID3D11Buffer* vb = vertexBuffer_.get();
    context_->IASetInputLayout(inputLayout_.get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0u, 1u, &vb, &stride, &offset);
    context_->IASetIndexBuffer(indexBuffer_.get(), DXGI_FORMAT_R32_UINT, 0u);

    ID3D11Buffer* cb = constantBuffer_.get();
    context_->VSSetShader(waterVertexShader_.get(), nullptr, 0u);
    context_->VSSetConstantBuffers(0u, 1u, &cb);
    context_->HSSetShader(nullptr, nullptr, 0u);
    context_->DSSetShader(nullptr, nullptr, 0u);
    context_->GSSetShader(nullptr, nullptr, 0u);

    context_->RSSetState(waterRasterizerState.get());

    ID3D11PixelShader* activePs = useBoundaryFog
                                      ? boundaryWaterPixelShader_.get()
                                      : waterPixelShader_.get();
    ID3D11Buffer* psCbs[4] = {
        constantBuffer_.get(),
        useBoundaryFog ? boundaryConstantBuffer_.get() : nullptr,
        nullptr,
        waterConstantBuffer_.get(),
    };
    ID3D11ShaderResourceView* psSrvs[3] = {
        textureSrv,
        useBoundaryFog ? boundaryEdgeSrv_.get() : nullptr,
        sceneDepthSrv,
    };
    ID3D11SamplerState* sampler =
        samplers_[samplerIndex(batch.state.addressU, batch.state.addressV, batch.state.filter)].get();
    context_->PSSetShader(activePs, nullptr, 0u);
    context_->PSSetConstantBuffers(0u, 4u, psCbs);
    context_->PSSetShaderResources(0u, 3u, psSrvs);
    context_->PSSetSamplers(0u, 1u, &sampler);
    (void)bindModernGraphics(batch, true);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    const UINT indexCount = static_cast<UINT>(batch.indices.size());

    if (allowOpaqueDepthWrite) {
        // 1. Opaque water interior only (alpha >= 0.999): writes depth and opaque water color.
        waterConstants.flags[2] = 1u;
        hr = uploadDynamicBuffer(waterConstantBuffer_.get(), &waterConstants, sizeof(waterConstants));
        if (FAILED(hr)) {
            return hr;
        }
        context_->OMSetDepthStencilState(waterDepthReadWriteState.get(), 0u);
        context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::Opaque)].get(),
                                  blendFactor, 0xFFFFFFFFu);
        context_->DrawIndexed(indexCount, 0u, 0u);

        // 2. Partial-alpha shoreline fringe (1e-4 < alpha < 0.999): alpha-blended with NO depth writes.
        waterConstants.flags[2] = 2u;
        hr = uploadDynamicBuffer(waterConstantBuffer_.get(), &waterConstants, sizeof(waterConstants));
        if (FAILED(hr)) {
            return hr;
        }
        context_->OMSetDepthStencilState(waterDepthReadOnlyState.get(), 0u);
        context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::AlphaBlend)].get(),
                                  blendFactor, 0xFFFFFFFFu);
        context_->DrawIndexed(indexCount, 0u, 0u);
    } else {
        waterConstants.flags[2] = 0u;
        hr = uploadDynamicBuffer(waterConstantBuffer_.get(), &waterConstants, sizeof(waterConstants));
        if (FAILED(hr)) {
            return hr;
        }
        context_->OMSetDepthStencilState(waterDepthReadOnlyState.get(), 0u);
        context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::AlphaBlend)].get(),
                                  blendFactor, 0xFFFFFFFFu);
        context_->DrawIndexed(indexCount, 0u, 0u);
    }

    return S_OK;
}

HRESULT D3D11Renderer::drawBoundarySky(const OffscreenPassTarget& target,
                                       const std::array<float, 3>& zenith,
                                       float horizonY) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !skyVertexShader_ || !skyPixelShader_ || !skyConstantBuffer_) {
        return E_UNEXPECTED;
    }
    if (!target.colorTarget || !target.boundaryFog) {
        return E_INVALIDARG;
    }
    if (!isNormalizedRgb(zenith)) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(horizonY)) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(target.cameraXZ.x) || !std::isfinite(target.cameraXZ.y)) {
        return E_INVALIDARG;
    }
    try {
        validateViewport(target.viewport);
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }
    if (!isValidD3D11Viewport(target.viewport)) {
        return E_INVALIDARG;
    }
    if (!belongsToDevice(target.colorTarget, device_.get())) {
        return E_INVALIDARG;
    }
    if (target.depthTarget && !belongsToDevice(target.depthTarget, device_.get())) {
        return E_INVALIDARG;
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    target.colorTarget->GetDesc(&rtvDesc);
    if (rtvDesc.ViewDimension == D3D11_RTV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    ComRef<ID3D11Resource> rtvResource;
    target.colorTarget->GetResource(rtvResource.put());
    if (!rtvResource) {
        return E_INVALIDARG;
    }

    if (target.boundaryFog->polygon().vertices().size() < 3u) {
        return E_INVALIDARG;
    }
    const float wallFadeWidth = target.boundaryFog->wallFadeWidth();
    if (!std::isfinite(wallFadeWidth) || !(wallFadeWidth > 0.f)) {
        return E_INVALIDARG;
    }

    if (!isValidBoundaryFogRangePolicy(target.boundaryFogRangePolicy)) {
        return E_INVALIDARG;
    }

    BoundaryViewFogResult viewFog{};
    try {
        viewFog = evaluateBoundaryViewFogForTarget(
            *target.boundaryFog, target.cameraXZ, target.boundaryFogRangePolicy);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }

    const bool requireFarAtLeastFogEnd =
        (target.boundaryFogRangePolicy == BoundaryFogRangePolicy::EnforceMandatoryClamp) ||
        (target.boundaryFog->viewConfig().farClipConstraint ==
         BoundaryFarClipConstraint::AtLeastFogEnd);
    if (!viewFog.fog.enabled ||
        !std::isfinite(viewFog.farClip) ||
        !(viewFog.farClip > 0.f) ||
        (requireFarAtLeastFogEnd && !(viewFog.farClip >= viewFog.fog.end)) ||
        !isNormalizedRgb(viewFog.fog.color) ||
        !std::isfinite(viewFog.blendFactor) ||
        viewFog.blendFactor < 0.f || viewFog.blendFactor > 1.f) {
        return E_INVALIDARG;
    }

    BoundarySkyConstants skyConstants{};
    skyConstants.fogColorBlend = {
        viewFog.fog.color[0],
        viewFog.fog.color[1],
        viewFog.fog.color[2],
        viewFog.blendFactor,
    };
    skyConstants.zenithColor = {
        zenith[0],
        zenith[1],
        zenith[2],
        horizonY,
    };
    if (thermalVisionActive_) {
        skyConstants.fogColorBlend[3] = -2.f;
    } else if (nightVisionActive()) {
        skyConstants.fogColorBlend[3] = -1.f;
    }
    const HRESULT hr = uploadDynamicBuffer(skyConstantBuffer_.get(), &skyConstants, sizeof(skyConstants));
    if (FAILED(hr)) {
        return hr;
    }

    PipelineUnbindGuard unbindGuard{context_.get()};

    context_->SetPredication(nullptr, FALSE);
    clearComputeShaderUavs(context_.get(), featureLevel_);

    ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
    context_->PSSetShaderResources(0u, 3u, nullSrvs);

    ID3D11RenderTargetView* rtv = target.colorTarget;
    context_->OMSetRenderTargets(1u, &rtv, nullptr);

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = target.viewport.x;
    vp.TopLeftY = target.viewport.y;
    vp.Width = target.viewport.width;
    vp.Height = target.viewport.height;
    vp.MinDepth = target.viewport.minDepth;
    vp.MaxDepth = target.viewport.maxDepth;
    context_->RSSetViewports(1u, &vp);

    ID3D11Buffer* nullVb = nullptr;
    const UINT zeroStride = 0u;
    const UINT zeroOffset = 0u;
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0u, 1u, &nullVb, &zeroStride, &zeroOffset);
    context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0u);

    ID3D11Buffer* nullCb = nullptr;
    context_->VSSetShader(skyVertexShader_.get(), nullptr, 0u);
    context_->VSSetConstantBuffers(0u, 1u, &nullCb);
    context_->HSSetShader(nullptr, nullptr, 0u);
    context_->DSSetShader(nullptr, nullptr, 0u);
    context_->GSSetShader(nullptr, nullptr, 0u);

    context_->RSSetState(rasterizerStates_[rasterizerIndex(CullMode::None, false)].get());

    ID3D11SamplerState* nullSampler = nullptr;
    ID3D11Buffer* psCbs[4] = {nullptr, nullptr, skyConstantBuffer_.get(), nullptr};
    context_->PSSetShader(skyPixelShader_.get(), nullptr, 0u);
    context_->PSSetSamplers(0u, 1u, &nullSampler);
    context_->PSSetConstantBuffers(0u, 4u, psCbs);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(DepthMode::Disabled)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::Opaque)].get(),
                              blendFactor, 0xFFFFFFFFu);

    context_->Draw(3u, 0u);
    return S_OK;
}

HRESULT D3D11Renderer::drawBoundarySky(const OffscreenPassTarget& target,
                                       const std::array<float, 3>& zenith,
                                       float pitchRadians,
                                       float verticalFovRadians) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !skyVertexShader_ || !skyPixelShader_ || !skyConstantBuffer_) {
        return E_UNEXPECTED;
    }
    if (!std::isfinite(pitchRadians) || !std::isfinite(verticalFovRadians)) {
        return E_INVALIDARG;
    }

    const double pitch = static_cast<double>(pitchRadians);
    const double verticalFov = static_cast<double>(verticalFovRadians);
    if (!(std::abs(pitch) < kHalfPi) || !(verticalFov > 0.0 && verticalFov < kPi)) {
        return E_INVALIDARG;
    }

    const double tanPitch = std::tan(pitch);
    const double tanHalfFov = std::tan(0.5 * verticalFov);
    if (!std::isfinite(tanPitch) || !std::isfinite(tanHalfFov) || !(tanHalfFov > 0.0)) {
        return E_INVALIDARG;
    }

    const double normalizedOffset = tanPitch / tanHalfFov;
    const double horizonYD = 0.5 + 0.5 * normalizedOffset;
    if (!std::isfinite(normalizedOffset) || !std::isfinite(horizonYD) ||
        std::abs(horizonYD) > static_cast<double>(std::numeric_limits<float>::max())) {
        return E_INVALIDARG;
    }

    const float horizonY = static_cast<float>(horizonYD);
    if (!std::isfinite(horizonY)) {
        return E_INVALIDARG;
    }

    return drawBoundarySky(target, zenith, horizonY);
}

HRESULT D3D11Renderer::drawBoundarySkybox(const OffscreenPassTarget& target,
                                          const BoundarySkyboxParams& params) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !skyVertexShader_ || !skyPixelShader_ || !skyConstantBuffer_ ||
        !skyboxVertexShader_ || !skyboxPixelShader_ || !skyboxInputLayout_ ||
        !skyboxConstantBuffer_) {
        return E_UNEXPECTED;
    }
    if (!target.colorTarget || !target.boundaryFog) {
        return E_INVALIDARG;
    }
    if (!isNormalizedRgb(params.fallbackZenith)) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(target.cameraXZ.x) || !std::isfinite(target.cameraXZ.y)) {
        return E_INVALIDARG;
    }
    if (!pp::isValidSkyUvBounds(params.uvBounds)) {
        return E_INVALIDARG;
    }
    if (!std::isfinite(params.horizonFadeSin) ||
        params.horizonFadeSin < 0.f || params.horizonFadeSin > 1.f) {
        return E_INVALIDARG;
    }
    try {
        validateViewport(target.viewport);
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }
    if (!isValidD3D11Viewport(target.viewport)) {
        return E_INVALIDARG;
    }
    if (!belongsToDevice(target.colorTarget, device_.get())) {
        return E_INVALIDARG;
    }
    if (target.depthTarget && !belongsToDevice(target.depthTarget, device_.get())) {
        return E_INVALIDARG;
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    target.colorTarget->GetDesc(&rtvDesc);
    if (rtvDesc.ViewDimension == D3D11_RTV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    ComRef<ID3D11Resource> rtvResource;
    target.colorTarget->GetResource(rtvResource.put());
    if (!rtvResource) {
        return E_INVALIDARG;
    }

    std::size_t nonNullFaceCount = 0u;
    for (ID3D11ShaderResourceView* srv : params.faceSrvs) {
        if (srv) {
            ++nonNullFaceCount;
        }
    }
    bool rtvBindFlagChecked = false;
    bool rtvCanBindAsSrv = true;
    ComRef<IUnknown> rtvIdentity;
    for (std::size_t i = 0u; i < pp::kSkyFaceCount; ++i) {
        ID3D11ShaderResourceView* srv = params.faceSrvs[i];
        if (!srv) {
            continue;
        }
        if (!belongsToDevice(srv, device_.get())) {
            return E_INVALIDARG;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srv->GetDesc(&srvDesc);
        if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_UNKNOWN) {
            return E_INVALIDARG;
        }
        if (srvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
            return DXGI_ERROR_UNSUPPORTED;
        }
        ComRef<ID3D11Resource> srvResource;
        srv->GetResource(srvResource.put());
        if (!srvResource) {
            return E_INVALIDARG;
        }
        if (rtvDescOverlapsTexture2DSrv(rtvDesc, srvDesc)) {
            if (srvResource.get() == rtvResource.get()) {
                return E_INVALIDARG;
            }
            if (!rtvBindFlagChecked && nonNullFaceCount >= 2u) {
                rtvBindFlagChecked = true;
                RenderTargetSurfaceShape rtvShape{};
                if (extractRtvSurfaceShape(rtvResource.get(), rtvDesc, rtvShape)) {
                    rtvCanBindAsSrv = (rtvShape.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0u;
                }
            }
            if (sameComObjectWithCachedIdentity(
                    srvResource.get(), rtvResource.get(), rtvIdentity, rtvCanBindAsSrv)) {
                return E_INVALIDARG;
            }
        }
    }

    if (target.boundaryFog->polygon().vertices().size() < 3u) {
        return E_INVALIDARG;
    }
    const float wallFadeWidth = target.boundaryFog->wallFadeWidth();
    if (!std::isfinite(wallFadeWidth) || !(wallFadeWidth > 0.f)) {
        return E_INVALIDARG;
    }
    if (!isValidBoundaryFogRangePolicy(target.boundaryFogRangePolicy)) {
        return E_INVALIDARG;
    }

    Matrix skyViewProjection{};
    if (!buildSkyboxViewProjection(
            params.cameraBasis, params.verticalFovRadians, params.aspectRatio, skyViewProjection)) {
        return E_INVALIDARG;
    }

    float fallbackHorizonY = 0.5f;
    if (!computeFallbackSkyHorizonY(params.cameraBasis, params.verticalFovRadians, fallbackHorizonY)) {
        return E_INVALIDARG;
    }

    BoundaryViewFogResult viewFog{};
    try {
        viewFog = evaluateBoundaryViewFogForTarget(
            *target.boundaryFog, target.cameraXZ, target.boundaryFogRangePolicy);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }

    const bool requireFarAtLeastFogEnd =
        (target.boundaryFogRangePolicy == BoundaryFogRangePolicy::EnforceMandatoryClamp) ||
        (target.boundaryFog->viewConfig().farClipConstraint ==
         BoundaryFarClipConstraint::AtLeastFogEnd);
    if (!viewFog.fog.enabled ||
        !std::isfinite(viewFog.farClip) ||
        !(viewFog.farClip > 0.f) ||
        (requireFarAtLeastFogEnd && !(viewFog.farClip >= viewFog.fog.end)) ||
        !isNormalizedRgb(viewFog.fog.color) ||
        !std::isfinite(viewFog.blendFactor) ||
        viewFog.blendFactor < 0.f || viewFog.blendFactor > 1.f) {
        return E_INVALIDARG;
    }

    std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> activeFaceSrvs{};
    std::size_t activeFaceCount = 0u;
    std::uint8_t activeFaceMask = 0u;
    for (std::size_t drawIdx = 0u; drawIdx < pp::kSkyFaceCount; ++drawIdx) {
        const std::size_t loadIdx = pp::skyFaceIndex(pp::kStockSkyDrawOrder[drawIdx]);
        ID3D11ShaderResourceView* faceSrv = params.faceSrvs[loadIdx];
        if (!faceSrv) {
            continue;
        }
        activeFaceMask =
            static_cast<std::uint8_t>(activeFaceMask | (1u << static_cast<unsigned>(loadIdx)));
        activeFaceSrvs[activeFaceCount] = faceSrv;
        ++activeFaceCount;
    }

    const std::size_t vertexBytes = activeFaceCount * 4u * sizeof(SceneVertex);
    const std::size_t indexBytes = activeFaceCount * 6u * sizeof(std::uint32_t);
    const bool skyboxGeometryCacheHit =
        (activeFaceCount > 0u) &&
        skyboxGeometryCache_.valid &&
        skyboxVertexBuffer_ &&
        skyboxIndexBuffer_ &&
        skyboxVertexCapacityBytes_ >= vertexBytes &&
        skyboxIndexCapacityBytes_ >= indexBytes &&
        skyboxGeometryCache_.activeFaceMask == activeFaceMask &&
        skyboxGeometryCache_.uvBounds.minUv == params.uvBounds.minUv &&
        skyboxGeometryCache_.uvBounds.maxUv == params.uvBounds.maxUv;

    std::array<SceneVertex, pp::kSkyFaceCount * 4u> skyVertices{};
    std::array<std::uint32_t, pp::kSkyFaceCount * 6u> skyIndices{};
    if (activeFaceCount > 0u && !skyboxGeometryCacheHit) {
        const std::optional<std::array<pp::SkyFaceQuad, pp::kSkyFaceCount>> skyQuads =
            pp::buildFiveFaceSkybox(1.f, pp::SkyVec3{0.f, 0.f, 0.f}, params.uvBounds, true);
        if (!skyQuads.has_value()) {
            return E_INVALIDARG;
        }

        std::size_t builtFaceCount = 0u;
        for (std::size_t drawIdx = 0u; drawIdx < pp::kSkyFaceCount; ++drawIdx) {
            const pp::SkyFaceQuad& quad = (*skyQuads)[drawIdx];
            const std::size_t loadIdx = pp::skyFaceIndex(quad.face);
            if (!params.faceSrvs[loadIdx]) {
                continue;
            }
            const std::uint32_t baseVertex = static_cast<std::uint32_t>(builtFaceCount * 4u);
            for (std::size_t v = 0u; v < 4u; ++v) {
                const pp::SkyQuadVertex& sv = quad.vertices[v];
                SceneVertex dst{};
                dst.position = Point{sv.position.x, sv.position.y, sv.position.z};
                dst.u = sv.u;
                dst.v = sv.v;
                dst.color = {255u, 255u, 255u};
                dst.alpha = 255u;
                skyVertices[builtFaceCount * 4u + v] = dst;
            }
            for (std::size_t k = 0u; k < 6u; ++k) {
                skyIndices[builtFaceCount * 6u + k] = baseVertex + quad.indices[k];
            }
            ++builtFaceCount;
        }
    }

    BoundarySkyConstants skyConstants{};
    skyConstants.fogColorBlend = {
        viewFog.fog.color[0],
        viewFog.fog.color[1],
        viewFog.fog.color[2],
        viewFog.blendFactor,
    };
    skyConstants.zenithColor = {
        params.fallbackZenith[0],
        params.fallbackZenith[1],
        params.fallbackZenith[2],
        fallbackHorizonY,
    };
    if (thermalVisionActive_) {
        skyConstants.fogColorBlend[3] = -2.f;
    } else if (nightVisionActive()) {
        skyConstants.fogColorBlend[3] = -1.f;
    }
    HRESULT hr = uploadDynamicBuffer(skyConstantBuffer_.get(), &skyConstants, sizeof(skyConstants));
    if (FAILED(hr)) {
        return hr;
    }

    if (activeFaceCount > 0u) {
        if (!skyboxGeometryCacheHit) {
            // Invalidate before any buffer replacement or write attempt so partial
            // failures cannot leave a stale cache entry pointing at modified buffers.
            skyboxGeometryCache_ = SkyboxGeometryCacheKey{};

            hr = ensureDynamicBuffer(skyboxVertexBuffer_, skyboxVertexCapacityBytes_, vertexBytes,
                                     D3D11_BIND_VERTEX_BUFFER);
            if (FAILED(hr)) {
                return hr;
            }
            hr = ensureDynamicBuffer(skyboxIndexBuffer_, skyboxIndexCapacityBytes_, indexBytes,
                                     D3D11_BIND_INDEX_BUFFER);
            if (FAILED(hr)) {
                return hr;
            }
            hr = uploadDynamicBuffer(
                skyboxVertexBuffer_.get(), skyVertices.data(), vertexBytes, true);
            if (FAILED(hr)) {
                return hr;
            }
            hr = uploadDynamicBuffer(
                skyboxIndexBuffer_.get(), skyIndices.data(), indexBytes, true);
            if (FAILED(hr)) {
                return hr;
            }

            skyboxGeometryCache_.uvBounds = params.uvBounds;
            skyboxGeometryCache_.activeFaceMask = activeFaceMask;
            skyboxGeometryCache_.valid = true;
        }

        BoundarySkyboxConstants skyboxConstants{};
        skyboxConstants.viewProjection = skyViewProjection;
        skyboxConstants.horizonParams = {params.horizonFadeSin, 0.f, 0.f, 0.f};
        hr = uploadDynamicBuffer(
            skyboxConstantBuffer_.get(), &skyboxConstants, sizeof(skyboxConstants));
        if (FAILED(hr)) {
            return hr;
        }
    }

    PipelineUnbindGuard unbindGuard{context_.get()};

    context_->SetPredication(nullptr, FALSE);
    clearComputeShaderUavs(context_.get(), featureLevel_);

    ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
    context_->PSSetShaderResources(0u, 3u, nullSrvs);

    ID3D11RenderTargetView* rtv = target.colorTarget;
    context_->OMSetRenderTargets(1u, &rtv, nullptr);

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = target.viewport.x;
    vp.TopLeftY = target.viewport.y;
    vp.Width = target.viewport.width;
    vp.Height = target.viewport.height;
    vp.MinDepth = target.viewport.minDepth;
    vp.MaxDepth = target.viewport.maxDepth;
    context_->RSSetViewports(1u, &vp);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(DepthMode::Disabled)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::Opaque)].get(),
                              blendFactor, 0xFFFFFFFFu);

    // 1. Base fallback sky pass: preserves exact gradient fallback for missing faces and
    //    fills the open -Y bottom hemisphere with solid boundary fog without touching depth.
    ID3D11Buffer* nullVb = nullptr;
    const UINT zeroStride = 0u;
    const UINT zeroOffset = 0u;
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0u, 1u, &nullVb, &zeroStride, &zeroOffset);
    context_->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0u);

    ID3D11Buffer* nullVsCbs[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    context_->VSSetShader(skyVertexShader_.get(), nullptr, 0u);
    context_->VSSetConstantBuffers(0u, 5u, nullVsCbs);
    context_->HSSetShader(nullptr, nullptr, 0u);
    context_->DSSetShader(nullptr, nullptr, 0u);
    context_->GSSetShader(nullptr, nullptr, 0u);

    context_->RSSetState(rasterizerStates_[rasterizerIndex(CullMode::None, false)].get());

    ID3D11SamplerState* nullSampler = nullptr;
    ID3D11Buffer* basePsCbs[5] = {nullptr, nullptr, skyConstantBuffer_.get(), nullptr, nullptr};
    context_->PSSetShader(skyPixelShader_.get(), nullptr, 0u);
    context_->PSSetSamplers(0u, 1u, &nullSampler);
    context_->PSSetConstantBuffers(0u, 5u, basePsCbs);

    context_->Draw(3u, 0u);

    // 2. Five-face textured skybox quads in pp::kStockSkyDrawOrder (Top, Front, Right, Back, Left).
    if (activeFaceCount > 0u) {
        const UINT stride = static_cast<UINT>(sizeof(SceneVertex));
        const UINT offset = 0u;
        ID3D11Buffer* vb = skyboxVertexBuffer_.get();
        context_->IASetInputLayout(skyboxInputLayout_.get());
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetVertexBuffers(0u, 1u, &vb, &stride, &offset);
        context_->IASetIndexBuffer(skyboxIndexBuffer_.get(), DXGI_FORMAT_R32_UINT, 0u);

        ID3D11Buffer* skyboxVsCbs[5] = {
            nullptr, nullptr, nullptr, nullptr, skyboxConstantBuffer_.get(),
        };
        context_->VSSetShader(skyboxVertexShader_.get(), nullptr, 0u);
        context_->VSSetConstantBuffers(0u, 5u, skyboxVsCbs);

        context_->RSSetState(rasterizerStates_[rasterizerIndex(CullMode::Back, false)].get());

        ID3D11Buffer* skyboxPsCbs[5] = {
            nullptr, nullptr, skyConstantBuffer_.get(), nullptr, skyboxConstantBuffer_.get(),
        };
        ID3D11SamplerState* clampLinearSampler =
            samplers_[samplerIndex(AddressMode::Clamp, AddressMode::Clamp, FilterMode::Linear)].get();
        context_->PSSetShader(skyboxPixelShader_.get(), nullptr, 0u);
        context_->PSSetConstantBuffers(0u, 5u, skyboxPsCbs);
        context_->PSSetSamplers(0u, 1u, &clampLinearSampler);

        for (std::size_t f = 0u; f < activeFaceCount; ++f) {
            ID3D11ShaderResourceView* faceSrvs[3] = {activeFaceSrvs[f], nullptr, nullptr};
            context_->PSSetShaderResources(0u, 3u, faceSrvs);
            context_->DrawIndexed(6u, static_cast<UINT>(f * 6u), 0);
        }
    }

    return S_OK;
}

HRESULT ProductionD3D11Submitter::initialize(ID3D11Device* device,
                                             ID3D11DeviceContext* immediateContext) noexcept {
    lastError_.clear();
    return renderer_.initialize(device, immediateContext);
}

void ProductionD3D11Submitter::reset() noexcept {
    lastError_.clear();
    renderer_.reset();
}

const std::string& ProductionD3D11Submitter::lastError() const noexcept {
    return !lastError_.empty() ? lastError_ : renderer_.lastError();
}

void ProductionD3D11Submitter::setError(const char* message) noexcept {
    try {
        lastError_ = message ? message : "";
    } catch (...) {
        lastError_.clear();
    }
}

HRESULT ProductionD3D11Submitter::validateProductionTarget(
    const OffscreenPassTarget& target,
    bool requireBoundaryFog,
    bool legacyBatchFogEnabled) noexcept {
    if (!isValidBoundaryFogRangePolicy(target.boundaryFogRangePolicy)) {
        setError("production submission rejected invalid boundary fog range policy");
        return E_INVALIDARG;
    }
    if (!target.boundaryFog) {
        if (requireBoundaryFog) {
            setError("production boundary sky submission requires a boundary fog policy");
            return E_INVALIDARG;
        }
        if (legacyBatchFogEnabled) {
            setError("production submission requires a boundary fog policy when fog is enabled");
            return E_INVALIDARG;
        }
        return S_OK;
    }

    if (target.boundaryFogRangePolicy != BoundaryFogRangePolicy::EnforceMandatoryClamp) {
        setError("production submission requires EnforceMandatoryClamp boundary fog range policy");
        return E_INVALIDARG;
    }
    const BoundaryFogPolicy& policy = *target.boundaryFog;
    const BoundaryViewFogConfig& cfg = policy.viewConfig();
    if (cfg.farClipConstraint != BoundaryFarClipConstraint::AtLeastFogEnd) {
        setError("production submission rejected non-production boundary farClipConstraint");
        return E_INVALIDARG;
    }
    if (!isProductionBoundaryFogRange(cfg.original) ||
        !isProductionBoundaryFogRange(cfg.custom)) {
        setError("production submission rejected boundary fog range with fogEnd > farClip or invalid bounds");
        return E_INVALIDARG;
    }
    if (!std::isfinite(target.cameraXZ.x) || !std::isfinite(target.cameraXZ.y)) {
        setError("production submission rejected non-finite cameraXZ");
        return E_INVALIDARG;
    }

    BoundaryViewFogResult viewFog{};
    try {
        viewFog = evaluateBoundaryViewFogForTarget(
            policy, target.cameraXZ, BoundaryFogRangePolicy::EnforceMandatoryClamp);
    } catch (const std::bad_alloc&) {
        setError("out of memory while evaluating production boundary view fog");
        return E_OUTOFMEMORY;
    } catch (const std::exception&) {
        setError("production submission failed to evaluate boundary view fog");
        return E_INVALIDARG;
    }

    if (!viewFog.fog.enabled ||
        !std::isfinite(viewFog.farClip) ||
        !(viewFog.farClip > 0.f) ||
        !isValidFogRangePair(viewFog.fog.start, viewFog.fog.end) ||
        !(viewFog.farClip >= viewFog.fog.end)) {
        setError("production submission rejected evaluated view fog with fogEnd > farClip or invalid range");
        return E_INVALIDARG;
    }

    return S_OK;
}

HRESULT ProductionD3D11Submitter::submitBatch(const OffscreenPassTarget& target,
                                              const DrawBatch& batch,
                                              ID3D11ShaderResourceView* textureSrv,
                                              BlendMode blendMode) noexcept {
    lastError_.clear();
    if (!renderer_.isInitialized()) {
        return E_UNEXPECTED;
    }
    const HRESULT checkHr = validateProductionTarget(target, false, batch.fog.enabled);
    if (FAILED(checkHr)) {
        return checkHr;
    }
    if (!isValidBlendMode(blendMode)) {
        setError("production submission rejected invalid blend mode");
        return E_INVALIDARG;
    }
    if (blendMode == BlendMode::Additive && !isBlendedAlphaMode(batch.state.alpha)) {
        setError("production submission rejected additive blend mode for non-blended alpha state");
        return E_INVALIDARG;
    }
    return renderer_.submitBatch(target, batch, textureSrv, blendMode);
}

HRESULT ProductionD3D11Submitter::submitWaterBatch(const OffscreenPassTarget& target,
                                                   const DrawBatch& batch,
                                                   ID3D11ShaderResourceView* textureSrv,
                                                   ID3D11ShaderResourceView* sceneDepthSrv,
                                                   float fadeDepth) noexcept {
    lastError_.clear();
    if (!renderer_.isInitialized()) {
        return E_UNEXPECTED;
    }
    const HRESULT checkHr = validateProductionTarget(target, false, batch.fog.enabled);
    if (FAILED(checkHr)) {
        return checkHr;
    }
    return renderer_.submitWaterBatch(target, batch, textureSrv, sceneDepthSrv, fadeDepth);
}

HRESULT ProductionD3D11Submitter::drawBoundarySky(const OffscreenPassTarget& target,
                                                  const std::array<float, 3>& zenith,
                                                  float horizonY) noexcept {
    lastError_.clear();
    if (!renderer_.isInitialized()) {
        return E_UNEXPECTED;
    }
    const HRESULT checkHr = validateProductionTarget(target, true, false);
    if (FAILED(checkHr)) {
        return checkHr;
    }
    return renderer_.drawBoundarySky(target, zenith, horizonY);
}

HRESULT ProductionD3D11Submitter::drawBoundarySky(const OffscreenPassTarget& target,
                                                  const std::array<float, 3>& zenith,
                                                  float pitchRadians,
                                                  float verticalFovRadians) noexcept {
    lastError_.clear();
    if (!renderer_.isInitialized()) {
        return E_UNEXPECTED;
    }
    const HRESULT checkHr = validateProductionTarget(target, true, false);
    if (FAILED(checkHr)) {
        return checkHr;
    }
    return renderer_.drawBoundarySky(target, zenith, pitchRadians, verticalFovRadians);
}

HRESULT ProductionD3D11Submitter::drawBoundarySkybox(const OffscreenPassTarget& target,
                                                     const BoundarySkyboxParams& params) noexcept {
    lastError_.clear();
    if (!renderer_.isInitialized()) {
        return E_UNEXPECTED;
    }
    const HRESULT checkHr = validateProductionTarget(target, true, false);
    if (FAILED(checkHr)) {
        return checkHr;
    }
    return renderer_.drawBoundarySkybox(target, params);
}

HRESULT createD3D11Device(ComRef<ID3D11Device>& outDevice,
                          ComRef<ID3D11DeviceContext>& outContext,
                          D3D_FEATURE_LEVEL& outFeatureLevel,
                          bool allowWarpFallback,
                          std::string* outError) noexcept {
    outDevice.reset();
    outContext.reset();
    outFeatureLevel = D3D_FEATURE_LEVEL_9_1;
    if (outError) {
        outError->clear();
    }

    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        levels,
        static_cast<UINT>(std::size(levels)),
        D3D11_SDK_VERSION,
        outDevice.put(),
        &outFeatureLevel,
        outContext.put());
    if (SUCCEEDED(hr) && outDevice && outContext && outFeatureLevel >= D3D_FEATURE_LEVEL_11_0) {
        return hr;
    }

    outDevice.reset();
    outContext.reset();
    outFeatureLevel = D3D_FEATURE_LEVEL_9_1;

    if (!allowWarpFallback) {
        if (outError) {
            try {
                *outError = "D3D11 hardware device creation failed (feature level 11_0+ required)";
            } catch (...) {
            }
        }
        return FAILED(hr) ? hr : DXGI_ERROR_UNSUPPORTED;
    }

    hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_WARP,
        nullptr,
        flags,
        levels,
        static_cast<UINT>(std::size(levels)),
        D3D11_SDK_VERSION,
        outDevice.put(),
        &outFeatureLevel,
        outContext.put());
    if (FAILED(hr) || !outDevice || !outContext || outFeatureLevel < D3D_FEATURE_LEVEL_11_0) {
        outDevice.reset();
        outContext.reset();
        outFeatureLevel = D3D_FEATURE_LEVEL_9_1;
        if (outError) {
            try {
                *outError = "D3D11 hardware and WARP device creation failed (feature level 11_0+ required)";
            } catch (...) {
            }
        }
        return FAILED(hr) ? hr : DXGI_ERROR_UNSUPPORTED;
    }
    return hr;
}

SwapChainTarget::~SwapChainTarget() noexcept {
    reset();
}

void SwapChainTarget::setError(const char* message) noexcept {
    try {
        lastError_ = message ? message : "";
    } catch (...) {
    }
}

void SwapChainTarget::updateViewport() noexcept {
    viewport_.x = 0.0f;
    viewport_.y = 0.0f;
    viewport_.width = static_cast<float>(width_);
    viewport_.height = static_cast<float>(height_);
    viewport_.minDepth = 0.0f;
    viewport_.maxDepth = 1.0f;
}

void SwapChainTarget::releaseSizeDependentViews() noexcept {
    if (context_) {
        context_->OMSetRenderTargets(0u, nullptr, nullptr);
    }
    dsv_.reset();
    depthTexture_.reset();
    rtv_.reset();
    colorTexture_.reset();
}

void SwapChainTarget::reset() noexcept {
    releaseSizeDependentViews();
    swapChain_.reset();
    context_.reset();
    device_.reset();
    initialized_ = false;
    offscreen_ = false;
    width_ = 0u;
    height_ = 0u;
    frameCount_ = 0u;
    backBufferFormat_ = DXGI_FORMAT_B8G8R8A8_UNORM;
    depthFormat_ = DXGI_FORMAT_D24_UNORM_S8_UINT;
    viewport_ = Viewport{};
    lastError_.clear();
}

HRESULT SwapChainTarget::createColorAndDepthViews() noexcept {
    if (!device_ || width_ == 0u || height_ == 0u) {
        setError("SwapChainTarget missing device or zero dimensions");
        return E_INVALIDARG;
    }

    if (offscreen_) {
        D3D11_TEXTURE2D_DESC colorDesc{};
        colorDesc.Width = width_;
        colorDesc.Height = height_;
        colorDesc.MipLevels = 1u;
        colorDesc.ArraySize = 1u;
        colorDesc.Format = backBufferFormat_;
        colorDesc.SampleDesc.Count = 1u;
        colorDesc.SampleDesc.Quality = 0u;
        colorDesc.Usage = D3D11_USAGE_DEFAULT;
        colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = device_->CreateTexture2D(&colorDesc, nullptr, colorTexture_.put());
        if (FAILED(hr) || !colorTexture_) {
            setError("SwapChainTarget offscreen color texture creation failed");
            return FAILED(hr) ? hr : E_FAIL;
        }
    } else {
        if (!swapChain_) {
            setError("SwapChainTarget missing swap chain");
            return E_UNEXPECTED;
        }
        HRESULT hr = swapChain_->GetBuffer(
            0u, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(colorTexture_.put()));
        if (FAILED(hr) || !colorTexture_) {
            setError("SwapChainTarget GetBuffer(0) failed");
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    HRESULT hr = device_->CreateRenderTargetView(colorTexture_.get(), nullptr, rtv_.put());
    if (FAILED(hr) || !rtv_) {
        setError("SwapChainTarget RTV creation failed");
        return FAILED(hr) ? hr : E_FAIL;
    }

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = width_;
    depthDesc.Height = height_;
    depthDesc.MipLevels = 1u;
    depthDesc.ArraySize = 1u;
    depthDesc.Format = depthFormat_;
    depthDesc.SampleDesc.Count = 1u;
    depthDesc.SampleDesc.Quality = 0u;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    hr = device_->CreateTexture2D(&depthDesc, nullptr, depthTexture_.put());
    if (FAILED(hr) || !depthTexture_) {
        setError("SwapChainTarget depth texture creation failed");
        return FAILED(hr) ? hr : E_FAIL;
    }

    hr = device_->CreateDepthStencilView(depthTexture_.get(), nullptr, dsv_.put());
    if (FAILED(hr) || !dsv_) {
        setError("SwapChainTarget DSV creation failed");
        return FAILED(hr) ? hr : E_FAIL;
    }

    updateViewport();
    return S_OK;
}

HRESULT SwapChainTarget::initialize(ID3D11Device* device,
                                    ID3D11DeviceContext* immediateContext,
                                    HWND hwnd,
                                    UINT width,
                                    UINT height,
                                    DXGI_FORMAT backBufferFormat,
                                    DXGI_FORMAT depthFormat) noexcept {
    reset();
    if (!device || !immediateContext || !hwnd || width == 0u || height == 0u) {
        setError("SwapChainTarget::initialize invalid arguments");
        return E_INVALIDARG;
    }
    if (!IsWindow(hwnd)) {
        setError("SwapChainTarget::initialize invalid HWND");
        return E_INVALIDARG;
    }
    if (immediateContext->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE ||
        !belongsToDevice(immediateContext, device)) {
        setError("SwapChainTarget::initialize requires matching immediate context");
        return E_INVALIDARG;
    }

    device_ = ComRef<ID3D11Device>::fromBorrowed(device);
    context_ = ComRef<ID3D11DeviceContext>::fromBorrowed(immediateContext);
    offscreen_ = false;
    width_ = width;
    height_ = height;
    backBufferFormat_ = backBufferFormat;
    depthFormat_ = depthFormat;

    ComRef<IDXGIDevice> dxgiDevice;
    HRESULT hr = device->QueryInterface(
        __uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgiDevice.put()));
    if (FAILED(hr) || !dxgiDevice) {
        setError("SwapChainTarget QueryInterface(IDXGIDevice) failed");
        reset();
        return FAILED(hr) ? hr : E_NOINTERFACE;
    }
    ComRef<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetAdapter(adapter.put());
    if (FAILED(hr) || !adapter) {
        setError("SwapChainTarget GetAdapter failed");
        reset();
        return FAILED(hr) ? hr : E_FAIL;
    }
    ComRef<IDXGIFactory> factory;
    hr = adapter->GetParent(
        __uuidof(IDXGIFactory), reinterpret_cast<void**>(factory.put()));
    if (FAILED(hr) || !factory) {
        setError("SwapChainTarget GetParent(IDXGIFactory) failed");
        reset();
        return FAILED(hr) ? hr : E_FAIL;
    }

    ComRef<IDXGIFactory2> factory2;
    if (SUCCEEDED(factory->QueryInterface(
            __uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory2.put()))) &&
        factory2) {
        DXGI_SWAP_CHAIN_DESC1 desc1{};
        desc1.Width = width_;
        desc1.Height = height_;
        desc1.Format = backBufferFormat_;
        desc1.SampleDesc.Count = 1u;
        desc1.SampleDesc.Quality = 0u;
        desc1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc1.BufferCount = 2u;
        desc1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc1.Scaling = DXGI_SCALING_STRETCH;
        desc1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        ComRef<IDXGISwapChain1> swapChain1;
        hr = factory2->CreateSwapChainForHwnd(
            device, hwnd, &desc1, nullptr, nullptr, swapChain1.put());
        if (FAILED(hr)) {
            desc1.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            hr = factory2->CreateSwapChainForHwnd(
                device, hwnd, &desc1, nullptr, nullptr, swapChain1.put());
        }
        if (SUCCEEDED(hr) && swapChain1) {
            swapChain1->QueryInterface(
                __uuidof(IDXGISwapChain), reinterpret_cast<void**>(swapChain_.put()));
        }
    }

    if (!swapChain_) {
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Width = width_;
        desc.BufferDesc.Height = height_;
        desc.BufferDesc.Format = backBufferFormat_;
        desc.SampleDesc.Count = 1u;
        desc.SampleDesc.Quality = 0u;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2u;
        desc.OutputWindow = hwnd;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = factory->CreateSwapChain(device, &desc, swapChain_.put());
        if (FAILED(hr) || !swapChain_) {
            setError("SwapChainTarget CreateSwapChain failed");
            reset();
            return FAILED(hr) ? hr : E_FAIL;
        }
    }

    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    hr = createColorAndDepthViews();
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    initialized_ = true;
    return S_OK;
}

HRESULT SwapChainTarget::initializeOffscreen(ID3D11Device* device,
                                             ID3D11DeviceContext* immediateContext,
                                             UINT width,
                                             UINT height,
                                             DXGI_FORMAT backBufferFormat,
                                             DXGI_FORMAT depthFormat) noexcept {
    reset();
    if (!device || !immediateContext || width == 0u || height == 0u) {
        setError("SwapChainTarget::initializeOffscreen invalid arguments");
        return E_INVALIDARG;
    }
    if (immediateContext->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE ||
        !belongsToDevice(immediateContext, device)) {
        setError("SwapChainTarget::initializeOffscreen requires matching immediate context");
        return E_INVALIDARG;
    }

    device_ = ComRef<ID3D11Device>::fromBorrowed(device);
    context_ = ComRef<ID3D11DeviceContext>::fromBorrowed(immediateContext);
    offscreen_ = true;
    width_ = width;
    height_ = height;
    backBufferFormat_ = backBufferFormat;
    depthFormat_ = depthFormat;

    const HRESULT hr = createColorAndDepthViews();
    if (FAILED(hr)) {
        reset();
        return hr;
    }

    initialized_ = true;
    return S_OK;
}

HRESULT SwapChainTarget::resize(UINT width, UINT height) noexcept {
    lastError_.clear();
    if (!initialized_ || !device_ || !context_) {
        setError("SwapChainTarget::resize called before initialize");
        return E_UNEXPECTED;
    }
    if (width == 0u || height == 0u) {
        // Minimized window: preserve existing valid buffers without crashing.
        return S_FALSE;
    }
    if (width == width_ && height == height_ && rtv_ && dsv_) {
        return S_OK;
    }

    const UINT prevWidth = width_;
    const UINT prevHeight = height_;
    releaseSizeDependentViews();

    if (!offscreen_) {
        const HRESULT hr = swapChain_->ResizeBuffers(0u, width, height, DXGI_FORMAT_UNKNOWN, 0u);
        if (FAILED(hr)) {
            setError("SwapChainTarget ResizeBuffers failed");
            width_ = prevWidth;
            height_ = prevHeight;
            (void)createColorAndDepthViews();
            return hr;
        }
    }

    width_ = width;
    height_ = height;
    const HRESULT hr = createColorAndDepthViews();
    if (FAILED(hr)) {
        releaseSizeDependentViews();
        initialized_ = false;
        return hr;
    }
    return S_OK;
}

HRESULT SwapChainTarget::beginFrame(const std::array<float, 4>& clearColor,
                                    float clearDepth,
                                    std::uint8_t clearStencil) noexcept {
    lastError_.clear();
    if (!initialized_ || !context_ || !rtv_ || !dsv_) {
        setError("SwapChainTarget::beginFrame called without valid target views");
        return E_UNEXPECTED;
    }

    ID3D11RenderTargetView* rtv = rtv_.get();
    context_->OMSetRenderTargets(1u, &rtv, dsv_.get());

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = viewport_.x;
    vp.TopLeftY = viewport_.y;
    vp.Width = viewport_.width;
    vp.Height = viewport_.height;
    vp.MinDepth = viewport_.minDepth;
    vp.MaxDepth = viewport_.maxDepth;
    context_->RSSetViewports(1u, &vp);

    context_->ClearRenderTargetView(rtv, clearColor.data());
    context_->ClearDepthStencilView(
        dsv_.get(),
        D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL,
        clearDepth,
        clearStencil);
    return S_OK;
}

HRESULT SwapChainTarget::present(UINT syncInterval, UINT flags) noexcept {
    lastError_.clear();
    if (!initialized_) {
        setError("SwapChainTarget::present called before initialize");
        return E_UNEXPECTED;
    }
    if (offscreen_) {
        ++frameCount_;
        return S_OK;
    }
    if (!swapChain_) {
        setError("SwapChainTarget::present missing swap chain");
        return E_UNEXPECTED;
    }
    const HRESULT hr = swapChain_->Present(syncInterval, flags);
    if (SUCCEEDED(hr)) {
        ++frameCount_;
    } else {
        setError("SwapChainTarget Present failed");
    }
    return hr;
}

OffscreenPassTarget SwapChainTarget::passTarget(
    const pp::BoundaryFogPolicy* boundaryFog,
    pp::BoundaryPoint2D cameraXZ,
    BoundaryFogRangePolicy rangePolicy,
    BoundaryFarClipGuard farClipGuard) const noexcept {
    OffscreenPassTarget target{};
    target.colorTarget = rtv_.get();
    target.depthTarget = dsv_.get();
    target.viewport = viewport_;
    target.boundaryFog = boundaryFog;
    target.cameraXZ = cameraXZ;
    target.boundaryFogRangePolicy = rangePolicy;
    target.farClipGuard = farClipGuard;
    return target;
}




// ---------------------------------------------------------------------------
// Modern graphics options: anisotropic filtering, dynamic shadow map, reflections.
// ---------------------------------------------------------------------------
HRESULT D3D11Renderer::ensureModernResources() noexcept {
    if (!device_) return E_UNEXPECTED;
    if (!modernConstantBuffer_) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = static_cast<UINT>(sizeof(pp::modern::ModernGraphicsConstants));
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        const HRESULT hr = device_->CreateBuffer(&desc, nullptr, modernConstantBuffer_.put());
        if (FAILED(hr)) return hr;
    }
    if (!shadowSampler_) {
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxAnisotropy = 1u;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD = 0.f;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        const HRESULT hr = device_->CreateSamplerState(&sd, shadowSampler_.put());
        if (FAILED(hr)) return hr;
    }
    return S_OK;
}

HRESULT D3D11Renderer::bindModernGraphics(const DrawBatch& batch, bool waterPass) noexcept {
    if (!context_) return E_UNEXPECTED;
    HRESULT hr = ensureModernResources();
    if (FAILED(hr)) return hr;
    const auto& mg = pp::modern::liveModernGraphics();
    pp::modern::ModernGraphicsConstants c{};
    for (std::size_t i = 0; i < 16u; ++i) c.lightViewProj[i] = mg.lightViewProj[i];
    const bool shadowActive = (mg.shadows == 2 && mg.shadowMapValid && shadowSrv_);
    c.params0 = {shadowActive ? 1.f : 0.f, mg.shadowStrength, mg.reflections ? 1.f : 0.f, mg.timeSeconds};
    c.cameraPos = {mg.cameraPos[0], mg.cameraPos[1], mg.cameraPos[2], 0.f};
    c.skyColor = {mg.skyColor[0], mg.skyColor[1], mg.skyColor[2], 1.f};
    c.horizonColor = {mg.horizonColor[0], mg.horizonColor[1], mg.horizonColor[2], mg.shadowTexel};
    int kind = mg.surfaceKind;
    if (waterPass && kind == pp::modern::kSurfaceNormal) kind = pp::modern::kSurfaceWater;
    c.sunDir = {mg.sunDirection[0], mg.sunDirection[1], mg.sunDirection[2], static_cast<float>(kind)};
    const bool receiver = shadowActive && kind != pp::modern::kSurfaceWeapon &&
                          (mg.shadowReceiver || batch.source == BatchSourceKind::ZoneTerrain ||
                           batch.source == BatchSourceKind::Model);
    c.misc = {receiver ? 1.f : 0.f, mg.sceneLightTint[0], mg.sceneLightTint[1], mg.sceneLightTint[2]};
    hr = uploadDynamicBuffer(modernConstantBuffer_.get(), &c, sizeof(c));
    if (FAILED(hr)) return hr;
    ID3D11Buffer* cb = modernConstantBuffer_.get();
    context_->VSSetConstantBuffers(5u, 1u, &cb);
    context_->PSSetConstantBuffers(5u, 1u, &cb);
    ID3D11ShaderResourceView* srv = shadowActive ? shadowSrv_.get() : nullptr;
    context_->PSSetShaderResources(3u, 1u, &srv);
    ID3D11SamplerState* ss = shadowSampler_.get();
    context_->PSSetSamplers(1u, 1u, &ss);

    // Anisotropic filtering for linearly filtered world/model/water textures.
    const int aniso = pp::modern::sanitizeAniso(mg.aniso);
    if (aniso >= 4 && batch.state.filter != FilterMode::Point) {
        const int level = aniso >= 16 ? 2 : (aniso >= 8 ? 1 : 0);
        const std::size_t au = static_cast<std::size_t>(batch.state.addressU == AddressMode::Clamp ? 1 : 0);
        const std::size_t av = static_cast<std::size_t>(batch.state.addressV == AddressMode::Clamp ? 1 : 0);
        auto& slot = anisoSamplers_[static_cast<std::size_t>(level) * 4u + au * 2u + av];
        if (!slot) {
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_ANISOTROPIC;
            sd.AddressU = toD3DAddress(batch.state.addressU);
            sd.AddressV = toD3DAddress(batch.state.addressV);
            sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.MaxAnisotropy = static_cast<UINT>(aniso >= 16 ? 16 : (aniso >= 8 ? 8 : 4));
            sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sd.MinLOD = 0.f;
            sd.MaxLOD = D3D11_FLOAT32_MAX;
            (void)device_->CreateSamplerState(&sd, slot.put());
        }
        if (slot) {
            ID3D11SamplerState* as = slot.get();
            context_->PSSetSamplers(0u, 1u, &as);
        }
    }
    return S_OK;
}

HRESULT D3D11Renderer::ensureShadowMap(UINT size) noexcept {
    if (!initialized_ || !device_) return E_UNEXPECTED;
    if (size == 0u) size = 2048u;
    if (shadowDsv_ && shadowSrv_ && shadowSize_ == size && shadowVertexShader_ && shadowPixelShader_) return S_OK;
    shadowSrv_.reset();
    shadowDsv_.reset();
    shadowTexture_.reset();
    if (!shadowVertexShader_ || !shadowPixelShader_) {
        ComRef<ID3DBlob> vsBlob;
        HRESULT hr = compileInlineShader(kShadowDepthVsEntry, kSceneVsProfile, vsBlob, lastError_);
        if (FAILED(hr)) return hr;
        hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
                                         shadowVertexShader_.put());
        if (FAILED(hr)) return hr;
        ComRef<ID3DBlob> psBlob;
        hr = compileInlineShader(kShadowDepthPsEntry, kScenePsProfile, psBlob, lastError_);
        if (FAILED(hr)) return hr;
        hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
                                        shadowPixelShader_.put());
        if (FAILED(hr)) return hr;
    }
    if (!shadowRasterizer_) {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.DepthBias = 1200;
        rd.SlopeScaledDepthBias = 2.5f;
        rd.DepthBiasClamp = 0.0f;
        const HRESULT hr = device_->CreateRasterizerState(&rd, shadowRasterizer_.put());
        if (FAILED(hr)) return hr;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = size;
    td.Height = size;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device_->CreateTexture2D(&td, nullptr, shadowTexture_.put());
    if (FAILED(hr)) return hr;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
    dv.Format = DXGI_FORMAT_D32_FLOAT;
    dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    hr = device_->CreateDepthStencilView(shadowTexture_.get(), &dv, shadowDsv_.put());
    if (FAILED(hr)) return hr;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1u;
    hr = device_->CreateShaderResourceView(shadowTexture_.get(), &sv, shadowSrv_.put());
    if (FAILED(hr)) return hr;
    shadowSize_ = size;
    pp::modern::liveModernGraphicsRef().shadowTexel = 1.0f / static_cast<float>(size);
    return S_OK;
}

HRESULT D3D11Renderer::beginShadowPass() noexcept {
    if (!context_ || !shadowDsv_ || !shadowVertexShader_) return E_UNEXPECTED;
    HRESULT hr = ensureModernResources();
    if (FAILED(hr)) return hr;
    ID3D11ShaderResourceView* nullSrv = nullptr;
    context_->PSSetShaderResources(3u, 1u, &nullSrv);
    ID3D11RenderTargetView* nullRtv = nullptr;
    ID3D11DepthStencilView* dsv = shadowDsv_.get();
    context_->OMSetRenderTargets(1u, &nullRtv, dsv);
    context_->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0u);
    D3D11_VIEWPORT vp{};
    vp.Width = static_cast<float>(shadowSize_);
    vp.Height = static_cast<float>(shadowSize_);
    vp.MinDepth = 0.f;
    vp.MaxDepth = 1.f;
    context_->RSSetViewports(1u, &vp);
    return S_OK;
}

void D3D11Renderer::endShadowPass() noexcept {
    if (!context_) return;
    ID3D11RenderTargetView* nullRtv = nullptr;
    context_->OMSetRenderTargets(1u, &nullRtv, nullptr);
}

HRESULT D3D11Renderer::submitShadowCaster(const DrawBatch& batch, ID3D11ShaderResourceView* textureSrv) noexcept {
    if (!initialized_ || !context_ || !shadowDsv_ || !shadowVertexShader_ || !shadowPixelShader_) return E_UNEXPECTED;
    if (batch.vertices.empty() || batch.indices.empty() || !textureSrv) return S_FALSE;
    try {
        BatchConstants constants{};
        constants.world = batch.world;
        constants.viewProjection = batch.world;
        const bool alphaTest = batch.state.alpha == AlphaMode::AlphaTest ||
                               batch.state.alpha == AlphaMode::AlphaTestAndBlend;
        constants.fogParams = {0.f, 0.f, 0.f, batch.state.alphaReference};
        constants.flags = {0u, 0u, alphaTest ? 1u : 0u, 0u};
        ID3D11Buffer* activeVb = nullptr;
        ID3D11Buffer* activeIb = nullptr;
        HRESULT hr = S_OK;
        if (batch.staticGeometryKey != 0u) {
            hr = getOrCreateStaticGeometry(batch, activeVb, activeIb);
            if (FAILED(hr)) return hr;
        } else {
            const std::size_t vertexBytes = batch.vertices.size() * sizeof(SceneVertex);
            const std::size_t indexBytes = batch.indices.size() * sizeof(std::uint32_t);
            hr = ensureDynamicBuffer(vertexBuffer_, vertexCapacityBytes_, vertexBytes, D3D11_BIND_VERTEX_BUFFER);
            if (FAILED(hr)) return hr;
            hr = ensureDynamicBuffer(indexBuffer_, indexCapacityBytes_, indexBytes, D3D11_BIND_INDEX_BUFFER);
            if (FAILED(hr)) return hr;
            hr = uploadDynamicBuffer(vertexBuffer_.get(), batch.vertices.data(), vertexBytes, true);
            if (FAILED(hr)) return hr;
            hr = uploadDynamicBuffer(indexBuffer_.get(), batch.indices.data(), indexBytes, true);
            if (FAILED(hr)) return hr;
            activeVb = vertexBuffer_.get();
            activeIb = indexBuffer_.get();
        }
        hr = uploadDynamicBuffer(constantBuffer_.get(), &constants, sizeof(constants));
        if (FAILED(hr)) return hr;
        hr = ensureModernResources();
        if (FAILED(hr)) return hr;
        const auto& mg = pp::modern::liveModernGraphics();
        pp::modern::ModernGraphicsConstants c{};
        for (std::size_t i = 0; i < 16u; ++i) c.lightViewProj[i] = mg.lightViewProj[i];
        hr = uploadDynamicBuffer(modernConstantBuffer_.get(), &c, sizeof(c));
        if (FAILED(hr)) return hr;

        const UINT stride = static_cast<UINT>(sizeof(SceneVertex));
        const UINT offset = 0u;
        ID3D11Buffer* vb = activeVb;
        context_->IASetInputLayout(inputLayout_.get());
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetVertexBuffers(0u, 1u, &vb, &stride, &offset);
        context_->IASetIndexBuffer(activeIb, DXGI_FORMAT_R32_UINT, 0u);
        ID3D11Buffer* cb0 = constantBuffer_.get();
        ID3D11Buffer* cb5 = modernConstantBuffer_.get();
        context_->VSSetShader(shadowVertexShader_.get(), nullptr, 0u);
        context_->VSSetConstantBuffers(0u, 1u, &cb0);
        context_->VSSetConstantBuffers(5u, 1u, &cb5);
        context_->GSSetShader(nullptr, nullptr, 0u);
        context_->PSSetShader(alphaTest ? shadowPixelShader_.get() : nullptr, nullptr, 0u);
        context_->PSSetConstantBuffers(0u, 1u, &cb0);
        ID3D11ShaderResourceView* srv = textureSrv;
        context_->PSSetShaderResources(0u, 1u, &srv);
        ID3D11SamplerState* samp = samplers_[samplerIndex(batch.state.addressU, batch.state.addressV, batch.state.filter)].get();
        context_->PSSetSamplers(0u, 1u, &samp);
        context_->RSSetState(shadowRasterizer_.get());
        context_->OMSetDepthStencilState(depthStates_[depthIndex(DepthMode::ReadWrite)].get(), 0u);
        context_->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        ID3D11RenderTargetView* nullRtv = nullptr;
        ID3D11DepthStencilView* dsv = shadowDsv_.get();
        context_->OMSetRenderTargets(1u, &nullRtv, dsv);
        context_->DrawIndexed(static_cast<UINT>(batch.indices.size()), 0u, 0u);
        return S_OK;
    } catch (...) {
        return E_FAIL;
    }
}

HRESULT D3D11Renderer::getOrCreateStaticGeometry(const DrawBatch& batch,
                                                 ID3D11Buffer*& outVb,
                                                 ID3D11Buffer*& outIb) noexcept {
    if (!device_ || batch.vertices.empty() || batch.indices.empty()) {
        return E_INVALIDARG;
    }
    const auto it = staticGeoCache_.find(batch.staticGeometryKey);
    if (it != staticGeoCache_.end() &&
        it->second.vertexCount == batch.vertices.size() &&
        it->second.indexCount == batch.indices.size() &&
        it->second.vb && it->second.ib) {
        outVb = it->second.vb.get();
        outIb = it->second.ib.get();
        return S_OK;
    }
    const std::size_t vertexBytes = batch.vertices.size() * sizeof(SceneVertex);
    const std::size_t indexBytes = batch.indices.size() * sizeof(std::uint32_t);
    if (vertexBytes > static_cast<std::size_t>(UINT_MAX) ||
        indexBytes > static_cast<std::size_t>(UINT_MAX)) {
        return E_INVALIDARG;
    }
    StaticGpuGeometry entry{};
    entry.vertexCount = batch.vertices.size();
    entry.indexCount = batch.indices.size();

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = static_cast<UINT>(vertexBytes);
    vbDesc.Usage = D3D11_USAGE_IMMUTABLE;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vbInit{};
    vbInit.pSysMem = batch.vertices.data();
    HRESULT hr = device_->CreateBuffer(&vbDesc, &vbInit, entry.vb.put());
    if (FAILED(hr) || !entry.vb) {
        return FAILED(hr) ? hr : E_FAIL;
    }

    D3D11_BUFFER_DESC ibDesc{};
    ibDesc.ByteWidth = static_cast<UINT>(indexBytes);
    ibDesc.Usage = D3D11_USAGE_IMMUTABLE;
    ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA ibInit{};
    ibInit.pSysMem = batch.indices.data();
    hr = device_->CreateBuffer(&ibDesc, &ibInit, entry.ib.put());
    if (FAILED(hr) || !entry.ib) {
        return FAILED(hr) ? hr : E_FAIL;
    }

    outVb = entry.vb.get();
    outIb = entry.ib.get();
    staticGeoCache_[batch.staticGeometryKey] = std::move(entry);
    return S_OK;
}

HRESULT ProductionD3D11Submitter::ensureShadowMap(UINT size) noexcept { return renderer_.ensureShadowMap(size); }
HRESULT ProductionD3D11Submitter::beginShadowPass() noexcept { return renderer_.beginShadowPass(); }
HRESULT ProductionD3D11Submitter::submitShadowCaster(const DrawBatch& batch, ID3D11ShaderResourceView* textureSrv) noexcept {
    return renderer_.submitShadowCaster(batch, textureSrv);
}
void ProductionD3D11Submitter::endShadowPass() noexcept { renderer_.endShadowPass(); }

} // namespace d3d11
} // namespace pp
