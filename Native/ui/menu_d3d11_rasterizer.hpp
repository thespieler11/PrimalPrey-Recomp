#pragma once

// Menu D3D11 rasterizer for W3 (UiDrawList -> D3D11 quads + bitmap text).
//
// Integration contract for W1 (Native/main.cpp or live_subsystem_hooks.hpp):
//   pp::ui::MenuD3D11Rasterizer menuRasterizer;
//   menuRasterizer.initialize(device);
//   // Each frame when not in LiveHunt (or when pause/settings overlay is open):
//   menuRasterizer.render(context, backBufferRtv, viewportW, viewportH, drawList);
//
// Renders every UiPrimitiveKind (FilledRect, StrokedRect, Text, SliderBar,
// Badge, ImageQuad) in a single draw call using a self-contained 128x64 RGBA8
// atlas (5x7 ASCII bitmap font + solid white texel block) with straight alpha
// blending, depth disabled, cull disabled, and full D3D11 state save/restore.

#include "ui/authentic_menu_assets.hpp"
#include "ui/live_menu_integration.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32) && defined(_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#endif

namespace pp::ui {

inline constexpr std::uint32_t kMenuAtlasWidth = 128u;
inline constexpr std::uint32_t kMenuAtlasHeight = 64u;

struct MenuRasterVertex {
    float x = 0.0f; // NDC X [-1, 1]
    float y = 0.0f; // NDC Y [-1, 1] (+Y up)
    float u = 0.0f;
    float v = 0.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct MenuRasterBatch {
    float viewportW = 1280.0f;
    float viewportH = 720.0f;
    std::size_t quadCount = 0u;
    std::size_t textGlyphCount = 0u;
    std::vector<MenuRasterVertex> vertices; // 6 vertices per quad (triangle list)
};

// Generates the 128x64 RGBA8 font+solid atlas (16x6 grid of 6x8 cells for
// ASCII 32..126 plus a solid white block at (120..127, 56..63)).
std::vector<std::uint8_t> buildMenuAtlasRgba8();

// Pure portable converter translating a UiDrawList into NDC triangle-list
// vertices referencing buildMenuAtlasRgba8(). Safe to call headlessly on any OS.
MenuRasterBatch buildMenuRasterBatch(const UiDrawList& drawList,
                                     float viewportW,
                                     float viewportH);

inline MenuRasterBatch buildMenuRasterBatch(const UiDrawList& drawList) {
    return buildMenuRasterBatch(drawList, drawList.viewportW, drawList.viewportH);
}

#if defined(_WIN32) && defined(_WIN64)

class MenuD3D11Rasterizer {
public:
    MenuD3D11Rasterizer() noexcept = default;
    ~MenuD3D11Rasterizer() noexcept;

    MenuD3D11Rasterizer(const MenuD3D11Rasterizer&) = delete;
    MenuD3D11Rasterizer& operator=(const MenuD3D11Rasterizer&) = delete;

    HRESULT initialize(ID3D11Device* device) noexcept;
    void shutdown() noexcept;

    // Optional override for Home\2d art\Interface\. If unset, discoverInterfaceRoot()
    // is called during initialize().
    void setInterfaceRoot(std::filesystem::path root);
    const std::filesystem::path& interfaceRoot() const noexcept { return assetCache_.interfaceRoot(); }
    bool hasAuthenticAssets() const noexcept { return assetCache_.hasInterfaceRoot(); }
    std::size_t cachedTextureCount() const noexcept { return srvCache_.size(); }

    bool isInitialized() const noexcept { return initialized_; }

    HRESULT render(ID3D11DeviceContext* context,
                   ID3D11RenderTargetView* rtv,
                   const UiDrawList& drawList) noexcept {
        return render(context, rtv, drawList.viewportW, drawList.viewportH, drawList);
    }

    HRESULT render(ID3D11DeviceContext* context,
                   ID3D11RenderTargetView* rtv,
                   float viewportWidth,
                   float viewportHeight,
                   const UiDrawList& drawList) noexcept;

    std::size_t lastVertexCount() const noexcept { return lastVertexCount_; }
    std::size_t lastQuadCount() const noexcept { return lastQuadCount_; }
    std::size_t lastTextGlyphCount() const noexcept { return lastTextGlyphCount_; }
    std::size_t lastDrawCallCount() const noexcept { return lastDrawCallCount_; }
    const std::string& lastError() const noexcept { return lastError_; }

private:
    struct CachedTexture {
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        std::uint32_t width = 0u;
        std::uint32_t height = 0u;
    };

    HRESULT ensureVertexBuffer(ID3D11Device* device, std::size_t vertexCount) noexcept;
    ID3D11ShaderResourceView* getOrUploadTexture(const std::string& cacheKey,
                                                 const DecodedImageRgba8& image) noexcept;
    ID3D11ShaderResourceView* getOrLoadImageSrv(std::string_view assetKey) noexcept;
    ID3D11ShaderResourceView* getOrLoadFontSrv(const AuthenticBitmapFont& font) noexcept;
    void releaseTextureCache() noexcept;
    void setError(const char* message) noexcept;

    AuthenticMenuAssetCache assetCache_;
    std::unordered_map<std::string, CachedTexture> srvCache_;
    ID3D11SamplerState* linearSamplerState_ = nullptr;

    bool initialized_ = false;
    ID3D11Device* device_ = nullptr; // non-owning; released? AddRef'd for safety
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    ID3D11InputLayout* inputLayout_ = nullptr;
    ID3D11BlendState* blendState_ = nullptr;
    ID3D11DepthStencilState* depthState_ = nullptr;
    ID3D11RasterizerState* rasterState_ = nullptr;
    ID3D11SamplerState* samplerState_ = nullptr;
    ID3D11Texture2D* atlasTex_ = nullptr;
    ID3D11ShaderResourceView* atlasSrv_ = nullptr;
    ID3D11Buffer* vertexBuffer_ = nullptr;
    std::size_t vertexBufferCapacity_ = 0u;

    std::size_t lastVertexCount_ = 0u;
    std::size_t lastQuadCount_ = 0u;
    std::size_t lastTextGlyphCount_ = 0u;
    std::size_t lastDrawCallCount_ = 0u;
    std::string lastError_;
};

#endif // _WIN32 && _WIN64

} // namespace pp::ui
