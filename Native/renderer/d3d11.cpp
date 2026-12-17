#include "renderer/d3d11.hpp"
#include "renderer/scene_shaders.hpp"
#include <d3dcompiler.h>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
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

std::size_t blendIndex(AlphaMode mode) noexcept {
    return (mode == AlphaMode::AlphaBlend || mode == AlphaMode::AlphaTestAndBlend) ? 1u : 0u;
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

} // namespace

void D3D11Renderer::reset() noexcept {
    initialized_ = false;
    featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    vertexCapacityBytes_ = 0u;
    indexCapacityBytes_ = 0u;
    boundaryEdgeCapacity_ = 0u;
    for (auto& state : rasterizerStates_) state.reset();
    for (auto& state : blendStates_) state.reset();
    for (auto& state : depthStates_) state.reset();
    for (auto& state : samplers_) state.reset();
    indexBuffer_.reset();
    vertexBuffer_.reset();
    boundaryEdgeSrv_.reset();
    boundaryEdgeBuffer_.reset();
    skyConstantBuffer_.reset();
    boundaryConstantBuffer_.reset();
    constantBuffer_.reset();
    inputLayout_.reset();
    skyPixelShader_.reset();
    skyVertexShader_.reset();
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

    for (std::size_t blended = 0u; blended < 2u; ++blended) {
        D3D11_BLEND_DESC desc{};
        desc.AlphaToCoverageEnable = FALSE;
        desc.IndependentBlendEnable = FALSE;
        auto& rt = desc.RenderTarget[0];
        rt.BlendEnable = (blended != 0u) ? TRUE : FALSE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = device_->CreateBlendState(&desc, blendStates_[blended].put());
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
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(requiredBytes);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = bindFlags;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComRef<ID3D11Buffer> replacement;
    const HRESULT hr = device_->CreateBuffer(&desc, nullptr, replacement.put());
    if (FAILED(hr)) {
        return hr;
    }
    buffer = std::move(replacement);
    capacityBytes = requiredBytes;
    return S_OK;
}

HRESULT D3D11Renderer::uploadDynamicBuffer(ID3D11Buffer* buffer,
                                           const void* data,
                                           std::size_t byteCount) noexcept {
    if (!context_) {
        return E_UNEXPECTED;
    }
    if (!buffer || !data || byteCount == 0u) {
        return E_INVALIDARG;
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

HRESULT D3D11Renderer::submitBatch(const OffscreenPassTarget& target,
                                   const DrawBatch& batch,
                                   ID3D11ShaderResourceView* textureSrv) noexcept {
    if (!initialized_ || !device_ || !context_ || !vertexShader_ || !pixelShader_ ||
        !boundaryVertexShader_ || !boundaryPixelShader_ ||
        !constantBuffer_ || !boundaryConstantBuffer_ ||
        !belongsToDevice(context_.get(), device_.get())) {
        return E_UNEXPECTED;
    }
    if (!target.colorTarget || !textureSrv) {
        return E_INVALIDARG;
    }
    try {
        validateViewport(target.viewport);
        validateDrawBatch(batch, true);
    } catch (const std::exception&) {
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

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    textureSrv->GetDesc(&srvDesc);
    if (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_UNKNOWN) {
        return E_INVALIDARG;
    }
    if (srvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D) {
        return DXGI_ERROR_UNSUPPORTED;
    }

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
    }

    const bool useBoundaryFog = (target.boundaryFog != nullptr);
    FogParams effectiveFog = batch.fog;
    float invFogRange = 0.f;
    BoundaryFogConstants boundaryConstants{};
    std::vector<BoundaryEdgeGpu> boundaryEdges;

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
            viewFog = target.boundaryFog->evaluateViewFog(target.cameraXZ);
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (const std::exception&) {
            return E_INVALIDARG;
        }

        const float wallFadeWidth = target.boundaryFog->wallFadeWidth();
        if (!std::isfinite(wallFadeWidth) || !(wallFadeWidth > 0.f)) {
            return E_INVALIDARG;
        }
        const BoundaryFarClipConstraint farClipConstraint =
            target.boundaryFog->viewConfig().farClipConstraint;
        bool farClipValid = false;
        if (std::isfinite(viewFog.farClip)) {
            if (farClipConstraint == BoundaryFarClipConstraint::AtLeastFogEnd) {
                farClipValid = (viewFog.farClip >= viewFog.fog.end);
            } else if (farClipConstraint == BoundaryFarClipConstraint::AllowStockBelowFogEnd) {
                farClipValid = (viewFog.farClip > 0.f);
            }
        }
        if (!viewFog.fog.enabled || !farClipValid) {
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
            boundaryEdges.reserve(vertices.size());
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
            boundaryEdges.push_back(edge);
        }

        boundaryConstants.boundaryParams = {
            viewFog.farClip,
            wallFadeWidth,
            resolvedGuard.active ? resolvedGuard.guardStart : 0.f,
            resolvedGuard.active ? resolvedGuard.invGuardRange : 0.f,
        };
        boundaryConstants.boundaryBounds = {
            static_cast<float>(minX),
            static_cast<float>(minY),
            static_cast<float>(maxX),
            static_cast<float>(maxY),
        };
        boundaryConstants.boundaryFlags = {
            1u,
            static_cast<std::uint32_t>(boundaryEdges.size()),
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
    const std::size_t vertexBytes = batch.vertices.size() * sizeof(SceneVertex);
    const std::size_t indexBytes = batch.indices.size() * sizeof(std::uint32_t);

    HRESULT hr = ensureDynamicBuffer(vertexBuffer_, vertexCapacityBytes_, vertexBytes,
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
    hr = uploadDynamicBuffer(vertexBuffer_.get(), batch.vertices.data(), vertexBytes);
    if (FAILED(hr)) {
        return hr;
    }
    hr = uploadDynamicBuffer(indexBuffer_.get(), batch.indices.data(), indexBytes);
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

    BatchConstants constants{};
    constants.world = batch.world;
    constants.viewProjection = batch.viewProjection;
    constants.fogParams = {
        effectiveFog.start,
        invFogRange,
        effectiveFog.enabled ? 1.f : 0.f,
        batch.state.alphaReference,
    };
    constants.fogColor = {effectiveFog.color[0], effectiveFog.color[1], effectiveFog.color[2], 0.f};
    const bool alphaTest = batch.state.alpha == AlphaMode::AlphaTest ||
                           batch.state.alpha == AlphaMode::AlphaTestAndBlend;
    constants.flags = {
        static_cast<std::uint32_t>(batch.state.colorOrder),
        static_cast<std::uint32_t>(batch.state.vertexColor),
        alphaTest ? 1u : 0u,
        0u,
    };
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
    ID3D11Buffer* vb = vertexBuffer_.get();
    context_->IASetInputLayout(inputLayout_.get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0u, 1u, &vb, &stride, &offset);
    context_->IASetIndexBuffer(indexBuffer_.get(), DXGI_FORMAT_R32_UINT, 0u);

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
    ID3D11ShaderResourceView* psSrvs[2] = {
        textureSrv,
        useBoundaryFog ? boundaryEdgeSrv_.get() : nullptr,
    };
    ID3D11SamplerState* sampler =
        samplers_[samplerIndex(batch.state.addressU, batch.state.addressV, batch.state.filter)].get();
    context_->PSSetShader(activePs, nullptr, 0u);
    context_->PSSetConstantBuffers(0u, 2u, psCbs);
    context_->PSSetShaderResources(0u, 2u, psSrvs);
    context_->PSSetSamplers(0u, 1u, &sampler);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(batch.state.depth)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(batch.state.alpha)].get(),
                              blendFactor, 0xFFFFFFFFu);

    context_->DrawIndexed(static_cast<UINT>(batch.indices.size()), 0u, 0u);

    // Explicitly unbind caller-owned surfaces, shader resources, and constant buffers at submission end.
    ID3D11ShaderResourceView* nullSrvs[2] = {nullptr, nullptr};
    ID3D11Buffer* nullCbs[2] = {nullptr, nullptr};
    context_->PSSetShaderResources(0u, 2u, nullSrvs);
    context_->PSSetConstantBuffers(0u, 2u, nullCbs);
    context_->VSSetConstantBuffers(0u, 1u, nullCbs);
    context_->OMSetRenderTargets(0u, nullptr, nullptr);
    return S_OK;
}

HRESULT D3D11Renderer::drawBoundarySky(const OffscreenPassTarget& target,
                                       const std::array<float, 3>& zenith,
                                       float horizonY) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !skyVertexShader_ || !skyPixelShader_ || !skyConstantBuffer_ ||
        !belongsToDevice(context_.get(), device_.get())) {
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

    if (target.boundaryFog->polygon().vertices().size() < 3u) {
        return E_INVALIDARG;
    }
    const float wallFadeWidth = target.boundaryFog->wallFadeWidth();
    if (!std::isfinite(wallFadeWidth) || !(wallFadeWidth > 0.f)) {
        return E_INVALIDARG;
    }

    BoundaryViewFogResult viewFog{};
    try {
        viewFog = target.boundaryFog->evaluateViewFog(target.cameraXZ);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const std::exception&) {
        return E_INVALIDARG;
    }

    if (!viewFog.fog.enabled ||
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
    const HRESULT hr = uploadDynamicBuffer(skyConstantBuffer_.get(), &skyConstants, sizeof(skyConstants));
    if (FAILED(hr)) {
        return hr;
    }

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

    ID3D11ShaderResourceView* nullSrvs[2] = {nullptr, nullptr};
    ID3D11SamplerState* nullSampler = nullptr;
    ID3D11Buffer* psCbs[3] = {nullptr, nullptr, skyConstantBuffer_.get()};
    context_->PSSetShader(skyPixelShader_.get(), nullptr, 0u);
    context_->PSSetShaderResources(0u, 2u, nullSrvs);
    context_->PSSetSamplers(0u, 1u, &nullSampler);
    context_->PSSetConstantBuffers(0u, 3u, psCbs);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(DepthMode::Disabled)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(AlphaMode::Opaque)].get(),
                              blendFactor, 0xFFFFFFFFu);

    context_->Draw(3u, 0u);

    // Explicitly unbind caller-owned surfaces and constant buffers at submission end.
    ID3D11Buffer* nullPsCbs[3] = {nullptr, nullptr, nullptr};
    context_->PSSetConstantBuffers(0u, 3u, nullPsCbs);
    context_->OMSetRenderTargets(0u, nullptr, nullptr);
    return S_OK;
}

HRESULT D3D11Renderer::drawBoundarySky(const OffscreenPassTarget& target,
                                       const std::array<float, 3>& zenith,
                                       float pitchRadians,
                                       float verticalFovRadians) noexcept {
    if (!initialized_ || !device_ || !context_ ||
        !skyVertexShader_ || !skyPixelShader_ || !skyConstantBuffer_ ||
        !belongsToDevice(context_.get(), device_.get())) {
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

} // namespace d3d11
} // namespace pp
