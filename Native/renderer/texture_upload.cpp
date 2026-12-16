#include "renderer/texture_upload.hpp"
#include <array>
#include <cstddef>
#include <utility>

namespace pp {
namespace d3d11 {

HRESULT createTexture2DSrv(ID3D11Device* device,
                           const TextureUploadPlan& plan,
                           ComRef<ID3D11ShaderResourceView>& outSrv) noexcept {
    if (!device) {
        return E_INVALIDARG;
    }
    if (device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
        return DXGI_ERROR_UNSUPPORTED;
    }

    const TextureUploadValidation validation = inspectTextureUploadPlan(plan);
    if (!validation.ok()) {
        return E_INVALIDARG;
    }
    if (plan.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        plan.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        plan.levels.size() > D3D11_REQ_MIP_LEVELS ||
        plan.levels.size() > kMaxTextureUploadLevels) {
        return DXGI_ERROR_UNSUPPORTED;
    }

    std::array<D3D11_SUBRESOURCE_DATA, kMaxTextureUploadLevels> subresources{};
    for (std::size_t i = 0u; i < plan.levels.size(); ++i) {
        const TextureUploadLevel& lvl = plan.levels[i];
        if (lvl.rgba.empty() || lvl.rgba.data() == nullptr) {
            return E_INVALIDARG;
        }
        subresources[i].pSysMem = lvl.rgba.data();
        subresources[i].SysMemPitch = static_cast<UINT>(lvl.rowPitch);
        subresources[i].SysMemSlicePitch = static_cast<UINT>(lvl.slicePitch);
    }

    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = static_cast<UINT>(plan.width);
    texDesc.Height = static_cast<UINT>(plan.height);
    texDesc.MipLevels = static_cast<UINT>(plan.levels.size());
    texDesc.ArraySize = 1u;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1u;
    texDesc.SampleDesc.Quality = 0u;
    texDesc.Usage = D3D11_USAGE_IMMUTABLE;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    texDesc.CPUAccessFlags = 0u;
    texDesc.MiscFlags = 0u;

    ComRef<ID3D11Texture2D> texture;
    HRESULT hr = device->CreateTexture2D(&texDesc, subresources.data(), texture.put());
    if (FAILED(hr)) {
        return hr;
    }
    if (!texture) {
        return E_FAIL;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0u;
    srvDesc.Texture2D.MipLevels = static_cast<UINT>(plan.levels.size());

    ComRef<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(texture.get(), &srvDesc, srv.put());
    if (FAILED(hr)) {
        return hr;
    }
    if (!srv) {
        return E_FAIL;
    }

    outSrv = std::move(srv);
    return S_OK;
}

} // namespace d3d11
} // namespace pp
