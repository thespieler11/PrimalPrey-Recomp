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
#include <dxgi.h>
#include "core/scene.hpp"
#include "core/boundary_fog.hpp"
#include "renderer/sky_faces.hpp"
#include "renderer/modern_graphics.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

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

// Opt-in additive far-clip seam guard for boundary-fog rendering when stock farClip < fogEnd.
// Disabled by default so existing callers and non-guarded modes stay bit-for-bit unchanged.
// When enabled and active (viewFog.farClip < viewFog.fog.end), PSBoundaryScene applies a
// smooth C2 quintic protective fade from stock linear fog to full fog color over
// [guardStart, guardEnd] strictly ahead of viewFog.farClip without altering stock linear fog
// parameters, farClip, or camera geometry.
struct BoundaryFarClipGuard {
    bool enabled = false;
    // Normalized fraction of viewFog.farClip over which the protective fade ramps from 0 to 1
    // immediately ahead of guardEnd (must be finite and in (0, 1) when enabled).
    float fadeBandFraction = 0.20f;
    // Normalized safety margin below viewFog.farClip where the guard reaches full 1.0 fog
    // opacity so fragments near the clip boundary match fog color without a seam
    // (must be finite and in [0, 1) with fadeBandFraction + clipMarginFraction < 1 when enabled).
    float clipMarginFraction = 0.02f;
};

struct ResolvedBoundaryFarClipGuard {
    bool active = false;
    float guardStart = 0.f;
    float guardEnd = 0.f;
    float invGuardRange = 0.f;
};

inline bool isValidBoundaryFarClipGuard(const BoundaryFarClipGuard& guard) noexcept {
    if (!guard.enabled) {
        return true;
    }
    if (!std::isfinite(guard.fadeBandFraction) || !std::isfinite(guard.clipMarginFraction)) {
        return false;
    }
    if (!(guard.fadeBandFraction > 0.f) || !(guard.fadeBandFraction < 1.f)) {
        return false;
    }
    if (guard.clipMarginFraction < 0.f || !(guard.clipMarginFraction < 1.f)) {
        return false;
    }
    const double sum = static_cast<double>(guard.fadeBandFraction) +
                       static_cast<double>(guard.clipMarginFraction);
    return std::isfinite(sum) && sum < 1.0;
}

inline bool resolveBoundaryFarClipGuard(const BoundaryFarClipGuard& guard,
                                        float farClip,
                                        float fogEnd,
                                        ResolvedBoundaryFarClipGuard& out) noexcept {
    out = ResolvedBoundaryFarClipGuard{};
    if (!isValidBoundaryFarClipGuard(guard)) {
        return false;
    }
    if (!guard.enabled) {
        return true;
    }
    if (!std::isfinite(farClip) || !(farClip > 0.f) || !std::isfinite(fogEnd)) {
        return false;
    }
    // Additive seam guard activates ONLY when stock farClip < fogEnd.
    if (!(farClip < fogEnd)) {
        return true;
    }
    const double farD = static_cast<double>(farClip);
    const double marginFrac = static_cast<double>(guard.clipMarginFraction);
    const double bandFrac = static_cast<double>(guard.fadeBandFraction);
    const double endD = farD * (1.0 - marginFrac);
    const double startD = farD * (1.0 - marginFrac - bandFrac);
    const float guardEnd = static_cast<float>(endD);
    const float guardStart = static_cast<float>(startD);
    if (!std::isfinite(guardStart) || !std::isfinite(guardEnd) ||
        guardStart < 0.f || !(guardEnd > guardStart)) {
        return false;
    }
    const float range = guardEnd - guardStart;
    const float invRange = (range > 0.f) ? (1.f / range) : 0.f;
    if (!std::isfinite(range) || !(range > 0.f) || !std::isfinite(invRange) || !(invRange > 0.f)) {
        return false;
    }
    out.active = true;
    out.guardStart = guardStart;
    out.guardEnd = guardEnd;
    out.invGuardRange = invRange;
    return true;
}

