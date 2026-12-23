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

#include "core/texture_upload.hpp"
#include "renderer/d3d11.hpp"

namespace pp {
namespace d3d11 {

// Creates an immutable DXGI_FORMAT_R8G8B8A8_UNORM 2D texture and explicit
// matching Texture2D shader resource view from a CPU-validated upload plan.
// Requires a caller-supplied device at feature level >= 11.0, preserves outSrv
// on any failure, and returns HRESULT without leaking or throwing.
HRESULT createTexture2DSrv(ID3D11Device* device,
                           const TextureUploadPlan& plan,
                           ComRef<ID3D11ShaderResourceView>& outSrv) noexcept;

} // namespace d3d11
} // namespace pp
