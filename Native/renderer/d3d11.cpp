#include "renderer/d3d11.hpp"
#include <d3dcompiler.h>
#include <cstddef>
#include <cstring>
#include <exception>
#include <limits>
#include <type_traits>
#include <utility>

namespace pp {
namespace d3d11 {
namespace {

constexpr char kShaderSource[] = R"HLSL(
cbuffer BatchConstants : register(b0) {
    row_major float4x4 gWorld;
    row_major float4x4 gViewProjection;
    float4 gFogParams;
    float4 gFogColor;
    uint4 gFlags;
};

Texture2D gTexture : register(t0);
SamplerState gSampler : register(s0);

struct VSInput {
    float3 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSInput {
    float4 clipPos  : SV_POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float  fogDepth : TEXCOORD1;
};

PSInput VSMain(VSInput input) {
    PSInput output;
    float4 worldPos = mul(float4(input.pos, 1.0f), gWorld);
    float4 clipPos = mul(worldPos, gViewProjection);
    output.clipPos = clipPos;
    output.uv = input.uv;
    output.color = input.color;
    output.fogDepth = clipPos.w;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float4 texel = gTexture.Sample(gSampler, input.uv);
    float4 vtx = input.color;
    if (gFlags.x == 1u) {
        vtx = float4(vtx.bgr, vtx.a);
    }
    float4 outColor = texel;
    if (gFlags.y == 1u) {
        outColor.rgb *= vtx.rgb;
    } else if (gFlags.y == 2u) {
        outColor *= vtx;
    } else if (gFlags.y == 3u) {
        outColor.a *= vtx.a;
    }
    if (gFlags.z != 0u) {
        clip(outColor.a - gFogParams.w);
    }
    if (gFogParams.z > 0.5f) {
        float fogFactor = saturate((input.fogDepth - gFogParams.x) * gFogParams.y);
        outColor.rgb = lerp(outColor.rgb, gFogColor.rgb, fogFactor);
    }
    return outColor;
}
)HLSL";

struct alignas(16) BatchConstants {
    Matrix world{};
    Matrix viewProjection{};
    std::array<float, 4> fogParams{};
    std::array<float, 4> fogColor{};
    std::array<std::uint32_t, 4> flags{};
};

static_assert(std::is_trivially_copyable_v<BatchConstants>, "BatchConstants must be trivially copyable");
static_assert(sizeof(BatchConstants) == 176, "BatchConstants size must match HLSL cbuffer");
static_assert((sizeof(BatchConstants) % 16u) == 0u, "BatchConstants must be 16-byte aligned");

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
        kShaderSource, sizeof(kShaderSource) - 1u, "pp_inline_d3d11.hlsl",
        nullptr, nullptr, entryPoint, target,
        D3DCOMPILE_ENABLE_STRICTNESS, 0u,
        bytecode.put(), errors.put());
    if (FAILED(hr) && errors) {
        assignErrorSafely(errorText,
                          static_cast<const char*>(errors->GetBufferPointer()),
                          errors->GetBufferSize());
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

} // namespace

void D3D11Renderer::reset() noexcept {
    initialized_ = false;
    featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    vertexCapacityBytes_ = 0u;
    indexCapacityBytes_ = 0u;
    for (auto& state : rasterizerStates_) state.reset();
    for (auto& state : blendStates_) state.reset();
    for (auto& state : depthStates_) state.reset();
    for (auto& state : samplers_) state.reset();
    indexBuffer_.reset();
    vertexBuffer_.reset();
    constantBuffer_.reset();
    inputLayout_.reset();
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
    ComRef<ID3D11Device> contextDevice;
    immediateContext->GetDevice(contextDevice.put());
    if (contextDevice.get() != device) {
        return E_INVALIDARG;
    }

    device_ = ComRef<ID3D11Device>::fromBorrowed(device);
    context_ = ComRef<ID3D11DeviceContext>::fromBorrowed(immediateContext);
    featureLevel_ = level;

    ComRef<ID3DBlob> vsBlob;
    HRESULT hr = compileInlineShader("VSMain", "vs_5_0", vsBlob, lastError_);
    if (FAILED(hr)) {
        reset();
        return hr;
    }
    ComRef<ID3DBlob> psBlob;
    hr = compileInlineShader("PSMain", "ps_5_0", psBlob, lastError_);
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
    if (!buffer || !data || byteCount == 0u) {
        return E_INVALIDARG;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = context_->Map(buffer, 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr)) {
        return hr;
    }
    std::memcpy(mapped.pData, data, byteCount);
    context_->Unmap(buffer, 0u);
    return S_OK;
}

HRESULT D3D11Renderer::submitBatch(const OffscreenPassTarget& target,
                                   const DrawBatch& batch,
                                   ID3D11ShaderResourceView* textureSrv) noexcept {
    if (!initialized_) {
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
    if (batch.state.depth != DepthMode::Disabled && !target.depthTarget) {
        return E_INVALIDARG;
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
    hr = uploadDynamicBuffer(vertexBuffer_.get(), batch.vertices.data(), vertexBytes);
    if (FAILED(hr)) {
        return hr;
    }
    hr = uploadDynamicBuffer(indexBuffer_.get(), batch.indices.data(), indexBytes);
    if (FAILED(hr)) {
        return hr;
    }

    BatchConstants constants{};
    constants.world = batch.world;
    constants.viewProjection = batch.viewProjection;
    const float invFogRange = batch.fog.enabled ? (1.f / (batch.fog.end - batch.fog.start)) : 0.f;
    constants.fogParams = {
        batch.fog.start,
        invFogRange,
        batch.fog.enabled ? 1.f : 0.f,
        batch.state.alphaReference,
    };
    constants.fogColor = {batch.fog.color[0], batch.fog.color[1], batch.fog.color[2], 0.f};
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

    ID3D11Buffer* cb = constantBuffer_.get();
    context_->VSSetShader(vertexShader_.get(), nullptr, 0u);
    context_->VSSetConstantBuffers(0u, 1u, &cb);
    context_->HSSetShader(nullptr, nullptr, 0u);
    context_->DSSetShader(nullptr, nullptr, 0u);
    context_->GSSetShader(nullptr, nullptr, 0u);

    context_->RSSetState(
        rasterizerStates_[rasterizerIndex(batch.state.cull, batch.state.frontCounterClockwise)].get());

    ID3D11SamplerState* sampler =
        samplers_[samplerIndex(batch.state.addressU, batch.state.addressV, batch.state.filter)].get();
    context_->PSSetShader(pixelShader_.get(), nullptr, 0u);
    context_->PSSetConstantBuffers(0u, 1u, &cb);
    context_->PSSetShaderResources(0u, 1u, &textureSrv);
    context_->PSSetSamplers(0u, 1u, &sampler);

    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetDepthStencilState(depthStates_[depthIndex(batch.state.depth)].get(), 0u);
    context_->OMSetBlendState(blendStates_[blendIndex(batch.state.alpha)].get(),
                              blendFactor, 0xFFFFFFFFu);

    context_->DrawIndexed(static_cast<UINT>(batch.indices.size()), 0u, 0u);

    // Explicitly unbind caller-owned surfaces and shader resources at submission end.
    ID3D11ShaderResourceView* nullSrv = nullptr;
    context_->PSSetShaderResources(0u, 1u, &nullSrv);
    context_->OMSetRenderTargets(0u, nullptr, nullptr);
    return S_OK;
}

} // namespace d3d11
} // namespace pp