enum class BoundaryFogRangePolicy : std::uint8_t {
    RespectPolicyConstraint = 0, // Default: honor BoundaryFogPolicy::viewConfig().farClipConstraint (preserves explicit independent legacy stock farClip < fogEnd behavior)
    EnforceMandatoryClamp = 1,   // Real-map production policy: enforce fogEnd <= farClip via clampBoundaryFogRange before view-fog interpolation
};

inline bool isValidBoundaryFogRangePolicy(BoundaryFogRangePolicy policy) noexcept {
    return policy == BoundaryFogRangePolicy::RespectPolicyConstraint ||
           policy == BoundaryFogRangePolicy::EnforceMandatoryClamp;
}

enum class BlendMode : std::uint8_t {
    Standard = 0, // Default: BlendEnable=FALSE for Opaque/AlphaTest; SrcAlpha/InvSrcAlpha for AlphaBlend/AlphaTestAndBlend
    Additive = 1, // Explicit One/One additive blend for AlphaBlend/AlphaTestAndBlend (preserves alpha test clip on AlphaTestAndBlend; attenuates source RGB toward black under fog)
};

inline bool isValidBlendMode(BlendMode mode) noexcept {
    return mode == BlendMode::Standard || mode == BlendMode::Additive;
}

struct OffscreenPassTarget {
    ID3D11RenderTargetView* colorTarget = nullptr;
    ID3D11DepthStencilView* depthTarget = nullptr; // required unless DepthMode::Disabled
    Viewport viewport{};
    const pp::BoundaryFogPolicy* boundaryFog = nullptr;
    pp::BoundaryPoint2D cameraXZ{};
    BoundaryFarClipGuard farClipGuard{};
    BoundaryFogRangePolicy boundaryFogRangePolicy =
        BoundaryFogRangePolicy::RespectPolicyConstraint;
};

// Five-face textured skybox pass descriptor for D3D11Renderer::drawBoundarySkybox.
// Face SRVs are indexed in stock load order (pp::skyFaceIndex(pp::SkyFace)):
//   [0]=Front (+Z), [1]=Left (-X), [2]=Back (-Z), [3]=Right (+X), [4]=Top (+Y).
// Any face SRV may be nullptr; missing faces and the open -Y bottom preserve the
// existing boundary sky fallback (drawBoundarySky with fallbackZenith).
struct BoundarySkyboxParams {
    std::array<ID3D11ShaderResourceView*, pp::kSkyFaceCount> faceSrvs{};
    pp::SkyCameraBasis cameraBasis{};
    float verticalFovRadians = 0.f;
    float aspectRatio = 0.f;
    std::array<float, 3> fallbackZenith{};
    pp::SkyUvBounds uvBounds = pp::kSkyUvUnit;
    // Smooth horizon mist fade band in sin(elevation) above dir.y == 0 (in [0, 1]).
    // At or below dir.y == 0 the skybox matches boundary fog color seamlessly; above
    // horizonFadeSin it renders the face texture weighted by boundary view blendFactor.
    float horizonFadeSin = 0.08f;
};

// Offscreen-only D3D11 renderer requiring caller-owned device, immediate context,
// render target/depth views, and texture SRVs. Performs no device, window, or swapchain creation.
// State contract: accepted draw calls own immediate-context pipeline state (IA, VS/HS/DS/GS,
// RS, PS, OM, and predication). After validation succeeds, each accepted draw path clears
// inherited D3D11 predication via SetPredication(nullptr, FALSE) so caller-bound predicates
// cannot silently suppress output, and leaves predication cleared on return; rejected calls
// return before binding pipeline state and do not modify predication.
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

    // Opt-in CPU timing and byte accounting for successful dynamic vertex/index buffer
    // uploads (Map through memcpy and Unmap, excluding allocation and readback).
    // Disabled by default with zero clock reads. Calling setUploadTiming resets both counters.
    void setUploadTiming(bool enabled) noexcept;
    std::uint64_t uploadNanoseconds() const noexcept { return uploadNanoseconds_; }
    std::uint64_t uploadBytes() const noexcept { return uploadBytes_; }

    // Ports SD3D6Parser::vtable[135]/[136] (0x005131F0..0x005132A0, vt=0x005C4AE4):
    // applies the original binary (0.0f, 1.0f, 0.0f) night-vision scene RGB tint via
    // kBatchFlagNightVision on submitted scene and water batches (mirroring [this+0x472f9]).
    void setNightVisionActive(bool active) noexcept { nightVisionActive_ = active; }
    bool nightVisionActive() const noexcept {
        return nightVisionActive_ || !nightVisionEffectHandles_.empty();
    }
    // Thermal vision (T): dark purple-blue world, fiery actor batches, dark sky.
    void setThermalVisionActive(bool active) noexcept { thermalVisionActive_ = active; }
    bool thermalVisionActive() const noexcept { return thermalVisionActive_; }
    // Marks subsequent submitBatch calls as animated actor (dinosaur) batches.
    void setActorBatchSubmission(bool active) noexcept { actorBatchSubmission_ = active; }
    // Dynamic handle table for SD3D6Parser::vtable[135] (+0x21c) / vtable[136] (+0x220):
    // returns a unique non-negative handle when activating, and removes it when deactivating.
    std::int32_t activateNightVisionEffect() {
        std::int32_t candidate = nextNightVisionEffectHandle_;
        for (;;) {
            if (candidate < 0) {
                candidate = 0;
            }
            bool exists = false;
            for (const std::int32_t existing : nightVisionEffectHandles_) {
                if (existing == candidate) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                break;
            }
            ++candidate;
        }
        nextNightVisionEffectHandle_ = (candidate == 2147483647) ? 0 : (candidate + 1);
        nightVisionEffectHandles_.push_back(candidate);
        return candidate;
    }
    bool deactivateNightVisionEffect(std::int32_t handle) noexcept {
        if (handle < 0) {
            return false;
        }
        for (std::size_t i = 0u; i < nightVisionEffectHandles_.size(); ++i) {
            if (nightVisionEffectHandles_[i] == handle) {
                nightVisionEffectHandles_.erase(
                    nightVisionEffectHandles_.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        }
        return false;
    }
    std::size_t activeNightVisionEffectCount() const noexcept {
        return nightVisionEffectHandles_.size();
    }

    // ---- Modern graphics options (MSAA is handled by the host; these cover
    // anisotropic filtering, dynamic shadow mapping and reflections). ----
    // Creates (or recreates) the directional shadow map. Returns S_OK when ready.
    HRESULT ensureShadowMap(UINT size = 2048u) noexcept;
    // Binds the shadow map as depth target and clears it. Scene draws must be re-bound afterwards.
    HRESULT beginShadowPass() noexcept;
    // Depth-only caster draw from the light (uses batch world + alpha test state).
    HRESULT submitShadowCaster(const DrawBatch& batch, ID3D11ShaderResourceView* textureSrv) noexcept;
    void endShadowPass() noexcept;
    bool shadowMapReady() const noexcept { return shadowDsv_ && shadowSrv_; }
    void clearStaticGeometryCache() noexcept { staticGeoCache_.clear(); }
    ID3D11Device* devicePtr() const noexcept { return device_.get(); }
    ID3D11DeviceContext* contextPtr() const noexcept { return context_.get(); }

private:
    HRESULT bindModernGraphics(const DrawBatch& batch, bool waterPass) noexcept;
    HRESULT ensureModernResources() noexcept;

public:

    // Single textured, depth-tested, fogged indexed submission with explicit state boundaries.
    // Rejects invalid batches, unbound textures, invalid/contradictory blend modes, or missing
    // required surfaces before upload. For non-commutative standard alpha-blended placed models
    // (BatchSourceKind::Model with AlphaBlend or AlphaTestAndBlend under BlendMode::Standard),
    // multi-triangle batches are stably sorted back-to-front in camera space (world * viewProjection)
    // prior to index upload without mutating the caller's DrawBatch. ZoneTerrain, Custom, Opaque,
    // AlphaTest, and commutative BlendMode::Additive batches preserve exact caller index order.
    HRESULT submitBatch(const OffscreenPassTarget& target,
                        const DrawBatch& batch,
                        ID3D11ShaderResourceView* textureSrv,
                        BlendMode blendMode = BlendMode::Standard) noexcept;

    // Explicit stateless depth-aware water submission using a caller-owned opaque-terrain
    // depth SRV (Texture2D<float>). Writes depth only for fully opaque water pixels
    // (never for partial-alpha shoreline pixels), or performs read-only depth testing when
    // DepthMode::ReadOnly is requested. Retains no pass state or caller resource pointers.
    HRESULT submitWaterBatch(const OffscreenPassTarget& target,
                             const DrawBatch& batch,
                             ID3D11ShaderResourceView* textureSrv,
                             ID3D11ShaderResourceView* sceneDepthSrv,
                             float fadeDepth) noexcept;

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

    // Five-face textured boundary skybox pass intended before terrain submission.
    // Draws the existing boundary sky fallback first (preserving fallback for missing faces
    // and the open -Y bottom), then renders each non-null face quad built by
    // pp::buildFiveFaceSkybox in pp::kStockSkyDrawOrder using params.cameraBasis,
    // params.verticalFovRadians, and params.aspectRatio with depth disabled (no depth test
    // or depth writes) and boundary view blendFactor fogging. Rejects uninitialized state
    // (E_UNEXPECTED) or invalid targets/policies/camera/SRVs before any draws.
    HRESULT drawBoundarySkybox(const OffscreenPassTarget& target,
                               const BoundarySkyboxParams& params) noexcept;

private:
    struct TransparentTriangleSortEntry {
        double depth = 0.0;
        std::uint32_t firstIndex = 0u;
    };

    struct SkyboxGeometryCacheKey {
        pp::SkyUvBounds uvBounds{};
        std::uint8_t activeFaceMask = 0u;
        bool valid = false;
    };

    HRESULT ensureDynamicBuffer(ComRef<ID3D11Buffer>& buffer,
                                std::size_t& capacityBytes,
                                std::size_t requiredBytes,
                                UINT bindFlags) noexcept;
    HRESULT uploadDynamicBuffer(ID3D11Buffer* buffer,
                                const void* data,
                                std::size_t byteCount,
                                bool recordUploadTiming = false) noexcept;
    HRESULT ensureBoundaryEdgeBuffer(std::size_t requiredEdges) noexcept;
    HRESULT prepareSortedTransparentModelIndices(
        const DrawBatch& batch,
        const std::uint32_t*& outIndicesPtr) noexcept;

    bool initialized_ = false;
    D3D_FEATURE_LEVEL featureLevel_ = D3D_FEATURE_LEVEL_9_1;
    std::string lastError_;

    ComRef<ID3D11Device> device_;
    ComRef<ID3D11DeviceContext> context_;
    ComRef<ID3D11VertexShader> vertexShader_;
    ComRef<ID3D11PixelShader> pixelShader_;
    ComRef<ID3D11VertexShader> boundaryVertexShader_;
    ComRef<ID3D11PixelShader> boundaryPixelShader_;
    ComRef<ID3D11VertexShader> waterVertexShader_;
    ComRef<ID3D11PixelShader> waterPixelShader_;
    ComRef<ID3D11PixelShader> boundaryWaterPixelShader_;
    ComRef<ID3D11VertexShader> skyVertexShader_;
    ComRef<ID3D11PixelShader> skyPixelShader_;
    ComRef<ID3D11VertexShader> skyboxVertexShader_;
    ComRef<ID3D11PixelShader> skyboxPixelShader_;
    ComRef<ID3D11InputLayout> inputLayout_;
    ComRef<ID3D11InputLayout> skyboxInputLayout_;
    ComRef<ID3D11Buffer> constantBuffer_;
    ComRef<ID3D11Buffer> boundaryConstantBuffer_;
    ComRef<ID3D11Buffer> waterConstantBuffer_;
    ComRef<ID3D11Buffer> skyConstantBuffer_;
    ComRef<ID3D11Buffer> skyboxConstantBuffer_;
    ComRef<ID3D11Buffer> boundaryEdgeBuffer_;
    ComRef<ID3D11ShaderResourceView> boundaryEdgeSrv_;
    ComRef<ID3D11Buffer> vertexBuffer_;
    ComRef<ID3D11Buffer> indexBuffer_;
    ComRef<ID3D11Buffer> skyboxVertexBuffer_;
    ComRef<ID3D11Buffer> skyboxIndexBuffer_;
    std::size_t vertexCapacityBytes_ = 0u;
    std::size_t indexCapacityBytes_ = 0u;
    std::size_t skyboxVertexCapacityBytes_ = 0u;
    std::size_t skyboxIndexCapacityBytes_ = 0u;
    SkyboxGeometryCacheKey skyboxGeometryCache_{};
    std::size_t boundaryEdgeCapacity_ = 0u;
    bool uploadTimingEnabled_ = false;
    bool nightVisionActive_ = false;
    bool thermalVisionActive_ = false;
    bool actorBatchSubmission_ = false;
    std::int32_t nextNightVisionEffectHandle_ = 0;
    std::vector<std::int32_t> nightVisionEffectHandles_;
    std::uint64_t uploadNanoseconds_ = 0u;
    std::uint64_t uploadBytes_ = 0u;
    struct StaticGpuGeometry {
        ComRef<ID3D11Buffer> vb;
        ComRef<ID3D11Buffer> ib;
        std::size_t vertexCount = 0u;
        std::size_t indexCount = 0u;
    };
    HRESULT getOrCreateStaticGeometry(const DrawBatch& batch,
                                      ID3D11Buffer*& outVb,
                                      ID3D11Buffer*& outIb) noexcept;
    std::unordered_map<std::uint64_t, StaticGpuGeometry> staticGeoCache_;
    std::vector<TransparentTriangleSortEntry> transparentTriangleScratch_;
    std::vector<std::uint32_t> sortedIndicesScratch_;

    // Indexed by (addressU * 4 + addressV * 2 + filter).
    std::array<ComRef<ID3D11SamplerState>, 8> samplers_;
    // Anisotropic samplers [level 0=4x,1=8x,2=16x][addressU * 2 + addressV]; created lazily.
    std::array<ComRef<ID3D11SamplerState>, 12> anisoSamplers_;
    ComRef<ID3D11Buffer> modernConstantBuffer_;
    ComRef<ID3D11SamplerState> shadowSampler_;
    ComRef<ID3D11VertexShader> shadowVertexShader_;
    ComRef<ID3D11PixelShader> shadowPixelShader_;
    ComRef<ID3D11Texture2D> shadowTexture_;
    ComRef<ID3D11DepthStencilView> shadowDsv_;
    ComRef<ID3D11ShaderResourceView> shadowSrv_;
    ComRef<ID3D11RasterizerState> shadowRasterizer_;
    UINT shadowSize_ = 0u;
    // Indexed by DepthMode (ReadWrite, ReadOnly, Disabled).
    std::array<ComRef<ID3D11DepthStencilState>, 3> depthStates_;
    // Indexed by blend slot (0 = Opaque, 1 = Standard SrcAlpha/InvSrcAlpha, 2 = Additive One/One).
    std::array<ComRef<ID3D11BlendState>, 3> blendStates_;
    // Indexed by (cull * 2 + frontCounterClockwise).
    std::array<ComRef<ID3D11RasterizerState>, 6> rasterizerStates_;
};

// Strict reusable production submission wrapper over D3D11Renderer.
// Enforces mandatory clamped boundary fog (BoundaryFogRangePolicy::EnforceMandatoryClamp,
// BoundaryFarClipConstraint::AtLeastFogEnd, fogEnd <= farClip) across terrain, water, and sky
// draws, rejects null-policy draws when legacy batch fog is enabled, and permits unfogged
// overview draws (boundaryFog == nullptr && !batch.fog.enabled). Leaves base D3D11Renderer
// untouched for explicitly independent generic/stock-oracle callers and tests.
class ProductionD3D11Submitter {
public:
    ProductionD3D11Submitter() noexcept = default;
    ~ProductionD3D11Submitter() noexcept = default;

    ProductionD3D11Submitter(const ProductionD3D11Submitter&) = delete;
    ProductionD3D11Submitter& operator=(const ProductionD3D11Submitter&) = delete;
    ProductionD3D11Submitter(ProductionD3D11Submitter&&) = delete;
    ProductionD3D11Submitter& operator=(ProductionD3D11Submitter&&) = delete;

    HRESULT initialize(ID3D11Device* device, ID3D11DeviceContext* immediateContext) noexcept;
    void reset() noexcept;

    bool isInitialized() const noexcept { return renderer_.isInitialized(); }
    D3D_FEATURE_LEVEL featureLevel() const noexcept { return renderer_.featureLevel(); }
    const std::string& lastError() const noexcept;

    void setNightVisionActive(bool active) noexcept { renderer_.setNightVisionActive(active); }
    bool nightVisionActive() const noexcept { return renderer_.nightVisionActive(); }
    void setThermalVisionActive(bool active) noexcept { renderer_.setThermalVisionActive(active); }
    bool thermalVisionActive() const noexcept { return renderer_.thermalVisionActive(); }
    void setActorBatchSubmission(bool active) noexcept { renderer_.setActorBatchSubmission(active); }
    std::int32_t activateNightVisionEffect() { return renderer_.activateNightVisionEffect(); }
    bool deactivateNightVisionEffect(std::int32_t handle) noexcept {
        return renderer_.deactivateNightVisionEffect(handle);
    }
    std::size_t activeNightVisionEffectCount() const noexcept {
        return renderer_.activeNightVisionEffectCount();
    }

    HRESULT ensureShadowMap(UINT size = 2048u) noexcept;
    HRESULT beginShadowPass() noexcept;
    HRESULT submitShadowCaster(const DrawBatch& batch, ID3D11ShaderResourceView* textureSrv) noexcept;
    void endShadowPass() noexcept;
    bool shadowMapReady() const noexcept { return renderer_.shadowMapReady(); }
    void clearStaticGeometryCache() noexcept { renderer_.clearStaticGeometryCache(); }
    ID3D11Device* devicePtr() const noexcept { return renderer_.devicePtr(); }
    ID3D11DeviceContext* contextPtr() const noexcept { return renderer_.contextPtr(); }

    HRESULT submitBatch(const OffscreenPassTarget& target,
                        const DrawBatch& batch,
                        ID3D11ShaderResourceView* textureSrv,
                        BlendMode blendMode = BlendMode::Standard) noexcept;

    HRESULT submitWaterBatch(const OffscreenPassTarget& target,
                             const DrawBatch& batch,
                             ID3D11ShaderResourceView* textureSrv,
                             ID3D11ShaderResourceView* sceneDepthSrv,
                             float fadeDepth) noexcept;

    HRESULT drawBoundarySky(const OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float horizonY = 0.5f) noexcept;

    HRESULT drawBoundarySky(const OffscreenPassTarget& target,
                            const std::array<float, 3>& zenith,
                            float pitchRadians,
                            float verticalFovRadians) noexcept;

    HRESULT drawBoundarySkybox(const OffscreenPassTarget& target,
                               const BoundarySkyboxParams& params) noexcept;

private:
    void setError(const char* message) noexcept;
    HRESULT validateProductionTarget(const OffscreenPassTarget& target,
                                     bool requireBoundaryFog,
                                     bool legacyBatchFogEnabled) noexcept;

    D3D11Renderer renderer_;
    std::string lastError_;
};

// Shared D3D11 device/context creation helper (feature level >= 11_0),
// trying hardware first and optionally falling back to WARP software rasterizer.
HRESULT createD3D11Device(ComRef<ID3D11Device>& outDevice,
                          ComRef<ID3D11DeviceContext>& outContext,
                          D3D_FEATURE_LEVEL& outFeatureLevel,
                          bool allowWarpFallback = true,
                          std::string* outError = nullptr) noexcept;

// Owns a DXGI swap chain (or offscreen Texture2D target for headless tests),
// back-buffer RTV, depth-stencil Texture2D/DSV, and viewport with resize handling.
// Designed to feed OffscreenPassTarget directly into ProductionD3D11Submitter
// or D3D11Renderer without altering their existing offscreen contracts.
class SwapChainTarget {
public:
    SwapChainTarget() noexcept = default;
    ~SwapChainTarget() noexcept;

    SwapChainTarget(const SwapChainTarget&) = delete;
    SwapChainTarget& operator=(const SwapChainTarget&) = delete;
    SwapChainTarget(SwapChainTarget&&) = delete;
    SwapChainTarget& operator=(SwapChainTarget&&) = delete;

    // Creates a windowed DXGI swap chain bound to hwnd plus matching back-buffer RTV & DSV.
    HRESULT initialize(ID3D11Device* device,
                       ID3D11DeviceContext* immediateContext,
                       HWND hwnd,
                       UINT width,
                       UINT height,
                       DXGI_FORMAT backBufferFormat = DXGI_FORMAT_B8G8R8A8_UNORM,
                       DXGI_FORMAT depthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT) noexcept;

    // Creates an offscreen color Texture2D + RTV + depth Texture2D + DSV supporting the
    // exact same resize/beginFrame/passTarget/present lifecycle with no HWND or swap chain.
    HRESULT initializeOffscreen(ID3D11Device* device,
                                ID3D11DeviceContext* immediateContext,
                                UINT width,
                                UINT height,
                                DXGI_FORMAT backBufferFormat = DXGI_FORMAT_B8G8R8A8_UNORM,
                                DXGI_FORMAT depthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT) noexcept;

    // Resizes the swap chain (or offscreen target) and recreates RTV/DSV/viewport.
    // Returns S_FALSE without mutating resources when width == 0 or height == 0 (minimized).
    HRESULT resize(UINT width, UINT height) noexcept;

    // Clears color/depth/stencil and binds RTV + DSV + viewport on the immediate context.
    HRESULT beginFrame(const std::array<float, 4>& clearColor,
                       float clearDepth = 1.0f,
                       std::uint8_t clearStencil = 0u) noexcept;

    // Presents the swap chain back buffer (no-op returning S_OK in offscreen mode).
    HRESULT present(UINT syncInterval = 1u, UINT flags = 0u) noexcept;

    // Releases all swap chain, target, view, and device references cleanly.
    void reset() noexcept;

    // Populates an OffscreenPassTarget pointing at this target's RTV/DSV/viewport.
    OffscreenPassTarget passTarget(
        const pp::BoundaryFogPolicy* boundaryFog = nullptr,
        pp::BoundaryPoint2D cameraXZ = {},
        BoundaryFogRangePolicy rangePolicy = BoundaryFogRangePolicy::EnforceMandatoryClamp,
        BoundaryFarClipGuard farClipGuard = {}) const noexcept;

    bool isInitialized() const noexcept { return initialized_; }
    bool isOffscreen() const noexcept { return offscreen_; }
    UINT width() const noexcept { return width_; }
    UINT height() const noexcept { return height_; }
    std::uint64_t frameCount() const noexcept { return frameCount_; }
    DXGI_FORMAT backBufferFormat() const noexcept { return backBufferFormat_; }
    DXGI_FORMAT depthFormat() const noexcept { return depthFormat_; }
    Viewport viewport() const noexcept { return viewport_; }
    IDXGISwapChain* swapChain() const noexcept { return swapChain_.get(); }
    ID3D11Texture2D* colorTexture() const noexcept { return colorTexture_.get(); }
    ID3D11RenderTargetView* rtv() const noexcept { return rtv_.get(); }
    ID3D11DepthStencilView* dsv() const noexcept { return dsv_.get(); }
    const std::string& lastError() const noexcept { return lastError_; }

private:
    HRESULT createColorAndDepthViews() noexcept;
    void releaseSizeDependentViews() noexcept;
    void setError(const char* message) noexcept;
    void updateViewport() noexcept;

    bool initialized_ = false;
    bool offscreen_ = false;
    UINT width_ = 0u;
    UINT height_ = 0u;
    std::uint64_t frameCount_ = 0u;
    DXGI_FORMAT backBufferFormat_ = DXGI_FORMAT_B8G8R8A8_UNORM;
    DXGI_FORMAT depthFormat_ = DXGI_FORMAT_D24_UNORM_S8_UINT;
    Viewport viewport_{};
    std::string lastError_;

    ComRef<ID3D11Device> device_;
    ComRef<ID3D11DeviceContext> context_;
    ComRef<IDXGISwapChain> swapChain_;
    ComRef<ID3D11Texture2D> colorTexture_;
    ComRef<ID3D11RenderTargetView> rtv_;
    ComRef<ID3D11Texture2D> depthTexture_;
    ComRef<ID3D11DepthStencilView> dsv_;
};

} // namespace d3d11
} // namespace pp
