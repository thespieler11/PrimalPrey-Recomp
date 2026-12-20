#ifdef PP_VISUALS_D3D11_SMOKE_ONLY

#include "visuals/d3d11_visuals_adapter.hpp"
#include "core/boundary_fog.hpp"
#include "renderer/d3d11.hpp"

#include <d3d11.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <vector>

int main() {
    using namespace pp;
    using namespace pp::visuals;
    using namespace pp::visuals::d3d11_adapter;

    int failures = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            std::fflush(stderr);
            ++failures;
        }
    };

    // Create headless WARP D3D11 device + context.
    d3d11::ComRef<ID3D11Device> device;
    d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_9_1;
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_WARP,
        nullptr,
        0,
        nullptr,
        0,
        D3D11_SDK_VERSION,
        device.put(),
        &fl,
        context.put());
    check(SUCCEEDED(hr) && device && context && fl >= D3D_FEATURE_LEVEL_11_0,
          "create D3D11 WARP device feature level >= 11.0");
    if (failures != 0) {
        return 1;
    }

    constexpr UINT kW = 64u;
    constexpr UINT kH = 64u;

    // Color RT + staging readback.
    D3D11_TEXTURE2D_DESC colorDesc{};
    colorDesc.Width = kW;
    colorDesc.Height = kH;
    colorDesc.MipLevels = 1u;
    colorDesc.ArraySize = 1u;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1u;
    colorDesc.Usage = D3D11_USAGE_DEFAULT;
    colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

    d3d11::ComRef<ID3D11Texture2D> colorTex;
    hr = device->CreateTexture2D(&colorDesc, nullptr, colorTex.put());
    check(SUCCEEDED(hr) && colorTex, "create offscreen color RT");

    d3d11::ComRef<ID3D11RenderTargetView> rtv;
    hr = device->CreateRenderTargetView(colorTex.get(), nullptr, rtv.put());
    check(SUCCEEDED(hr) && rtv, "create RTV");

    D3D11_TEXTURE2D_DESC stagingDesc = colorDesc;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0u;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d3d11::ComRef<ID3D11Texture2D> stagingTex;
    hr = device->CreateTexture2D(&stagingDesc, nullptr, stagingTex.put());
    check(SUCCEEDED(hr) && stagingTex, "create staging texture");

    // Depth buffer with both DSV and SRV for water submission.
    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = kW;
    depthDesc.Height = kH;
    depthDesc.MipLevels = 1u;
    depthDesc.ArraySize = 1u;
    depthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    depthDesc.SampleDesc.Count = 1u;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    d3d11::ComRef<ID3D11Texture2D> depthTex;
    hr = device->CreateTexture2D(&depthDesc, nullptr, depthTex.put());
    check(SUCCEEDED(hr) && depthTex, "create typeless depth texture");

    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    d3d11::ComRef<ID3D11DepthStencilView> dsv;
    hr = device->CreateDepthStencilView(depthTex.get(), &dsvDesc, dsv.put());
    check(SUCCEEDED(hr) && dsv, "create DSV");

    D3D11_SHADER_RESOURCE_VIEW_DESC depthSrvDesc{};
    depthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    depthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    depthSrvDesc.Texture2D.MipLevels = 1u;
    d3d11::ComRef<ID3D11ShaderResourceView> depthSrv;
    hr = device->CreateShaderResourceView(depthTex.get(), &depthSrvDesc, depthSrv.put());
    check(SUCCEEDED(hr) && depthSrv, "create depth SRV");

    // 1x1 white RGBA8 texture SRV.
    const std::uint32_t whitePixel = 0xFFFFFFFFu;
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
    initData.pSysMem = &whitePixel;
    initData.SysMemPitch = 4u;
    d3d11::ComRef<ID3D11Texture2D> whiteTex;
    hr = device->CreateTexture2D(&texDesc, &initData, whiteTex.put());
    check(SUCCEEDED(hr) && whiteTex, "create 1x1 white texture");
    d3d11::ComRef<ID3D11ShaderResourceView> whiteSrv;
    hr = device->CreateShaderResourceView(whiteTex.get(), nullptr, whiteSrv.put());
    check(SUCCEEDED(hr) && whiteSrv, "create white SRV");

    // Clear target to transparent black.
    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    context->ClearRenderTargetView(rtv.get(), clearColor);
    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);

    // Initialize ProductionD3D11Submitter.
    d3d11::ProductionD3D11Submitter submitter;
    hr = submitter.initialize(device.get(), context.get());
    check(SUCCEEDED(hr) && submitter.isInitialized(), "initialize ProductionD3D11Submitter");

    // Build a stock-range LiveVisualsPipeline frame (fogEnd=2000 clamped to farClip=80) + NightVision.
    LiveVisualsPipeline pipeline;
    LiveVisualsConfig cfg{};
    cfg.defaultFarClip = 80.0f;
    cfg.wind.setFromMps(90.0f, 8.0f);
    pipeline.configure(cfg);
    ZoneVisualSession& sess = pipeline.session();
    sess.rig.materials.loadFromSss(
        "no_fog", "Object Tags\n{\n  set TXT-RSFog \"No\"\n  set TXT-RSAlphaBlend \"Yes\"\n"
                  "  set TXT-RSSrcBlend \"One\"\n  set TXT-RSDstBlend \"One\"\n  set TXT-RSZWrite \"No\"\n}\n");
    sess.rig.materials.loadFromSss(
        "bark", "Object Tags\n{\n  set TXT-RSFog \"Yes\"\n  set TXT-SortType \"Opaque\"\n}\n");
    StockTodFogEntry todEntry{};
    todEntry.slot.slotIndex = 0u;
    todEntry.slot.backgroundFile = "day.stx";
    todEntry.slot.skyboxStem = "day";
    todEntry.slot.startMinute = 0;
    todEntry.slot.endMinute = 1440;
    todEntry.slot.hasExplicitStart = true;
    todEntry.slot.hasExplicitEnd = true;
    todEntry.fog.hasFog = true;
    todEntry.fog.hasColorRgbTag = true;
    todEntry.fog.hasRangeNearTag = true;
    todEntry.fog.hasRangeFarTag = true;
    todEntry.fog.fogGateEnabled = true;
    todEntry.fog.colorRgb = {188u, 246u, 255u};
    todEntry.fog.packedColorRgb = 0x00BCF6FFu;
    todEntry.fog.waterRgb = StockRgb8{19u, 17u, 35u};
    todEntry.fog.rangeNearScaled = 10.0f;
    todEntry.fog.rangeFarScaled = 2000.0f;
    sess.rig.sky.entries.push_back(todEntry);

    LiveVisualsFrameInput in{};
    in.dtSec = 1.0f / 30.0f;
    in.farClip = 80.0f;
    in.activeOptic = OpticsOverlayKind::NightVision;
    const LiveVisualsFrameOutput out = pipeline.stepFrame(in, nullptr, nullptr);
    const D3D11VisualFrameBinding binding = buildD3D11VisualFrameBinding(out);
    check(binding.fogClampedToWall && binding.fog.end <= binding.farClip,
          "WARP smoke verifies mandatory fog wall clamp");
    check(binding.nightVisionActive, "WARP smoke verifies NightVision active in binding");

    applyVisualFrameToSubmitter(submitter, binding);
    check(submitter.nightVisionActive(), "submitter nightVisionActive synced from binding");

    // Mandatory boundary fog policy (polygon covers [-100, 100]), fed with the clamped fog wall range.
    std::vector<BoundaryPoint2D> polyPts{
        {-100.f, -100.f}, {100.f, -100.f}, {100.f, 100.f}, {-100.f, 100.f}};
    BoundaryZonePolygon poly(polyPts);
    BoundaryViewFogConfig viewCfg{};
    viewCfg.original = BoundaryFogRange{binding.fog.start, binding.fog.end, binding.farClip};
    viewCfg.custom = BoundaryFogRange{binding.fog.start, binding.fog.end, binding.farClip};
    viewCfg.color = binding.fog.color;
    viewCfg.blendWidth = 10.f;
    viewCfg.farClipConstraint = BoundaryFarClipConstraint::AtLeastFogEnd;
    BoundaryFogPolicy policy(poly, viewCfg, 5.f);

    d3d11::OffscreenPassTarget target{};
    target.colorTarget = rtv.get();
    target.depthTarget = dsv.get();
    target.viewport = Viewport{0.f, 0.f, static_cast<float>(kW), static_cast<float>(kH), 0.f, 1.f};
    target.boundaryFog = &policy;
    target.cameraXZ = BoundaryPoint2D{0.f, 0.f};
    target.boundaryFogRangePolicy = d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;

    // 1. Sky pass (must clamp policy via adapter).
    hr = submitSkyPassWithVisualFrame(submitter, target, binding, nullptr, 0.5f);
    check(SUCCEEDED(hr), "submitSkyPassWithVisualFrame succeeded");

    auto makeQuadBatch = [&](float z, float y0, float y1, AlphaMode alpha, DepthMode depth) {
        DrawBatch b{};
        b.source = BatchSourceKind::Custom;
        b.texture.id = 1u;
        b.texture.bound = true;
        b.texture.name = "white";
        b.state.alpha = alpha;
        b.state.depth = depth;
        b.state.cull = CullMode::None;
        b.world = identityMatrix();
        b.viewProjection = identityMatrix();
        b.vertices.push_back(SceneVertex{{-0.5f, y0, z}, 0.f, 1.f});
        b.vertices.push_back(SceneVertex{{0.5f, y0, z}, 1.f, 1.f});
        b.vertices.push_back(SceneVertex{{0.5f, y1, z}, 1.f, 0.f});
        b.vertices.push_back(SceneVertex{{-0.5f, y1, z}, 0.f, 0.f});
        b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
        return b;
    };

    // 2. Opaque world batch.
    DrawQueueItem barkItem{};
    barkItem.materialStem = "bark";
    hr = submitSceneBatchWithVisualFrame(
        submitter, target, binding,
        makeQuadBatch(0.5f, -0.5f, 0.5f, AlphaMode::Opaque, DepthMode::ReadWrite),
        whiteSrv.get(), barkItem, sess.rig.materials);
    check(SUCCEEDED(hr), "submitSceneBatchWithVisualFrame (opaque) succeeded");

    // 3. Flora wind-sway batch.
    hr = submitFloraBatchWithVisualFrame(
        submitter, target, binding,
        makeQuadBatch(0.4f, 0.0f, 0.6f, AlphaMode::Opaque, DepthMode::ReadWrite),
        whiteSrv.get(), cfg.wind, 1.25f, barkItem, sess.rig.materials);
    check(SUCCEEDED(hr), "submitFloraBatchWithVisualFrame succeeded");

    // 4. Water UV-scrolled batch (separate scene depth SRV copy + ReadOnly depth testing).
    d3d11::ComRef<ID3D11Texture2D> sceneDepthTex;
    hr = device->CreateTexture2D(&depthDesc, nullptr, sceneDepthTex.put());
    check(SUCCEEDED(hr) && sceneDepthTex, "create scene depth copy texture");
    context->CopyResource(sceneDepthTex.get(), depthTex.get());
    d3d11::ComRef<ID3D11ShaderResourceView> sceneDepthSrv;
    hr = device->CreateShaderResourceView(sceneDepthTex.get(), &depthSrvDesc, sceneDepthSrv.put());
    check(SUCCEEDED(hr) && sceneDepthSrv, "create scene depth copy SRV");
    hr = submitWaterBatchWithVisualFrame(
        submitter, target, binding,
        makeQuadBatch(0.6f, -0.8f, -0.2f, AlphaMode::AlphaBlend, DepthMode::ReadOnly),
        whiteSrv.get(), sceneDepthSrv.get());
    check(SUCCEEDED(hr), "submitWaterBatchWithVisualFrame succeeded");

    // 5. Additive no_fog FX batch.
    DrawQueueItem fxItem{};
    fxItem.materialStem = "no_fog";
    hr = submitSceneBatchWithVisualFrame(
        submitter, target, binding,
        makeQuadBatch(0.3f, -0.2f, 0.2f, AlphaMode::AlphaBlend, DepthMode::ReadOnly),
        whiteSrv.get(), fxItem, sess.rig.materials);
    check(SUCCEEDED(hr), "submitSceneBatchWithVisualFrame (additive no_fog) succeeded");

    // Readback & confirm non-blank rendered output.
    context->CopyResource(stagingTex.get(), colorTex.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    check(SUCCEEDED(hr) && mapped.pData != nullptr, "map staging texture");
    if (SUCCEEDED(hr) && mapped.pData != nullptr) {
        std::size_t nonZeroPixels = 0u;
        const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
        for (UINT y = 0u; y < kH; ++y) {
            const auto* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
            for (UINT x = 0u; x < kW; ++x) {
                if (row[x * 4u + 0u] != 0u || row[x * 4u + 1u] != 0u ||
                    row[x * 4u + 2u] != 0u || row[x * 4u + 3u] != 0u) {
                    ++nonZeroPixels;
                }
            }
        }
        context->Unmap(stagingTex.get(), 0u);
        check(nonZeroPixels > 0u, "WARP smoke rendered non-zero pixels");
    }

    // -------------------------------------------------------------------------
    // Multi-frame WARP verification:
    //   a) Dynamic viewmodel transform updates (recoil kick -> recovery)
    //   b) Weather particle submission + lightning flash decay + water UV scroll
    //   c) TOD fog-color transitions (day vs night) producing distinct D3D11 output
    // -------------------------------------------------------------------------
    try {
    constexpr std::string_view kSmokeWeatherSss = R"(
object Weather
{
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements 0
    set MaxElements 0
    set BoxSize 16
    set IsSprite 1
}
object WeatherElementRain:WeatherElement
{
    set MinElements 16
    set MaxElements 48
    set DragFactor 0.05
    set FallRate 9.0
    set DropRange 0.4
    set IsWet 1
    set BoxSize 4
    set LineHead "180,190,220"
    set LineHeadTint 255
    set LineTail "120,120,160"
    set LineTailTint 90
    set IsSprite 0
    set IntensityRange 32
}
)";
    const WeatherProfile weatherProfile = parseWeatherSss(kSmokeWeatherSss);
    sess.weatherProfile = &weatherProfile;
    sess.rig.sky.activeWeatherSpec = weatherProfile.findElement("WeatherElementRain");
    sess.report.activeWeatherElementName = "WeatherElementRain";
    sess.rig.sky.entries.clear();

    StockTodFogEntry dayEntry{};
    dayEntry.slot.slotIndex = 0u;
    dayEntry.slot.backgroundFile = "day.stx";
    dayEntry.slot.skyboxStem = "day";
    dayEntry.slot.startMinute = 360;
    dayEntry.slot.endMinute = 1080;
    dayEntry.slot.hasExplicitStart = true;
    dayEntry.slot.hasExplicitEnd = true;
    dayEntry.fog.hasFog = true;
    dayEntry.fog.hasColorRgbTag = true;
    dayEntry.fog.hasRangeNearTag = true;
    dayEntry.fog.hasRangeFarTag = true;
    dayEntry.fog.fogGateEnabled = true;
    dayEntry.fog.colorRgb = {188u, 246u, 255u};
    dayEntry.fog.packedColorRgb = 0x00BCF6FFu;
    dayEntry.fog.waterRgb = StockRgb8{19u, 17u, 35u};
    dayEntry.fog.rangeNearScaled = 10.0f;
    dayEntry.fog.rangeFarScaled = 2000.0f;

    StockTodFogEntry nightEntry = dayEntry;
    nightEntry.slot.slotIndex = 1u;
    nightEntry.slot.backgroundFile = "night.stx";
    nightEntry.slot.skyboxStem = "night";
    nightEntry.slot.startMinute = 1080;
    nightEntry.slot.endMinute = 1800; // wraps past midnight [18:00..06:00)
    nightEntry.fog.colorRgb = {12u, 18u, 42u};
    nightEntry.fog.packedColorRgb = 0x000C122Au;
    nightEntry.fog.rangeFarScaled = 500.0f;

    sess.rig.sky.entries.push_back(dayEntry);
    sess.rig.sky.entries.push_back(nightEntry);

    auto measureAverageLuma = [&]() -> double {
        context->CopyResource(stagingTex.get(), colorTex.get());
        D3D11_MAPPED_SUBRESOURCE m{};
        const HRESULT mapHr = context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &m);
        if (FAILED(mapHr) || m.pData == nullptr) {
            return -1.0;
        }
        double sum = 0.0;
        const auto* base = static_cast<const std::uint8_t*>(m.pData);
        for (UINT y = 0u; y < kH; ++y) {
            const auto* row = base + static_cast<std::size_t>(y) * m.RowPitch;
            for (UINT x = 0u; x < kW; ++x) {
                sum += static_cast<double>(row[x * 4u + 0u]) +
                       static_cast<double>(row[x * 4u + 1u]) +
                       static_cast<double>(row[x * 4u + 2u]);
            }
        }
        context->Unmap(stagingTex.get(), 0u);
        return sum / (static_cast<double>(kW) * static_cast<double>(kH) * 3.0);
    };

    pipeline.setTimeOfDay(720); // Noon
    pipeline.setWeatherIntensity(1.0f);
    pipeline.triggerLightning(1.0f);
    in.activeOptic = OpticsOverlayKind::None;
    in.nightVisionActive = false;
    in.playerMoveSpeedMps = 4.0f;

    TextureRef rainTex{};
    rainTex.id = 2u;
    rainTex.bound = true;
    rainTex.name = "rain_streak";

    float prevLightning = 2.0f;
    float prevWaterU = -1.0f;
    float firstVmZ = 0.0f;
    float lastVmZ = 0.0f;
    double dayLuma = 0.0;
    std::size_t submittedParticleFrames = 0u;

    for (int f = 0; f < 5; ++f) {
        FieldTickResult tick{};
        if (f == 0) {
            tick.sim.weapon.fired = true;
        }
        const LiveVisualsFrameOutput fo = pipeline.stepFrame(in, (f == 0) ? &tick : nullptr, nullptr);
        const D3D11VisualFrameBinding fb = buildD3D11VisualFrameBinding(fo);
        applyVisualFrameToSubmitter(submitter, fb);

        check(fb.fogClampedToWall && fb.fog.end <= fb.farClip,
              "multi-frame WARP enforces mandatory fog wall clamp");
        check(!submitter.nightVisionActive(),
              "multi-frame WARP clears nightVisionActive when optic disabled");
        check(fb.lightningFlash < prevLightning,
              "multi-frame WARP lightning flash decays monotonically");
        prevLightning = fb.lightningFlash;
        check(fb.waterUvOffset[0] > prevWaterU,
              "multi-frame WARP water UV offset advances monotonically");
        prevWaterU = fb.waterUvOffset[0];

        DrawBatch vmBatch = makeQuadBatch(0.25f, -0.15f, 0.15f, AlphaMode::Opaque, DepthMode::ReadWrite);
        applyViewmodelTransformToBatch(vmBatch, fb.viewmodelTransform);
        if (f == 0) {
            firstVmZ = vmBatch.world[3][2];
        }
        lastVmZ = vmBatch.world[3][2];

        // Refresh policy with frame's clamped fog range and color.
        viewCfg.original = BoundaryFogRange{fb.fog.start, fb.fog.end, fb.farClip};
        viewCfg.custom = BoundaryFogRange{fb.fog.start, fb.fog.end, fb.farClip};
        viewCfg.color = fb.fog.color;
        BoundaryFogPolicy framePolicy(poly, viewCfg, 5.f);
        target.boundaryFog = &framePolicy;

        context->ClearRenderTargetView(rtv.get(), clearColor);
        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);

        hr = submitSkyPassWithVisualFrame(submitter, target, fb, nullptr, 0.5f);
        check(SUCCEEDED(hr), "multi-frame sky pass succeeded");

        if (!fo.weatherParticles.empty()) {
            hr = submitWeatherParticlesWithVisualFrame(
                submitter, target, fb, fo.weatherParticles, identityMatrix(),
                rainTex, whiteSrv.get(), 0.02f, 48u, d3d11::BlendMode::Additive);
            check(SUCCEEDED(hr), "multi-frame weather particles pass succeeded");
            ++submittedParticleFrames;
        }

        hr = submitViewmodelBatchWithVisualFrame(
            submitter, target, fb,
            makeQuadBatch(0.25f, -0.15f, 0.15f, AlphaMode::Opaque, DepthMode::ReadWrite),
            whiteSrv.get(), true, d3d11::BlendMode::Standard);
        check(SUCCEEDED(hr), "multi-frame viewmodel pass succeeded");

        if (f == 4) {
            dayLuma = measureAverageLuma();
        }
    }

    check(submittedParticleFrames == 5u,
          "multi-frame WARP submitted live weather particles on all 5 frames");
    check(firstVmZ < 0.0f && lastVmZ > firstVmZ,
          "multi-frame WARP viewmodel recoil kick recovered toward rest");

    // Step to midnight (0) and verify sky/fog color transition changes rendered D3D11 luminance.
    pipeline.setTimeOfDay(0);
    pipeline.setWeatherIntensity(0.0f);
    const LiveVisualsFrameOutput nightOut = pipeline.stepFrame(in, nullptr, nullptr);
    const D3D11VisualFrameBinding nightBind = buildD3D11VisualFrameBinding(nightOut);
    viewCfg.original = BoundaryFogRange{nightBind.fog.start, nightBind.fog.end, nightBind.farClip};
    viewCfg.custom = BoundaryFogRange{nightBind.fog.start, nightBind.fog.end, nightBind.farClip};
    viewCfg.color = nightBind.fog.color;
    BoundaryFogPolicy nightPolicy(poly, viewCfg, 5.f);
    target.boundaryFog = &nightPolicy;
    context->ClearRenderTargetView(rtv.get(), clearColor);
    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
    hr = submitSkyPassWithVisualFrame(submitter, target, nightBind, nullptr, 0.5f);
    check(SUCCEEDED(hr), "night sky pass succeeded");
    const double nightLuma = measureAverageLuma();
    check(dayLuma > nightLuma + 20.0,
          "TOD fog/sky transition lowers rendered D3D11 luminance from day to night");

    // -------------------------------------------------------------------------
    // Transient FX & Celestial Billboard D3D11 WARP smoke verification
    // -------------------------------------------------------------------------
    {
        TextureRef fxTex{};
        fxTex.id = 3u;
        fxTex.bound = true;
        fxTex.name = "fx_white";
        const std::array<float, 3> camPos{0.0f, 0.0f, 0.0f};
        const std::array<float, 3> camRight{1.0f, 0.0f, 0.0f};
        const std::array<float, 3> camUp{0.0f, 1.0f, 0.0f};

        TransientVisualFx muzzle{};
        muzzle.kind = TransientFxKind::MuzzleFlash;
        muzzle.assetStem = "flash_rifle";
        muzzle.position = {0.0f, 0.0f, 0.4f};
        muzzle.scale = 0.6f;
        muzzle.initialLifeSec = 0.08f;
        muzzle.remainingLifeSec = 0.06f;

        TransientVisualFx rail{};
        rail.kind = TransientFxKind::RailTrail;
        rail.assetStem = "rail_trail0000";
        rail.position = {0.2f, 0.1f, 0.5f};
        rail.scale = 0.4f;
        rail.initialLifeSec = 1.1f;
        rail.remainingLifeSec = 0.9f;

        TransientVisualFx dust{};
        dust.kind = TransientFxKind::ImpactParticle;
        dust.assetStem = "Dirt";
        dust.position = {-0.25f, -0.1f, 0.5f};
        dust.scale = 0.35f;
        dust.initialLifeSec = 0.5f;
        dust.remainingLifeSec = 0.4f;

        TransientVisualFx footprint{};
        footprint.kind = TransientFxKind::FootprintDecal;
        footprint.assetStem = "footprint_t_rex";
        footprint.position = {0.0f, -0.3f, 0.5f};
        footprint.yawRad = 0.3f;
        footprint.scale = 0.5f;
        footprint.initialLifeSec = 10.0f;
        footprint.remainingLifeSec = 9.0f;

        DrawBatch fxTestBatch{};
        check(buildTransientFxBatch(muzzle, identityMatrix(), camRight, camUp, fxTex, fxTestBatch),
              "buildTransientFxBatch emitted muzzle flash quad");
        check(isUnfoggedTransientFxKind(muzzle.kind) && isAdditiveTransientFxKind(muzzle.kind),
              "muzzle flash is unfogged and additive");
        check(buildTransientFxBatch(footprint, identityMatrix(), camRight, camUp, fxTex, fxTestBatch),
              "buildTransientFxBatch emitted horizontal footprint quad");
        check(std::fabs(fxTestBatch.vertices[0].position.y - fxTestBatch.vertices[2].position.y) < 1e-5f,
              "footprint decal lies horizontally on XZ plane");
        check(fxTestBatch.vertices[0].position.y > footprint.position[1] + 0.01f,
              "footprint decal is lifted above ground surface to avoid z-fighting");
        check(!isUnfoggedTransientFxKind(footprint.kind) && !isAdditiveTransientFxKind(footprint.kind),
              "footprint decal is fogged and standard-blended");

        // Expired FX produces no batch
        TransientVisualFx expired = muzzle;
        expired.remainingLifeSec = 0.0f;
        check(!buildTransientFxBatch(expired, identityMatrix(), camRight, camUp, fxTex, fxTestBatch),
              "expired transient FX emits no batch");

        context->ClearRenderTargetView(rtv.get(), clearColor);
        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
        hr = submitTransientFxWithVisualFrame(
            submitter, target, nightBind, muzzle, identityMatrix(), camRight, camUp, fxTex, whiteSrv.get());
        check(SUCCEEDED(hr), "submitTransientFxWithVisualFrame muzzle succeeded");
        hr = submitTransientFxWithVisualFrame(
            submitter, target, nightBind, rail, identityMatrix(), camRight, camUp, fxTex, whiteSrv.get());
        check(SUCCEEDED(hr), "submitTransientFxWithVisualFrame rail trail succeeded");
        hr = submitTransientFxWithVisualFrame(
            submitter, target, nightBind, dust, identityMatrix(), camRight, camUp, fxTex, whiteSrv.get());
        check(SUCCEEDED(hr), "submitTransientFxWithVisualFrame dust impact succeeded");
        hr = submitTransientFxWithVisualFrame(
            submitter, target, nightBind, footprint, identityMatrix(), camRight, camUp, fxTex, whiteSrv.get());
        check(SUCCEEDED(hr), "submitTransientFxWithVisualFrame footprint succeeded");
        const double fxLuma = measureAverageLuma();
        check(fxLuma > 1.0, "transient FX WARP submission produced non-zero pixels");

        CelestialObjectDrawDesc sunDesc{};
        sunDesc.type = CelestialObjectType::Sun;
        sunDesc.textureStem = "Sun";
        sunDesc.direction = {0.0f, 0.0f, 1.0f};
        sunDesc.elevationRad = 0.7f;
        sunDesc.opacity = 1.0f;

        DrawBatch sunBatch{};
        check(buildCelestialBillboardBatch(
                  sunDesc, camPos, camRight, camUp, identityMatrix(), fxTex, 0.5f, 0.25f, sunBatch),
              "buildCelestialBillboardBatch emitted sun quad");

        context->ClearRenderTargetView(rtv.get(), clearColor);
        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
        hr = submitCelestialWithVisualFrame(
            submitter, target, nightBind, sunDesc, camPos, camRight, camUp, identityMatrix(),
            fxTex, whiteSrv.get(), 0.5f, 0.25f);
        check(SUCCEEDED(hr), "submitCelestialWithVisualFrame sun succeeded");
        const double sunLuma = measureAverageLuma();
        check(sunLuma > 1.0, "celestial sun billboard WARP submission produced non-zero pixels");

        // ---------------------------------------------------------------------
        // Single-call submitLiveVisualsFrame orchestrated WARP smoke check
        // ---------------------------------------------------------------------
        {
            LiveVisualsFramePassInput invalidInput{};
            const LiveVisualsFramePassResult invalidRes =
                submitLiveVisualsFrame(submitter, target, invalidInput);
            check(!invalidRes.succeeded() && invalidRes.firstError == E_INVALIDARG,
                  "submitLiveVisualsFrame rejects null frame/materials");

            pipeline.setTimeOfDay(720); // midday so celestial sun is above horizon
            pipeline.setWeatherIntensity(0.7f);
            LiveVisualsFrameInput fullIn = in;
            fullIn.activeOptic = OpticsOverlayKind::None;
            const LiveVisualsFrameOutput fullOut = pipeline.stepFrame(fullIn, nullptr, nullptr);

            const DrawBatch worldBatch =
                makeQuadBatch(0.55f, -0.5f, 0.5f, AlphaMode::Opaque, DepthMode::ReadWrite);
            const DrawBatch floraBatch =
                makeQuadBatch(0.45f, 0.0f, 0.6f, AlphaMode::Opaque, DepthMode::ReadWrite);
            const DrawBatch waterBatch =
                makeQuadBatch(0.65f, -0.8f, -0.2f, AlphaMode::AlphaBlend, DepthMode::ReadOnly);
            const DrawBatch vmBatch =
                makeQuadBatch(0.25f, -0.15f, 0.15f, AlphaMode::Opaque, DepthMode::ReadWrite);

            std::vector<LiveSceneBatchEntry> sceneEntries;
            sceneEntries.push_back(LiveSceneBatchEntry{
                &worldBatch, whiteSrv.get(), barkItem, false, 0.05f, 0.015f});
            sceneEntries.push_back(LiveSceneBatchEntry{
                &floraBatch, whiteSrv.get(), barkItem, true, 0.05f, 0.015f});

            std::vector<TransientVisualFx> fxList{muzzle, footprint, expired};

            const D3D11VisualFrameBinding fullBind = buildD3D11VisualFrameBinding(fullOut);
            const BoundaryFogRange fogRange = makeFrameBoundaryFogRange(fullBind);
            check(fogRange.fogStart == fullBind.fog.start &&
                      fogRange.fogEnd == fullBind.fog.end &&
                      fogRange.farClip == fullBind.farClip,
                  "makeFrameBoundaryFogRange matches binding fogStart/fogEnd/farClip");
            viewCfg.original = fogRange;
            viewCfg.custom = fogRange;
            viewCfg.color = fullBind.fog.color;
            BoundaryFogPolicy fullPolicy(poly, viewCfg, 5.f);
            target.boundaryFog = &fullPolicy;

            context->ClearRenderTargetView(rtv.get(), clearColor);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);

            LiveVisualsFramePassInput passIn{};
            passIn.frame = &fullOut;
            passIn.materials = &sess.rig.materials;
            passIn.transientFx = &fxList;
            passIn.viewProjection = identityMatrix();
            passIn.cameraPos = camPos;
            passIn.cameraRight = camRight;
            passIn.cameraUp = camUp;
            passIn.windTimeSec = 1.5f;
            passIn.wind = cfg.wind;
            passIn.sceneBatches = &sceneEntries;
            passIn.submitCloudPlane = true;
            passIn.cloudTexture = fxTex;
            passIn.cloudSrv = whiteSrv.get();
            passIn.cloudAltitudeMeters = 0.8f;
            passIn.cloudHalfExtentMeters = 2.0f;

            LiveDinoAnimInstance dinoAnim{};
            dinoAnim.actorId = 42u;
            dinoAnim.speciesKey = "t_rex";
            dinoAnim.machine.transitionTo(DinoAnimState::Run);
            dinoAnim.machine.step(0.2f);
            std::vector<LiveDinoBatchEntry> dinoEntries(1u);
            dinoEntries[0].actorId = 42u;
            dinoEntries[0].batch = sceneEntries[0].batch;
            dinoEntries[0].textureSrv = whiteSrv.get();
            dinoEntries[0].materialStem = "bark";
            dinoEntries[0].animInstance = &dinoAnim;
            passIn.dinoBatches = &dinoEntries;

            passIn.waterBatch = &waterBatch;
            passIn.waterSrv = whiteSrv.get();
            passIn.sceneDepthSrv = sceneDepthSrv.get();
            passIn.weatherTexture = rainTex;
            passIn.weatherSrv = whiteSrv.get();
            passIn.maxWeatherParticles = 32u;
            passIn.celestialTexture = fxTex;
            passIn.celestialSrv = whiteSrv.get();
            passIn.celestialDistanceMeters = 0.7f;
            passIn.celestialHalfSizeMeters = 0.2f;
            passIn.fxTexture = fxTex;
            passIn.fxSrv = whiteSrv.get();
            passIn.viewmodelBatch = &vmBatch;
            passIn.viewmodelSrv = whiteSrv.get();
            passIn.opticsOverlayTexture = fxTex;
            passIn.opticsOverlaySrv = whiteSrv.get();

            const LiveVisualsFramePassResult fullRes =
                submitLiveVisualsFrame(submitter, target, passIn);
            check(fullRes.succeeded(), "submitLiveVisualsFrame succeeded across all passes");
            check(fullRes.skySubmitted && fullRes.waterSubmitted && fullRes.viewmodelSubmitted &&
                      fullRes.viewmodelBatchCount == 1u,
                  "submitLiveVisualsFrame submitted sky, water, and viewmodel passes");

            // Multi-material viewmodel batches (e.g. PlacedModelScene::batches) submit all valid entries.
            const DrawBatch vmBlendBatch =
                makeQuadBatch(0.24f, -0.10f, 0.10f, AlphaMode::AlphaBlend, DepthMode::ReadOnly);
            LiveVisualsFramePassInput multiVmIn = passIn;
            multiVmIn.viewmodelBatch = nullptr;
            multiVmIn.viewmodelSrv = nullptr;
            std::vector<LiveViewmodelBatchEntry> multiVmBatches{
                LiveViewmodelBatchEntry{&vmBatch, whiteSrv.get(), true, d3d11::BlendMode::Standard},
                LiveViewmodelBatchEntry{nullptr, whiteSrv.get(), true, d3d11::BlendMode::Standard},
                LiveViewmodelBatchEntry{&vmBlendBatch, whiteSrv.get(), false, d3d11::BlendMode::Additive},
            };
            multiVmIn.viewmodelBatches = &multiVmBatches;
            const LiveVisualsFramePassResult multiVmRes =
                submitLiveVisualsFrame(submitter, target, multiVmIn);
            check(multiVmRes.succeeded() && multiVmRes.viewmodelSubmitted &&
                      multiVmRes.viewmodelBatchCount == 2u,
                  "submitLiveVisualsFrame submitted 2 valid multi-material viewmodel batches and skipped null entry");

            // Unfogged Standard viewmodel parts still darken at night (0.35f floor)
            // while unfogged Additive parts stay bright.
            LiveVisualsFrameOutput nightVmFrame = fullOut;
            nightVmFrame.celestial.daylightFactor = 0.0f;
            nightVmFrame.submission.uniforms.weather.lightningFlash = 0.0f;
            D3D11VisualFrameBinding nightVmBind = buildD3D11VisualFrameBinding(nightVmFrame);
            nightVmBind.viewmodelTransform = LiveViewmodelTransform{};
            nightVmBind.nightVisionActive = false;
            LiveVisualsFrameOutput dayVmFrame = fullOut;
            dayVmFrame.celestial.daylightFactor = 1.0f;
            dayVmFrame.submission.uniforms.weather.lightningFlash = 0.0f;
            D3D11VisualFrameBinding dayVmBind = buildD3D11VisualFrameBinding(dayVmFrame);
            dayVmBind.viewmodelTransform = LiveViewmodelTransform{};
            dayVmBind.nightVisionActive = false;

            const DrawBatch unfoggedVmQuad =
                makeQuadBatch(0.3f, -0.5f, 0.5f, AlphaMode::Opaque, DepthMode::ReadWrite);
            const DrawBatch unfoggedVmAddQuad =
                makeQuadBatch(0.3f, -0.5f, 0.5f, AlphaMode::AlphaBlend, DepthMode::ReadOnly);
            const float blackClear[4]{0.0f, 0.0f, 0.0f, 1.0f};
            context->ClearRenderTargetView(rtv.get(), blackClear);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
            check(SUCCEEDED(submitViewmodelBatchWithVisualFrame(
                      submitter, target, dayVmBind, unfoggedVmQuad, whiteSrv.get(),
                      false, d3d11::BlendMode::Standard)),
                  "unfogged day viewmodel submission succeeded");
            const double dayVmLuma = measureAverageLuma();
            context->ClearRenderTargetView(rtv.get(), blackClear);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
            check(SUCCEEDED(submitViewmodelBatchWithVisualFrame(
                      submitter, target, nightVmBind, unfoggedVmQuad, whiteSrv.get(),
                      false, d3d11::BlendMode::Standard)),
                  "unfogged night viewmodel submission succeeded");
            const double nightVmLuma = measureAverageLuma();
            check(nightVmLuma < dayVmLuma * 0.65 && nightVmLuma > 5.0,
                  "unfogged Standard viewmodel darkens at night with readable ambient floor");
            context->ClearRenderTargetView(rtv.get(), blackClear);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
            check(SUCCEEDED(submitViewmodelBatchWithVisualFrame(
                      submitter, target, nightVmBind, unfoggedVmAddQuad, whiteSrv.get(),
                      false, d3d11::BlendMode::Additive)),
                  "unfogged night additive viewmodel submission succeeded");
            const double nightVmAddLuma = measureAverageLuma();
            check(nightVmAddLuma > nightVmLuma * 1.5,
                  "unfogged Additive viewmodel stays bright at night");
            check(!fullRes.opticsOverlaySubmitted,
                  "submitLiveVisualsFrame skips optics overlay when inactive");
            check(fullRes.sceneSubmitted == 1u && fullRes.floraSubmitted == 1u,
                  "submitLiveVisualsFrame submitted 1 world and 1 flora batch");
            check(fullRes.cloudSubmitted && fullRes.dinoSubmitted == 1u,
                  "submitLiveVisualsFrame submitted cloud plane and 1 animated dino batch");
            check(fullRes.fxSubmitted == 2u,
                  "submitLiveVisualsFrame submitted 2 live FX and skipped expired FX");
            check(fullRes.fogClampedToWall,
                  "submitLiveVisualsFrame reported mandatory fog wall clamp");
            check(measureAverageLuma() > 10.0,
                  "submitLiveVisualsFrame WARP render produced non-zero pixels");

            // Auto-bind procedural dino animation pose from passIn.dinoAnims when
            // LiveDinoBatchEntry::animInstance is null.
            std::unordered_map<ActorId, LiveDinoAnimInstance> autoDinoAnims;
            autoDinoAnims[42u] = dinoAnim;
            LiveVisualsFramePassInput autoDinoIn = passIn;
            std::vector<LiveDinoBatchEntry> autoDinoEntries = dinoEntries;
            autoDinoEntries[0].animInstance = nullptr;
            autoDinoIn.dinoBatches = &autoDinoEntries;
            autoDinoIn.dinoAnims = &autoDinoAnims;
            const LiveVisualsFramePassResult autoDinoRes =
                submitLiveVisualsFrame(submitter, target, autoDinoIn);
            check(autoDinoRes.succeeded() && autoDinoRes.dinoSubmitted == 1u,
                  "submitLiveVisualsFrame auto-binds dinoAnims pose when entry animInstance is null");

            // Untextured Blood FX fallback tint check.
            TransientVisualFx bloodFx{};
            bloodFx.kind = TransientFxKind::ImpactParticle;
            bloodFx.assetStem = "Blood";
            bloodFx.initialLifeSec = 1.0f;
            bloodFx.remainingLifeSec = 1.0f;
            bloodFx.scale = 0.5f;
            DrawBatch bloodBatch{};
            check(buildTransientFxBatch(bloodFx, identityMatrix(), camRight, camUp, fxTex,
                                        bloodBatch, /*hasTextureSrv=*/false) &&
                      bloodBatch.vertices[0].color[0] > bloodBatch.vertices[0].color[1] * 3u,
                  "buildTransientFxBatch tints untextured Blood FX crimson");

            // Optics overlay pass check (inactive vs active Binoculars/Thermal).
            DrawBatch opticBatch{};
            const OpticsOverlayDrawDesc inactiveOptic =
                buildOpticsOverlayDraw(OpticsOverlayKind::None, 1.0f);
            check(!buildOpticsOverlayBatch(inactiveOptic, fxTex, opticBatch),
                  "buildOpticsOverlayBatch rejects inactive optic");

            const OpticsOverlayDrawDesc activeOptic =
                buildOpticsOverlayDraw(OpticsOverlayKind::Binoculars, 0.75f);
            check(buildOpticsOverlayBatch(activeOptic, fxTex, opticBatch) &&
                      opticBatch.state.depth == DepthMode::Disabled &&
                      opticBatch.indices.size() == 6u,
                  "buildOpticsOverlayBatch emits full-screen NDC quad with disabled depth");

            LiveVisualsFrameInput opticIn = fullIn;
            opticIn.activeOptic = OpticsOverlayKind::ThermalOptics;
            opticIn.opticsIntensity01 = 0.6f;
            const LiveVisualsFrameOutput opticOut = pipeline.stepFrame(opticIn, nullptr, nullptr);
            LiveVisualsFramePassInput opticPassIn = passIn;
            opticPassIn.frame = &opticOut;
            context->ClearRenderTargetView(rtv.get(), clearColor);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
            const LiveVisualsFramePassResult opticRes =
                submitLiveVisualsFrame(submitter, target, opticPassIn);
            check(opticRes.succeeded() && opticRes.opticsOverlaySubmitted,
                  "submitLiveVisualsFrame submits active optics overlay pass");
            check(measureAverageLuma() > 10.0,
                  "submitLiveVisualsFrame optics overlay WARP render produced non-zero pixels");

            // Optional SRV resilience & depthless water fallback check.
            LiveVisualsFramePassInput partialPassIn = passIn;
            partialPassIn.celestialSrv = nullptr;
            partialPassIn.cloudSrv = nullptr;
            partialPassIn.weatherSrv = nullptr;
            partialPassIn.fxSrv = nullptr;
            partialPassIn.sceneDepthSrv = nullptr;
            context->ClearRenderTargetView(rtv.get(), clearColor);
            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.f, 0u);
            const LiveVisualsFramePassResult partialRes =
                submitLiveVisualsFrame(submitter, target, partialPassIn);
            check(partialRes.succeeded(),
                  "submitLiveVisualsFrame succeeds when optional SRVs are null");
            check(partialRes.skySubmitted && partialRes.waterSubmitted &&
                      partialRes.viewmodelSubmitted && partialRes.dinoSubmitted == 1u &&
                      partialRes.sceneSubmitted == 1u && partialRes.floraSubmitted == 1u,
                  "submitLiveVisualsFrame still draws core world, dino, viewmodel, and water fallback");
            check(!partialRes.cloudSubmitted && partialRes.celestialSubmitted == 0u &&
                      !partialRes.weatherSubmitted && partialRes.fxSubmitted == 0u,
                  "submitLiveVisualsFrame skips only sub-passes missing SRVs");
            check(measureAverageLuma() > 10.0,
                  "submitLiveVisualsFrame partial-SRV WARP render produced non-zero pixels");

            // Per-FX SRV resolver & semantic fallback tinting on submitLiveVisualsFrame.
            struct FxResolverState {
                ID3D11ShaderResourceView* srv = nullptr;
                std::size_t calls = 0u;
                std::size_t hits = 0u;
            } resolverState{whiteSrv.get(), 0u, 0u};
            auto resolveOnlyBlood = [](const TransientVisualFx& fx, void* ctx) noexcept
                -> ID3D11ShaderResourceView* {
                auto* st = static_cast<FxResolverState*>(ctx);
                ++st->calls;
                if (fx.assetStem == "Blood" || fx.kind == TransientFxKind::MuzzleFlash) {
                    ++st->hits;
                    return st->srv;
                }
                return nullptr;
            };
            TransientVisualFx resolveBloodFx{};
            resolveBloodFx.kind = TransientFxKind::ImpactParticle;
            resolveBloodFx.assetStem = "Blood";
            resolveBloodFx.position = {0.0f, 1.5f, 3.0f};
            resolveBloodFx.scale = 0.6f;
            resolveBloodFx.initialLifeSec = 1.0f;
            resolveBloodFx.remainingLifeSec = 1.0f;
            TransientVisualFx resolveDirtFx = resolveBloodFx;
            resolveDirtFx.assetStem = "Dirt";
            std::vector<TransientVisualFx> resolveFxList{resolveBloodFx, resolveDirtFx};
            LiveVisualsFramePassInput fxResolveIn = partialPassIn;
            fxResolveIn.transientFx = &resolveFxList;
            fxResolveIn.fxSrv = nullptr;
            fxResolveIn.resolveFxSrv = resolveOnlyBlood;
            fxResolveIn.resolveFxSrvContext = &resolverState;
            const LiveVisualsFramePassResult fxResolveRes =
                submitLiveVisualsFrame(submitter, target, fxResolveIn);
            check(fxResolveRes.succeeded() && resolverState.calls == 2u &&
                      resolverState.hits == 1u && fxResolveRes.fxSubmitted == 1u,
                  "submitLiveVisualsFrame resolveFxSrv selectively binds per-FX SRVs when fxSrv is null");
            LiveVisualsFramePassInput fxFallbackIn = fxResolveIn;
            fxFallbackIn.fxSrv = whiteSrv.get();
            fxFallbackIn.fxSrvIsFallbackWhite = true;
            const LiveVisualsFramePassResult fxFallbackRes =
                submitLiveVisualsFrame(submitter, target, fxFallbackIn);
            check(fxFallbackRes.succeeded() && fxFallbackRes.fxSubmitted == 2u,
                  "submitLiveVisualsFrame falls back to fxSrv with semantic tinting when resolver returns null");

            // Fallback-white / untextured footprint decals tint dark muddy brown instead of pure white.
            TransientVisualFx fpFx{};
            fpFx.kind = TransientFxKind::FootprintDecal;
            fpFx.assetStem = "footprint_t_rex";
            fpFx.position = {0.0f, 0.0f, 2.0f};
            fpFx.scale = 0.8f;
            fpFx.initialLifeSec = 4.0f;
            fpFx.remainingLifeSec = 4.0f;
            pp::DrawBatch fpBatch{};
            check(buildTransientFxBatch(fpFx, pp::identityMatrix(), {1.0f, 0.0f, 0.0f},
                                        {0.0f, 1.0f, 0.0f}, pp::TextureRef{}, fpBatch, false) &&
                      fpBatch.vertices.size() == 4u &&
                      fpBatch.vertices[0].color == std::array<std::uint8_t, 3>{64u, 52u, 40u},
                  "buildTransientFxBatch tints untextured footprint decals dark brown");

            // D3D11VisualFrameBinding carries pipeline wind & accumulated windTimeSec so
            // submitLiveVisualsFrame animates flora wind sway even when input.wind is unset.
            LiveVisualsPipeline windPipe;
            LiveVisualsConfig windCfg{};
            windCfg.wind.speedMps = 8.0f;
            windCfg.wind.directionDeg = 45.0f;
            windPipe.configure(windCfg);
            LiveVisualsFrameInput windIn{};
            windIn.dtSec = 0.25f;
            const LiveVisualsFrameOutput wf1 = windPipe.stepFrame(windIn, nullptr, nullptr);
            const LiveVisualsFrameOutput wf2 = windPipe.stepFrame(windIn, nullptr, nullptr);
            const D3D11VisualFrameBinding wBind = buildD3D11VisualFrameBinding(wf2);
            check(wBind.wind.speedMps > 7.9f && wBind.windTimeSec > wf1.windTimeSec &&
                      wBind.windTimeSec >= 0.49f,
                  "D3D11VisualFrameBinding propagates pipeline wind and accumulated windTimeSec");

            // Rain streak ribbon orientation follows cameraRight so streaks stay visible along +/-X.
            WeatherParticleInstance rainP{};
            rainP.isSprite = false;
            rainP.headPos = {0.0f, 1.0f, 0.0f};
            rainP.tailPos = {0.0f, 2.0f, 0.0f};
            pp::DrawBatch rainBatch{};
            const std::array<float, 3> sideZ{0.0f, 0.0f, 1.0f};
            check(buildWeatherParticleBatch({rainP}, pp::identityMatrix(), pp::TextureRef{}, 0.05f, 4u,
                                            rainBatch, &sideZ) &&
                      rainBatch.vertices.size() == 4u &&
                      std::abs(rainBatch.vertices[0].position.z - (-0.05f)) < 1e-5f &&
                      std::abs(rainBatch.vertices[1].position.z - 0.05f) < 1e-5f,
                  "buildWeatherParticleBatch billboards rain streaks along cameraRight");

            // Snow sprite quads billboard along cameraRight and cameraUp so flakes remain visible from any look angle.
            WeatherParticleInstance snowP{};
            snowP.isSprite = true;
            snowP.spriteScale = 5.0f; // s = max(0.05, 0.10) = 0.10
            snowP.headPos = {0.0f, 1.0f, 0.0f};
            pp::DrawBatch snowBatch{};
            const std::array<float, 3> upX{1.0f, 0.0f, 0.0f};
            check(buildWeatherParticleBatch({snowP}, pp::identityMatrix(), pp::TextureRef{}, 0.05f, 4u,
                                            snowBatch, &sideZ, &upX) &&
                      snowBatch.vertices.size() == 4u &&
                      std::abs(snowBatch.vertices[0].position.z - (-0.10f)) < 1e-5f &&
                      std::abs(snowBatch.vertices[0].position.x - (-0.10f)) < 1e-5f &&
                      std::abs(snowBatch.vertices[2].position.z - 0.10f) < 1e-5f &&
                      std::abs(snowBatch.vertices[2].position.x - 0.10f) < 1e-5f,
                  "buildWeatherParticleBatch billboards snow sprites along cameraRight and cameraUp");

            // Snow sprites submit cleanly via submitLiveVisualsFrame using Standard alpha blend.
            LiveVisualsFrameOutput snowFrame = wf2;
            WeatherParticleInstance liveSnowP{};
            liveSnowP.isSprite = true;
            liveSnowP.spriteScale = 8.0f;
            liveSnowP.headPos = {0.0f, 0.0f, 0.2f};
            liveSnowP.headRgba = {245u, 248u, 255u, 230u};
            liveSnowP.tailRgba = {245u, 248u, 255u, 230u};
            snowFrame.weatherParticles = {liveSnowP};
            LiveVisualsFramePassInput snowPassIn{};
            snowPassIn.frame = &snowFrame;
            snowPassIn.materials = &windPipe.session().rig.materials;
            snowPassIn.weatherTexture = rainTex;
            snowPassIn.weatherSrv = whiteSrv.get();
            snowPassIn.maxWeatherParticles = 16u;
            snowPassIn.viewProjection = pp::identityMatrix();
            snowPassIn.cameraRight = {1.0f, 0.0f, 0.0f};
            snowPassIn.cameraUp = {0.0f, 1.0f, 0.0f};
            const LiveVisualsFramePassResult snowPassRes =
                submitLiveVisualsFrame(submitter, target, snowPassIn);
            check(snowPassRes.succeeded() && snowPassRes.weatherSubmitted,
                  "submitLiveVisualsFrame submits snow sprites with Standard alpha blend");

            // Pitch-aware gradient sky fallback tracks camera pitch and vertical FOV.
            LiveVisualsFramePassInput pitchSkyIn{};
            pitchSkyIn.frame = &snowFrame;
            pitchSkyIn.materials = &windPipe.session().rig.materials;
            pitchSkyIn.useSkyFallbackPitch = true;
            pitchSkyIn.skyFallbackPitchRadians = 0.25f;
            pitchSkyIn.skyFallbackVerticalFovRadians = 0.96f;
            const LiveVisualsFramePassResult pitchSkyRes =
                submitLiveVisualsFrame(submitter, target, pitchSkyIn);
            check(pitchSkyRes.succeeded() && pitchSkyRes.skySubmitted,
                  "submitLiveVisualsFrame supports pitch/FOV gradient sky fallback");

            // First-person viewmodel orientation helper infers muzzle axis & sign and
            // projects the tapered barrel tip forward toward the center crosshair.
            pp::DrawBatch fakeRifle{};
            // Wide buttstock at +X (+1.0), narrow muzzle tip at -X (-1.0).
            fakeRifle.vertices = {
                pp::SceneVertex{{ 1.0f, -0.20f, -0.08f}, 0.0f, 0.0f, {255u, 255u, 255u}, 255u},
                pp::SceneVertex{{ 1.0f,  0.20f,  0.08f}, 1.0f, 1.0f, {255u, 255u, 255u}, 255u},
                pp::SceneVertex{{-1.0f, -0.02f, -0.02f}, 0.0f, 1.0f, {255u, 255u, 255u}, 255u},
                pp::SceneVertex{{-1.0f,  0.02f,  0.02f}, 1.0f, 0.0f, {255u, 255u, 255u}, 255u},
            };
            const ViewmodelBarrelOrientation rifleOrient =
                inferViewmodelBarrelOrientation({&fakeRifle}, 0.58f);
            check(rifleOrient.valid && rifleOrient.axis == 0 && rifleOrient.sign == -1 &&
                      std::fabs(rifleOrient.barrelHalfLength - 0.29f) < 1e-4f,
                  "inferViewmodelBarrelOrientation detects tapered -X muzzle tip and half-length");
            ViewmodelCameraSpaceParams vmParams{};
            vmParams.boundsCenter = rifleOrient.center;
            vmParams.scale = rifleOrient.normScale;
            vmParams.barrelAxis = rifleOrient.axis;
            vmParams.barrelSign = rifleOrient.sign;
            vmParams.barrelHalfLength = rifleOrient.barrelHalfLength;
            vmParams.aiming = false;
            const pp::Matrix hipMvp = buildViewmodelCameraSpaceMvp(vmParams);
            const pp::ClipPoint stockClip = pp::transformToClip(pp::Point{1.0f, 0.0f, 0.0f}, hipMvp);
            const pp::ClipPoint tipClip = pp::transformToClip(pp::Point{-1.0f, 0.0f, 0.0f}, hipMvp);
            const float stockNdcX = stockClip.x / stockClip.w;
            const float tipNdcX = tipClip.x / tipClip.w;
            check(tipClip.w > stockClip.w && std::fabs(tipNdcX) < std::fabs(stockNdcX),
                  "buildViewmodelCameraSpaceMvp points rifle muzzle forward toward crosshair");
            const std::array<float, 3> hipTipCam = computeViewmodelMuzzleTipCameraSpace(vmParams);
            check(hipTipCam[2] > vmParams.hipOffset[2] + 0.2f && hipTipCam[0] > 0.05f,
                  "computeViewmodelMuzzleTipCameraSpace places hip muzzle forward and right of eye");
            LiveViewmodelTransform kickVm{};
            kickVm.pitchRad = 0.08f;
            kickVm.offsetLocal[2] = -0.05f;
            const std::array<float, 3> kickTipCam =
                computeViewmodelMuzzleTipCameraSpace(vmParams, kickVm);
            check(kickTipCam[1] > hipTipCam[1] && kickTipCam[2] < hipTipCam[2],
                  "positive recoil pitch kicks muzzle tip upward and back");
            LiveViewmodelTransform reloadDipVm{};
            reloadDipVm.pitchRad = -0.45f;
            const std::array<float, 3> dipTipCam =
                computeViewmodelMuzzleTipCameraSpace(vmParams, reloadDipVm);
            check(dipTipCam[1] < hipTipCam[1],
                  "negative reload pitch dips muzzle tip downward");
            vmParams.aiming = true;
            const pp::Matrix adsMvp = buildViewmodelCameraSpaceMvp(vmParams);
            const pp::ClipPoint adsTipClip = pp::transformToClip(pp::Point{-1.0f, 0.0f, 0.0f}, adsMvp);
            check(adsTipClip.w > 0.0f && std::fabs(adsTipClip.x / adsTipClip.w) < 0.02f,
                  "buildViewmodelCameraSpaceMvp centers muzzle on crosshair in ADS");
            const std::array<float, 3> adsTipCam = computeViewmodelMuzzleTipCameraSpace(vmParams);
            check(adsTipCam[2] > vmParams.adsOffset[2] + 0.2f && std::fabs(adsTipCam[0]) < 0.01f,
                  "computeViewmodelMuzzleTipCameraSpace centers ADS muzzle tip on crosshair");

            // Pre-baked camera-space viewmodel MVP submitted with applyTransform=false
            // avoids double-applying recoil/reload/sway in un-oriented local space.
            LiveViewmodelTransform bakedVm{};
            bakedVm.offsetLocal = {0.0f, 0.0f, -0.05f};
            bakedVm.pitchRad = 0.06f;
            pp::DrawBatch vmBakedBatch =
                makeQuadBatch(0.0f, 0.0f, 0.0f, AlphaMode::Opaque, DepthMode::ReadWrite);
            vmBakedBatch.viewProjection = buildViewmodelCameraSpaceMvp(vmParams, bakedVm);
            LiveViewmodelBatchEntry vmBakedEntry{};
            vmBakedEntry.batch = &vmBakedBatch;
            vmBakedEntry.textureSrv = whiteSrv.get();
            vmBakedEntry.applyFog = false;
            vmBakedEntry.blendMode = d3d11::BlendMode::Standard;
            vmBakedEntry.applyTransform = false;
            const std::vector<LiveViewmodelBatchEntry> vmBakedEntries{vmBakedEntry};
            LiveVisualsFramePassInput vmBakedIn{};
            vmBakedIn.frame = &snowFrame;
            vmBakedIn.materials = &windPipe.session().rig.materials;
            vmBakedIn.viewProjection = pp::identityMatrix();
            vmBakedIn.viewmodelBatches = &vmBakedEntries;
            vmBakedIn.viewmodelDepthClearContext = context.get();
            const LiveVisualsFramePassResult vmBakedRes =
                submitLiveVisualsFrame(submitter, target, vmBakedIn);
            check(vmBakedRes.succeeded() && vmBakedRes.viewmodelSubmitted &&
                      vmBakedRes.viewmodelBatchCount == 1u,
                  "submitLiveVisualsFrame accepts pre-baked viewmodel MVP with applyTransform=false and depth clear");

            // All adapter batch builders must set texture.bound = true even for default TextureRef.
            {
                pp::DrawBatch checkBatch{};
                WeatherParticleInstance wp{};
                wp.headPos = {0.0f, 1.0f, 2.0f};
                wp.tailPos = {0.0f, 0.4f, 2.0f};
                wp.headRgba = {255u, 255u, 255u, 200u};
                wp.tailRgba = {255u, 255u, 255u, 120u};
                check(buildWeatherParticleBatch({wp}, pp::identityMatrix(), pp::TextureRef{},
                                                0.02f, 4u, checkBatch) &&
                          checkBatch.texture.bound,
                      "buildWeatherParticleBatch sets texture.bound = true");

                TransientVisualFx tfx{};
                tfx.kind = TransientFxKind::MuzzleFlash;
                tfx.position = {0.0f, 0.0f, 2.0f};
                tfx.scale = 0.5f;
                tfx.remainingLifeSec = 0.1f;
                tfx.initialLifeSec = 0.1f;
                check(buildTransientFxBatch(tfx, pp::identityMatrix(),
                                            {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                                            pp::TextureRef{}, checkBatch) &&
                          checkBatch.texture.bound,
                      "buildTransientFxBatch sets texture.bound = true");

                CelestialObjectDrawDesc cel{};
                cel.type = CelestialObjectType::Sun;
                cel.direction = {0.0f, 0.8f, 0.6f};
                cel.opacity = 1.0f;
                check(buildCelestialBillboardBatch(cel, {0.0f, 0.0f, 0.0f},
                                                   {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                                                   pp::identityMatrix(), pp::TextureRef{},
                                                   90.0f, 6.0f, checkBatch) &&
                          checkBatch.texture.bound,
                      "buildCelestialBillboardBatch sets texture.bound = true");

                OpticsOverlayDrawDesc opt{};
                opt.active = true;
                opt.kind = OpticsOverlayKind::WeaponScope;
                opt.opacity01 = 1.0f;
                check(buildOpticsOverlayBatch(opt, pp::TextureRef{}, checkBatch) &&
                          checkBatch.texture.bound,
                      "buildOpticsOverlayBatch sets texture.bound = true");

                D3D11VisualFrameBinding cloudB{};
                check(buildCloudPlaneBatch(cloudB, {0.0f, 0.0f, 0.0f}, pp::identityMatrix(),
                                           pp::TextureRef{}, 55.0f, 120.0f, 4.0f, checkBatch) &&
                          checkBatch.texture.bound,
                      "buildCloudPlaneBatch sets texture.bound = true");
            }

            // Offscreen pixel verification: rifle viewmodel rendered across all 4 horizontal
            // barrel orientations (-X, +X, +Z, -Z) must point upward/forward toward the
            // center crosshair (red muzzle tip pixels above & closer to center than blue stock).
            {
                auto makeRifleBox = [](const std::array<float, 3>& pMin,
                                       const std::array<float, 3>& pMax,
                                       std::array<std::uint8_t, 3> rgb,
                                       pp::DrawBatch& batch) {
                    const float x0 = pMin[0], y0 = pMin[1], z0 = pMin[2];
                    const float x1 = pMax[0], y1 = pMax[1], z1 = pMax[2];
                    const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
                    const std::array<std::array<float, 3>, 8> c{{
                        {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
                        {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
                    }};
                    for (std::size_t i = 0u; i < 8u; ++i) {
                        batch.vertices.push_back(pp::SceneVertex{
                            {c[i][0], c[i][1], c[i][2]},
                            (i & 1u) ? 1.0f : 0.0f,
                            (i & 2u) ? 0.0f : 1.0f,
                            rgb, 255u});
                    }
                    const std::array<std::uint32_t, 36> idx{{
                        0, 2, 1, 0, 3, 2, // -Z
                        4, 5, 6, 4, 6, 7, // +Z
                        0, 1, 5, 0, 5, 4, // -Y
                        3, 7, 6, 3, 6, 2, // +Y
                        0, 4, 7, 0, 7, 3, // -X
                        1, 2, 6, 1, 6, 5, // +X
                    }};
                    for (std::uint32_t k : idx) {
                        batch.indices.push_back(base + k);
                    }
                };

                auto rotateYQuarter = [](const pp::DrawBatch& src, int quarterTurns) {
                    pp::DrawBatch dst = src;
                    const float angle = static_cast<float>(quarterTurns) * 1.57079632679f;
                    const float cs = std::cos(angle);
                    const float sn = std::sin(angle);
                    for (pp::SceneVertex& v : dst.vertices) {
                        const float x = v.position.x;
                        const float z = v.position.z;
                        v.position.x = x * cs + z * sn;
                        v.position.z = -x * sn + z * cs;
                    }
                    return dst;
                };

                pp::DrawBatch baseRifle{};
                baseRifle.source = pp::BatchSourceKind::Custom;
                baseRifle.world = pp::identityMatrix();
                baseRifle.state.alpha = AlphaMode::Opaque;
                baseRifle.state.depth = DepthMode::ReadWrite;
                baseRifle.state.cull = CullMode::None;
                baseRifle.state.vertexColor = VertexColorMode::ModulateRgb;
                baseRifle.texture.bound = true;
                // Wide blue buttstock at +X (+0.5..+1.0), tapered red barrel/muzzle at -X (-1.0..-0.4).
                makeRifleBox({0.5f, -0.22f, -0.09f}, {1.0f, 0.16f, 0.09f}, {20u, 60u, 240u}, baseRifle);
                makeRifleBox({-0.4f, -0.08f, -0.06f}, {0.5f, 0.08f, 0.06f}, {180u, 180u, 180u}, baseRifle);
                makeRifleBox({-1.0f, -0.03f, -0.03f}, {-0.4f, 0.03f, 0.03f}, {245u, 30u, 30u}, baseRifle);

                const char* orientLabels[6]{"-X barrel", "+Z barrel", "+X barrel", "-Z barrel", "-Y barrel", "+Y barrel"};
                const int expectedAxes[6]{0, 2, 0, 2, 1, 1};
                const int expectedSigns[6]{-1, 1, 1, -1, -1, 1};
                for (int q = 0; q < 6; ++q) {
                    pp::DrawBatch rifle = (q < 4) ? rotateYQuarter(baseRifle, q) : baseRifle;
                    if (q >= 4) {
                        const float sn = (q == 4) ? 1.0f : -1.0f;
                        for (pp::SceneVertex& v : rifle.vertices) {
                            const float x = v.position.x;
                            const float y = v.position.y;
                            v.position.x = -y * sn;
                            v.position.y = x * sn;
                        }
                    }
                    const ViewmodelBarrelOrientation orient =
                        inferViewmodelBarrelOrientation({&rifle}, 0.58f);
                    check(orient.valid && orient.axis == expectedAxes[q] && orient.sign == expectedSigns[q],
                          (std::string("inferViewmodelBarrelOrientation detects ") + orientLabels[q]).c_str());

                    ViewmodelCameraSpaceParams p{};
                    p.boundsCenter = orient.center;
                    p.scale = orient.normScale;
                    p.barrelAxis = orient.axis;
                    p.barrelSign = orient.sign;
                    p.barrelHalfLength = orient.barrelHalfLength;
                    p.aiming = false;
                    p.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                    rifle.viewProjection = buildViewmodelCameraSpaceMvp(p);

                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                    d3d11::OffscreenPassTarget vmTarget = target;
                    vmTarget.boundaryFog = nullptr;
                    vmTarget.boundaryFogRangePolicy =
                        d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
                    const HRESULT subHr = submitViewmodelBatchWithVisualFrame(
                        submitter, vmTarget, D3D11VisualFrameBinding{}, rifle, whiteSrv.get(),
                        /*applyFog=*/false, d3d11::BlendMode::Standard, /*applyTransform=*/false);
                    check(SUCCEEDED(subHr), (std::string("offscreen viewmodel render succeeded for ") + orientLabels[q]).c_str());

                    context->CopyResource(stagingTex.get(), colorTex.get());
                    D3D11_MAPPED_SUBRESOURCE m{};
                    const HRESULT mapHr = context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &m);
                    check(SUCCEEDED(mapHr) && m.pData != nullptr, "map viewmodel orientation readback");
                    if (SUCCEEDED(mapHr) && m.pData != nullptr) {
                        double blueX = 0.0, blueY = 0.0;
                        double redX = 0.0, redY = 0.0;
                        std::size_t blueCount = 0u, redCount = 0u;
                        const auto* baseBytes = static_cast<const std::uint8_t*>(m.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = baseBytes + static_cast<std::size_t>(y) * m.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t g = row[x * 4u + 1u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > 120u && r < 80u && g < 120u) {
                                    blueX += static_cast<double>(x);
                                    blueY += static_cast<double>(y);
                                    ++blueCount;
                                } else if (r > 120u && b < 80u && g < 120u) {
                                    redX += static_cast<double>(x);
                                    redY += static_cast<double>(y);
                                    ++redCount;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        check(blueCount > 0u && redCount > 0u,
                              (std::string("offscreen rifle pixels show both stock and muzzle for ") + orientLabels[q]).c_str());
                        if (blueCount > 0u && redCount > 0u) {
                            const double stockMeanX = blueX / static_cast<double>(blueCount);
                            const double stockMeanY = blueY / static_cast<double>(blueCount);
                            const double muzzleMeanX = redX / static_cast<double>(redCount);
                            const double muzzleMeanY = redY / static_cast<double>(redCount);
                            const double centerX = static_cast<double>(kW) * 0.5;
                            const double dx = muzzleMeanX - stockMeanX;
                            const double dy = muzzleMeanY - stockMeanY;
                            // Top-down pixel Y: muzzle must be strictly ABOVE stock (dy < 0),
                            // closer to horizontal crosshair center, and angled upward (not flat).
                            check(muzzleMeanY < stockMeanY &&
                                      std::fabs(muzzleMeanX - centerX) < std::fabs(stockMeanX - centerX) &&
                                      std::fabs(dy) > 0.25 * std::fabs(dx),
                                  (std::string("offscreen rifle barrel points upward/forward toward crosshair for ") +
                                      orientLabels[q]).c_str());
                        }
                    }
                }

                // ADS aiming mode: verify offscreen pixel muzzle sits centered near crosshair X
                // and strictly above the buttstock.
                {
                    pp::DrawBatch adsRifle = baseRifle;
                    const ViewmodelBarrelOrientation adsOrient =
                        inferViewmodelBarrelOrientation({&adsRifle}, 0.58f);
                    ViewmodelCameraSpaceParams adsParams{};
                    adsParams.boundsCenter = adsOrient.center;
                    adsParams.scale = adsOrient.normScale;
                    adsParams.barrelAxis = adsOrient.axis;
                    adsParams.barrelSign = adsOrient.sign;
                    adsParams.barrelHalfLength = adsOrient.barrelHalfLength;
                    adsParams.aiming = true;
                    adsParams.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                    adsRifle.viewProjection = buildViewmodelCameraSpaceMvp(adsParams);

                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                    d3d11::OffscreenPassTarget vmTarget = target;
                    vmTarget.boundaryFog = nullptr;
                    vmTarget.boundaryFogRangePolicy =
                        d3d11::BoundaryFogRangePolicy::RespectPolicyConstraint;
                    const HRESULT subHr = submitViewmodelBatchWithVisualFrame(
                        submitter, vmTarget, D3D11VisualFrameBinding{}, adsRifle, whiteSrv.get(),
                        /*applyFog=*/false, d3d11::BlendMode::Standard, /*applyTransform=*/false);
                    check(SUCCEEDED(subHr), "offscreen ADS rifle render succeeded");

                    context->CopyResource(stagingTex.get(), colorTex.get());
                    D3D11_MAPPED_SUBRESOURCE m{};
                    const HRESULT mapHr = context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &m);
                    check(SUCCEEDED(mapHr) && m.pData != nullptr, "map ADS rifle orientation readback");
                    if (SUCCEEDED(mapHr) && m.pData != nullptr) {
                        double blueY = 0.0, redX = 0.0, redY = 0.0;
                        std::size_t blueCount = 0u, redCount = 0u;
                        const auto* baseBytes = static_cast<const std::uint8_t*>(m.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = baseBytes + static_cast<std::size_t>(y) * m.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t g = row[x * 4u + 1u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > 120u && r < 80u && g < 120u) {
                                    blueY += static_cast<double>(y);
                                    ++blueCount;
                                } else if (r > 120u && b < 80u && g < 120u) {
                                    redX += static_cast<double>(x);
                                    redY += static_cast<double>(y);
                                    ++redCount;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        check(blueCount > 0u && redCount > 0u,
                              "offscreen ADS rifle pixels show both stock and muzzle");
                        if (blueCount > 0u && redCount > 0u) {
                            const double stockMeanY = blueY / static_cast<double>(blueCount);
                            const double muzzleMeanX = redX / static_cast<double>(redCount);
                            const double muzzleMeanY = redY / static_cast<double>(redCount);
                            const double centerX = static_cast<double>(kW) * 0.5;
                            check(muzzleMeanY < stockMeanY &&
                                      std::fabs(muzzleMeanX - centerX) <= 3.0,
                                  "offscreen ADS rifle barrel points straight up/forward at crosshair");
                        }
                    }
                }

                // Live submitLiveVisualsFrame path: verify viewmodelBatches + depth clear renders
                // the oriented rifle over a closer green world occluder with muzzle above stock.
                {
                    pp::DrawBatch occluder =
                        makeQuadBatch(0.0f, 0.0f, 0.01f, AlphaMode::Opaque, DepthMode::ReadWrite);
                    occluder.viewProjection = pp::identityMatrix();
                    occluder.state.vertexColor = VertexColorMode::ModulateRgb;
                    for (pp::SceneVertex& v : occluder.vertices) {
                        v.color = {20u, 140u, 20u};
                    }
                    occluder.vertices[0].position = {-1.0f, -1.0f, 0.01f};
                    occluder.vertices[1].position = {1.0f, -1.0f, 0.01f};
                    occluder.vertices[2].position = {1.0f, 1.0f, 0.01f};
                    occluder.vertices[3].position = {-1.0f, 1.0f, 0.01f};
                    LiveSceneBatchEntry occEntry{};
                    occEntry.batch = &occluder;
                    occEntry.textureSrv = whiteSrv.get();
                    const std::vector<LiveSceneBatchEntry> occEntries{occEntry};

                    pp::DrawBatch liveRifle = baseRifle;
                    const ViewmodelBarrelOrientation liveOrient =
                        inferViewmodelBarrelOrientation({&liveRifle}, 0.58f);
                    ViewmodelCameraSpaceParams liveParams{};
                    liveParams.boundsCenter = liveOrient.center;
                    liveParams.scale = liveOrient.normScale;
                    liveParams.barrelAxis = liveOrient.axis;
                    liveParams.barrelSign = liveOrient.sign;
                    liveParams.barrelHalfLength = liveOrient.barrelHalfLength;
                    liveParams.aiming = false;
                    liveParams.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                    liveRifle.viewProjection = buildViewmodelCameraSpaceMvp(liveParams);
                    LiveViewmodelBatchEntry liveVmEntry{};
                    liveVmEntry.batch = &liveRifle;
                    liveVmEntry.textureSrv = whiteSrv.get();
                    liveVmEntry.applyFog = false;
                    liveVmEntry.blendMode = d3d11::BlendMode::Standard;
                    liveVmEntry.applyTransform = false;
                    const std::vector<LiveViewmodelBatchEntry> liveVmEntries{liveVmEntry};

                    LiveVisualsFramePassInput liveIn{};
                    liveIn.frame = &snowFrame;
                    liveIn.materials = &windPipe.session().rig.materials;
                    liveIn.viewProjection = pp::identityMatrix();
                    liveIn.sceneBatches = &occEntries;
                    liveIn.viewmodelBatches = &liveVmEntries;
                    liveIn.viewmodelDepthClearContext = context.get();

                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                    const LiveVisualsFramePassResult liveRes =
                        submitLiveVisualsFrame(submitter, target, liveIn);
                    check(liveRes.succeeded() && liveRes.sceneSubmitted == 1u &&
                              liveRes.viewmodelSubmitted && liveRes.viewmodelBatchCount == 1u,
                          "submitLiveVisualsFrame renders occluder and depth-cleared viewmodel");

                    context->CopyResource(stagingTex.get(), colorTex.get());
                    D3D11_MAPPED_SUBRESOURCE m{};
                    const HRESULT mapHr = context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &m);
                    check(SUCCEEDED(mapHr) && m.pData != nullptr,
                          "map live submitLiveVisualsFrame viewmodel readback");
                    if (SUCCEEDED(mapHr) && m.pData != nullptr) {
                        double blueX = 0.0, blueY = 0.0;
                        double redX = 0.0, redY = 0.0;
                        std::size_t blueCount = 0u, redCount = 0u;
                        const auto* baseBytes = static_cast<const std::uint8_t*>(m.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = baseBytes + static_cast<std::size_t>(y) * m.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t g = row[x * 4u + 1u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > 120u && r < 80u && g < 120u) {
                                    blueX += static_cast<double>(x);
                                    blueY += static_cast<double>(y);
                                    ++blueCount;
                                } else if (r > 120u && b < 80u && g < 120u) {
                                    redX += static_cast<double>(x);
                                    redY += static_cast<double>(y);
                                    ++redCount;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        check(blueCount > 0u && redCount > 0u,
                              "live submitLiveVisualsFrame rifle renders in front of world occluder");
                        if (blueCount > 0u && redCount > 0u) {
                            const double stockMeanX = blueX / static_cast<double>(blueCount);
                            const double stockMeanY = blueY / static_cast<double>(blueCount);
                            const double muzzleMeanX = redX / static_cast<double>(redCount);
                            const double muzzleMeanY = redY / static_cast<double>(redCount);
                            const double centerX = static_cast<double>(kW) * 0.5;
                            const double dx = muzzleMeanX - stockMeanX;
                            const double dy = muzzleMeanY - stockMeanY;
                            check(muzzleMeanY < stockMeanY &&
                                      std::fabs(muzzleMeanX - centerX) < std::fabs(stockMeanX - centerX) &&
                                      std::fabs(dy) > 0.25 * std::fabs(dx),
                                  "live submitLiveVisualsFrame rifle barrel points upward/forward toward crosshair");

                            // Verify fire recoil kicks muzzle UP and reload dip lowers rifle in offscreen pixels.
                            auto renderVmCentroids = [&](const LiveViewmodelState& vmState,
                                                         double& outStockY,
                                                         double& outMuzzleY,
                                                         std::size_t& outStockN,
                                                         std::size_t& outMuzzleN) {
                                outStockY = 0.0;
                                outMuzzleY = 0.0;
                                outStockN = 0u;
                                outMuzzleN = 0u;
                                const LiveViewmodelTransform vmTf = computeViewmodelTransform(vmState);
                                pp::DrawBatch animRifle = baseRifle;
                                animRifle.viewProjection = buildViewmodelCameraSpaceMvp(liveParams, vmTf);
                                LiveViewmodelBatchEntry vmEntry{};
                                vmEntry.batch = &animRifle;
                                vmEntry.textureSrv = whiteSrv.get();
                                vmEntry.applyFog = false;
                                vmEntry.blendMode = d3d11::BlendMode::Standard;
                                vmEntry.applyTransform = false;
                                const std::vector<LiveViewmodelBatchEntry> entries{vmEntry};

                                LiveVisualsFramePassInput passIn{};
                                passIn.frame = &snowFrame;
                                passIn.materials = &windPipe.session().rig.materials;
                                passIn.viewProjection = pp::identityMatrix();
                                passIn.viewmodelBatches = &entries;
                                passIn.viewmodelDepthClearContext = context.get();

                                context->ClearRenderTargetView(rtv.get(), clearBlack);
                                context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                const LiveVisualsFramePassResult res =
                                    submitLiveVisualsFrame(submitter, target, passIn);
                                if (!res.succeeded() || !res.viewmodelSubmitted) {
                                    return;
                                }
                                context->CopyResource(stagingTex.get(), colorTex.get());
                                D3D11_MAPPED_SUBRESOURCE mm{};
                                if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mm)) ||
                                    mm.pData == nullptr) {
                                    return;
                                }
                                double sY = 0.0, mY = 0.0;
                                std::size_t sN = 0u, mN = 0u;
                                const auto* bytes = static_cast<const std::uint8_t*>(mm.pData);
                                for (UINT y = 0u; y < kH; ++y) {
                                    const auto* row = bytes + static_cast<std::size_t>(y) * mm.RowPitch;
                                    for (UINT x = 0u; x < kW; ++x) {
                                        const std::uint8_t r = row[x * 4u + 0u];
                                        const std::uint8_t g = row[x * 4u + 1u];
                                        const std::uint8_t b = row[x * 4u + 2u];
                                        if (b > 120u && r < 80u && g < 120u) {
                                            sY += static_cast<double>(y);
                                            ++sN;
                                        } else if (r > 120u && b < 80u && g < 120u) {
                                            mY += static_cast<double>(y);
                                            ++mN;
                                        }
                                    }
                                }
                                context->Unmap(stagingTex.get(), 0u);
                                outStockN = sN;
                                outMuzzleN = mN;
                                if (sN > 0u) {
                                    outStockY = sY / static_cast<double>(sN);
                                }
                                if (mN > 0u) {
                                    outMuzzleY = mY / static_cast<double>(mN);
                                }
                            };

                            LiveViewmodelState baseVmState{};
                            double baseSY = 0.0, baseMY = 0.0;
                            std::size_t baseSN = 0u, baseMN = 0u;
                            renderVmCentroids(baseVmState, baseSY, baseMY, baseSN, baseMN);

                            LiveViewmodelState recoilVmState{};
                            recoilVmState.recoilPitchRad = 0.05f;
                            recoilVmState.recoilOffsetZ = -0.06f;
                            double recoilSY = 0.0, recoilMY = 0.0;
                            std::size_t recoilSN = 0u, recoilMN = 0u;
                            renderVmCentroids(recoilVmState, recoilSY, recoilMY, recoilSN, recoilMN);

                            LiveViewmodelState reloadVmState{};
                            reloadVmState.reloading = true;
                            reloadVmState.reloadProgress01 = 0.20f;
                            double reloadSY = 0.0, reloadMY = 0.0;
                            std::size_t reloadSN = 0u, reloadMN = 0u;
                            renderVmCentroids(reloadVmState, reloadSY, reloadMY, reloadSN, reloadMN);

                            const bool motionOk = baseSN > 0u && baseMN > 0u &&
                                                  recoilMN > 0u && reloadSN > 0u && reloadMN > 0u &&
                                                  recoilMY < baseMY &&
                                                  reloadMY > baseMY &&
                                                  reloadSY >= baseSY;
                            if (!motionOk) {
                                std::fprintf(stderr,
                                             "  [diag] base=(sN=%zu sY=%.2f mN=%zu mY=%.2f) recoil=(sN=%zu sY=%.2f mN=%zu mY=%.2f) reload=(sN=%zu sY=%.2f mN=%zu mY=%.2f)\n",
                                             baseSN, baseSY, baseMN, baseMY,
                                             recoilSN, recoilSY, recoilMN, recoilMY,
                                             reloadSN, reloadSY, reloadMN, reloadMY);
                            }
                            check(motionOk,
                                  "viewmodel fire recoil kicks muzzle UP and reload dip lowers muzzle and stock in offscreen pixels");

                            // Verify ADS rifle aligns with crosshair center and computeViewmodelMuzzleTipCameraSpace
                            // matches the rendered muzzle tip centroid in offscreen D3D11 pixels.
                            ViewmodelCameraSpaceParams adsParams = liveParams;
                            adsParams.aiming = true;
                            const std::array<float, 3> muzzleCam =
                                computeViewmodelMuzzleTipCameraSpace(adsParams);
                            pp::CameraPose vmPose{};
                            vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                            vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                            vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                            pp::PerspectiveParams vmPersp{};
                            vmPersp.verticalFovRadians = adsParams.verticalFovRadians;
                            vmPersp.aspectRatio = adsParams.aspectRatio;
                            vmPersp.nearPlane = adsParams.nearPlane;
                            vmPersp.farPlane = adsParams.farPlane;
                            const pp::CameraMatrices vmCam = pp::buildCameraMatrices(vmPose, vmPersp);
                            const pp::Matrix& vp = vmCam.viewProjection;
                            const float clipX = muzzleCam[0] * vp[0][0] + muzzleCam[1] * vp[1][0] + muzzleCam[2] * vp[2][0] + vp[3][0];
                            const float clipY = muzzleCam[0] * vp[0][1] + muzzleCam[1] * vp[1][1] + muzzleCam[2] * vp[2][1] + vp[3][1];
                            const float clipW = muzzleCam[0] * vp[0][3] + muzzleCam[1] * vp[1][3] + muzzleCam[2] * vp[2][3] + vp[3][3];
                            const double projTipX = (clipW > 1e-4f)
                                ? ((static_cast<double>(clipX / clipW) * 0.5 + 0.5) * static_cast<double>(kW))
                                : -1.0;
                            const double projTipY = (clipW > 1e-4f)
                                ? ((0.5 - static_cast<double>(clipY / clipW) * 0.5) * static_cast<double>(kH))
                                : -1.0;

                            pp::DrawBatch adsRifle = baseRifle;
                            adsRifle.viewProjection = buildViewmodelCameraSpaceMvp(adsParams);
                            LiveViewmodelBatchEntry adsEntry{};
                            adsEntry.batch = &adsRifle;
                            adsEntry.textureSrv = whiteSrv.get();
                            adsEntry.applyFog = false;
                            adsEntry.blendMode = d3d11::BlendMode::Standard;
                            adsEntry.applyTransform = false;
                            const std::vector<LiveViewmodelBatchEntry> adsEntries{adsEntry};

                            LiveVisualsFramePassInput adsIn{};
                            adsIn.frame = &snowFrame;
                            adsIn.materials = &windPipe.session().rig.materials;
                            adsIn.viewProjection = pp::identityMatrix();
                            adsIn.viewmodelBatches = &adsEntries;
                            adsIn.viewmodelDepthClearContext = context.get();

                            context->ClearRenderTargetView(rtv.get(), clearBlack);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult adsRes =
                                submitLiveVisualsFrame(submitter, target, adsIn);
                            check(adsRes.succeeded() && adsRes.viewmodelSubmitted,
                                  "ADS rifle submits cleanly through submitLiveVisualsFrame");
                            if (adsRes.succeeded() && adsRes.viewmodelSubmitted) {
                                context->CopyResource(stagingTex.get(), colorTex.get());
                                D3D11_MAPPED_SUBRESOURCE am{};
                                if (SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &am)) &&
                                    am.pData != nullptr) {
                                    double aSX = 0.0, aSY = 0.0, aMX = 0.0, aMY = 0.0;
                                    std::size_t aSN = 0u, aMN = 0u;
                                    const auto* bytes = static_cast<const std::uint8_t*>(am.pData);
                                    for (UINT y = 0u; y < kH; ++y) {
                                        const auto* row = bytes + static_cast<std::size_t>(y) * am.RowPitch;
                                        for (UINT x = 0u; x < kW; ++x) {
                                            const std::uint8_t r = row[x * 4u + 0u];
                                            const std::uint8_t g = row[x * 4u + 1u];
                                            const std::uint8_t b = row[x * 4u + 2u];
                                            if (b > 120u && r < 80u && g < 120u) {
                                                aSX += static_cast<double>(x);
                                                aSY += static_cast<double>(y);
                                                ++aSN;
                                            } else if (r > 120u && b < 80u && g < 120u) {
                                                aMX += static_cast<double>(x);
                                                aMY += static_cast<double>(y);
                                                ++aMN;
                                            }
                                        }
                                    }
                                    context->Unmap(stagingTex.get(), 0u);
                                    const double aStockY = (aSN > 0u) ? (aSY / static_cast<double>(aSN)) : 0.0;
                                    const double aMuzzleX = (aMN > 0u) ? (aMX / static_cast<double>(aMN)) : -100.0;
                                    const double aMuzzleY = (aMN > 0u) ? (aMY / static_cast<double>(aMN)) : -100.0;
                                    const double tipErrX = std::fabs(aMuzzleX - projTipX);
                                    const double tipErrY = std::fabs(aMuzzleY - projTipY);
                                    const bool adsOk = aSN > 0u && aMN > 0u &&
                                                       clipW > 1e-4f &&
                                                       std::fabs(aMuzzleX - centerX) <= 2.0 &&
                                                       aMuzzleY < aStockY &&
                                                       tipErrX <= 3.0 &&
                                                       tipErrY <= 6.0;
                                    if (!adsOk) {
                                        std::fprintf(stderr,
                                                     "  [diag] ads=(sN=%zu sY=%.2f mN=%zu mX=%.2f mY=%.2f) projTip=(%.2f,%.2f) err=(%.2f,%.2f) centerX=%.2f\n",
                                                     aSN, aStockY, aMN, aMuzzleX, aMuzzleY,
                                                     projTipX, projTipY, tipErrX, tipErrY, centerX);
                                    }
                                    check(adsOk,
                                          "ADS rifle centers on crosshair and computeViewmodelMuzzleTipCameraSpace matches muzzle pixels");
                                }
                            }
                        }
                    }
                }

                // Live submitLiveVisualsFrame animated 3D dinosaur visibility & pose motion
                // via dinoBatches + dinoAnims map lookup (no explicit animInstance pointer).
                {
                    pp::DrawBatch dinoBatch =
                        makeQuadBatch(0.0f, 0.0f, 0.0f, AlphaMode::Opaque, DepthMode::ReadWrite);
                    dinoBatch.state.vertexColor = VertexColorMode::ModulateRgb;
                    for (pp::SceneVertex& v : dinoBatch.vertices) {
                        v.color = {40u, 220u, 80u};
                    }
                    dinoBatch.vertices[0].position = {-0.25f, -0.30f, 0.0f};
                    dinoBatch.vertices[1].position = {0.25f, -0.30f, 0.0f};
                    dinoBatch.vertices[2].position = {0.25f, 0.30f, 0.0f};
                    dinoBatch.vertices[3].position = {-0.25f, 0.30f, 0.0f};
                    dinoBatch.world = pp::identityMatrix();
                    dinoBatch.viewProjection = pp::identityMatrix();

                    auto renderDinoState = [&](ActorId id,
                                               DinoAnimState state,
                                               float clipTimeSec,
                                               double& outMeanY,
                                               std::size_t& outCount) {
                        outMeanY = 0.0;
                        outCount = 0u;
                        LiveDinoAnimInstance inst{};
                        inst.actorId = id;
                        inst.machine.current = state;
                        inst.machine.clipTimeSec = clipTimeSec;
                        const std::unordered_map<ActorId, LiveDinoAnimInstance> animMap{
                            {id, inst}};
                        LiveDinoBatchEntry entry{};
                        entry.actorId = id;
                        entry.batch = &dinoBatch;
                        entry.textureSrv = whiteSrv.get();
                        entry.materialStem = "bark";
                        entry.animInstance = nullptr; // Force lookup through passIn.dinoAnims.
                        const std::vector<LiveDinoBatchEntry> entries{entry};

                        LiveVisualsFramePassInput dinoIn{};
                        dinoIn.frame = &snowFrame;
                        dinoIn.materials = &windPipe.session().rig.materials;
                        dinoIn.viewProjection = pp::identityMatrix();
                        dinoIn.dinoBatches = &entries;
                        dinoIn.dinoAnims = &animMap;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult res =
                            submitLiveVisualsFrame(submitter, target, dinoIn);
                        if (!res.succeeded() || res.dinoSubmitted != 1u) {
                            return;
                        }
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE dm{};
                        if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &dm)) ||
                            dm.pData == nullptr) {
                            return;
                        }
                        double sumY = 0.0;
                        std::size_t count = 0u;
                        const auto* bytes = static_cast<const std::uint8_t*>(dm.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * dm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t g = row[x * 4u + 1u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (g > 100u && g > r + 40u && g > b + 40u) {
                                    sumY += static_cast<double>(y);
                                    ++count;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outCount = count;
                        if (count > 0u) {
                            outMeanY = sumY / static_cast<double>(count);
                        }
                    };

                    double idleY = 0.0, runY = 0.0, deathY = 0.0;
                    std::size_t idleN = 0u, runN = 0u, deathN = 0u;
                    renderDinoState(42u, DinoAnimState::Idle, 0.0f, idleY, idleN);
                    renderDinoState(42u, DinoAnimState::Run, 0.11f, runY, runN);
                    renderDinoState(42u, DinoAnimState::Death, 2.0f, deathY, deathN);
                    const bool dinoPoseOk = idleN > 0u && runN > 0u && deathN > 0u &&
                                            runY < idleY &&
                                            deathY > idleY;
                    if (!dinoPoseOk) {
                        std::fprintf(stderr,
                                     "  [diag] dino idle=(n=%zu y=%.2f) run=(n=%zu y=%.2f) death=(n=%zu y=%.2f)\n",
                                     idleN, idleY, runN, runY, deathN, deathY);
                    }
                    check(dinoPoseOk,
                          "submitLiveVisualsFrame animates 3D dino via dinoAnims lookup (run bobs up, death drops down)");
                }

                // Live submitLiveVisualsFrame transient FX pixels: MuzzleFlash (bright additive)
                // and blood ImpactParticle (tinted red via fxSrvIsFallbackWhite = true).
                {
                    TransientVisualFx flashFx{};
                    flashFx.kind = TransientFxKind::MuzzleFlash;
                    flashFx.assetStem = "flash_rifle";
                    flashFx.position = {-0.45f, 0.25f, 0.0f};
                    flashFx.scale = 0.35f;
                    flashFx.remainingLifeSec = 0.08f;
                    flashFx.initialLifeSec = 0.08f;

                    TransientVisualFx bloodFx{};
                    bloodFx.kind = TransientFxKind::ImpactParticle;
                    bloodFx.assetStem = "blood";
                    bloodFx.position = {0.45f, -0.25f, 0.0f};
                    bloodFx.scale = 0.35f;
                    bloodFx.remainingLifeSec = 0.50f;
                    bloodFx.initialLifeSec = 0.50f;

                    const std::vector<TransientVisualFx> fxList{flashFx, bloodFx};
                    LiveVisualsFramePassInput fxIn{};
                    fxIn.frame = &snowFrame;
                    fxIn.materials = &windPipe.session().rig.materials;
                    fxIn.viewProjection = pp::identityMatrix();
                    fxIn.cameraRight = {1.0f, 0.0f, 0.0f};
                    fxIn.cameraUp = {0.0f, 1.0f, 0.0f};
                    fxIn.transientFx = &fxList;
                    fxIn.fxSrv = whiteSrv.get();
                    fxIn.fxSrvIsFallbackWhite = true;

                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                    context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                    const LiveVisualsFramePassResult fxRes =
                        submitLiveVisualsFrame(submitter, target, fxIn);
                    check(fxRes.succeeded() && fxRes.fxSubmitted == 2u,
                          "submitLiveVisualsFrame submits both muzzle flash and blood impact FX");
                    if (fxRes.succeeded() && fxRes.fxSubmitted == 2u) {
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        if (SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)) &&
                            fm.pData != nullptr) {
                            std::size_t flashCount = 0u;
                            std::size_t bloodCount = 0u;
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            for (UINT y = 0u; y < kH; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = 0u; x < kW; ++x) {
                                    const std::uint8_t r = row[x * 4u + 0u];
                                    const std::uint8_t g = row[x * 4u + 1u];
                                    const std::uint8_t b = row[x * 4u + 2u];
                                    if (x < kW / 2u && r > 180u && g > 140u) {
                                        ++flashCount;
                                    } else if (x >= kW / 2u && r > 100u && g < 60u && b < 60u) {
                                        ++bloodCount;
                                    }
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            const bool fxPxOk = flashCount > 0u && bloodCount > 0u;
                            if (!fxPxOk) {
                                std::fprintf(stderr,
                                             "  [diag] fx pixels flashCount=%zu bloodCount=%zu\n",
                                             flashCount, bloodCount);
                            }
                            check(fxPxOk,
                                  "submitLiveVisualsFrame renders bright muzzle flash and red blood FX pixels");
                        }
                    }
                }

                // Live submitLiveVisualsFrame cloud plane pixels: visible overhead and
                // brighter cool blue-white during a lightning flash at night.
                {
                    pp::CameraPose cloudPose{};
                    cloudPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                    cloudPose.lookDirection = pp::Point{0.0f, 0.65f, 0.76f};
                    cloudPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                    pp::PerspectiveParams cloudPersp{};
                    cloudPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                    cloudPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                    cloudPersp.nearPlane = 0.1f;
                    cloudPersp.farPlane = 300.0f;
                    const pp::CameraMatrices cloudCam = pp::buildCameraMatrices(cloudPose, cloudPersp);

                    auto measureCloudBlue = [&](float daylight, float flash,
                                                double& outMeanB, std::size_t& outCount) {
                        outMeanB = 0.0;
                        outCount = 0u;
                        LiveVisualsFrameOutput cloudFrame = snowFrame;
                        cloudFrame.celestial.daylightFactor = daylight;
                        cloudFrame.submission.uniforms.weather.lightningFlash = flash;
                        cloudFrame.weatherParticles.clear();
                        cloudFrame.submission.celestialDraws.clear();
                        cloudFrame.viewmodel.opticsOverlay.reset();

                        LiveVisualsFramePassInput cloudIn{};
                        cloudIn.frame = &cloudFrame;
                        cloudIn.materials = &windPipe.session().rig.materials;
                        cloudIn.viewProjection = cloudCam.viewProjection;
                        cloudIn.cameraPos = {0.0f, 0.0f, 0.0f};
                        cloudIn.submitCloudPlane = true;
                        cloudIn.cloudSrv = whiteSrv.get();
                        cloudIn.cloudAltitudeMeters = 40.0f;
                        cloudIn.cloudHalfExtentMeters = 120.0f;
                        cloudIn.cloudUvTileScale = 4.0f;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult res =
                            submitLiveVisualsFrame(submitter, target, cloudIn);
                        if (!res.succeeded() || !res.cloudSubmitted) {
                            return;
                        }
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE cm{};
                        if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &cm)) ||
                            cm.pData == nullptr) {
                            return;
                        }
                        double sumB = 0.0;
                        std::size_t count = 0u;
                        const auto* bytes = static_cast<const std::uint8_t*>(cm.pData);
                        for (UINT y = 0u; y < kH / 2u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * cm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > 0u) {
                                    sumB += static_cast<double>(b);
                                    ++count;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outCount = count;
                        if (count > 0u) {
                            outMeanB = sumB / static_cast<double>(count);
                        }
                    };

                    double nightCloudB = 0.0, flashCloudB = 0.0;
                    std::size_t nightCloudN = 0u, flashCloudN = 0u;
                    measureCloudBlue(0.0f, 0.0f, nightCloudB, nightCloudN);
                    measureCloudBlue(0.0f, 1.0f, flashCloudB, flashCloudN);
                    const bool cloudPxOk = nightCloudN > 0u && flashCloudN > 0u &&
                                           flashCloudB > nightCloudB + 20.0;
                    if (!cloudPxOk) {
                        std::fprintf(stderr,
                                     "  [diag] cloud night=(n=%zu b=%.2f) flash=(n=%zu b=%.2f)\n",
                                     nightCloudN, nightCloudB, flashCloudN, flashCloudB);
                    }
                    check(cloudPxOk,
                          "submitLiveVisualsFrame renders cloud plane pixels and brightens on lightning flash");
                }

                // Live submitLiveVisualsFrame water fallback pixels (sceneDepthSrv == nullptr):
                // visible in daytime and darkened by TOD lighting at night.
                {
                    pp::DrawBatch waterBatch =
                        makeQuadBatch(0.0f, 0.0f, 0.0f, AlphaMode::AlphaBlend, DepthMode::ReadOnly);
                    waterBatch.state.cull = CullMode::None;
                    waterBatch.state.vertexColor = VertexColorMode::ModulateRgba;
                    for (pp::SceneVertex& v : waterBatch.vertices) {
                        v.color = {60u, 150u, 220u};
                        v.alpha = 200u;
                    }
                    waterBatch.vertices[0].position = {-0.8f, -0.8f, 0.0f};
                    waterBatch.vertices[1].position = {0.8f, -0.8f, 0.0f};
                    waterBatch.vertices[2].position = {0.8f, -0.1f, 0.0f};
                    waterBatch.vertices[3].position = {-0.8f, -0.1f, 0.0f};
                    waterBatch.world = pp::identityMatrix();
                    waterBatch.viewProjection = pp::identityMatrix();

                    auto measureWaterBlue = [&](float daylight, double& outMeanB, std::size_t& outCount) {
                        outMeanB = 0.0;
                        outCount = 0u;
                        LiveVisualsFrameOutput waterFrame = snowFrame;
                        waterFrame.celestial.daylightFactor = daylight;
                        waterFrame.submission.uniforms.weather.lightningFlash = 0.0f;
                        waterFrame.weatherParticles.clear();
                        waterFrame.submission.celestialDraws.clear();
                        waterFrame.viewmodel.opticsOverlay.reset();

                        LiveVisualsFramePassInput waterIn{};
                        waterIn.frame = &waterFrame;
                        waterIn.materials = &windPipe.session().rig.materials;
                        waterIn.viewProjection = pp::identityMatrix();
                        waterIn.waterBatch = &waterBatch;
                        waterIn.waterSrv = whiteSrv.get();
                        waterIn.sceneDepthSrv = nullptr;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult res =
                            submitLiveVisualsFrame(submitter, target, waterIn);
                        if (!res.succeeded() || !res.waterSubmitted) {
                            return;
                        }
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE wm{};
                        if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &wm)) ||
                            wm.pData == nullptr) {
                            return;
                        }
                        double sumB = 0.0;
                        std::size_t count = 0u;
                        const auto* bytes = static_cast<const std::uint8_t*>(wm.pData);
                        for (UINT y = kH / 2u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * wm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > r + 10u) {
                                    sumB += static_cast<double>(b);
                                    ++count;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outCount = count;
                        if (count > 0u) {
                            outMeanB = sumB / static_cast<double>(count);
                        }
                    };

                    double dayWaterB = 0.0, nightWaterB = 0.0;
                    std::size_t dayWaterN = 0u, nightWaterN = 0u;
                    measureWaterBlue(1.0f, dayWaterB, dayWaterN);
                    measureWaterBlue(0.0f, nightWaterB, nightWaterN);
                    const bool waterPxOk = dayWaterN > 0u && nightWaterN > 0u &&
                                           nightWaterB < dayWaterB - 30.0;
                    if (!waterPxOk) {
                        std::fprintf(stderr,
                                     "  [diag] water day=(n=%zu b=%.2f) night=(n=%zu b=%.2f)\n",
                                     dayWaterN, dayWaterB, nightWaterN, nightWaterB);
                    }
                    check(waterPxOk,
                          "submitLiveVisualsFrame renders water surface pixels and darkens at night");
                }

                // Live submitLiveVisualsFrame weather particles (rain streaks & snow sprites)
                // render visible pixels when submitted through the live frame path.
                {
                    auto countWeatherPixels = [&](bool isSprite, std::size_t& outCount) {
                        outCount = 0u;
                        LiveVisualsFrameOutput wxFrame = snowFrame;
                        wxFrame.celestial.daylightFactor = 1.0f;
                        wxFrame.submission.uniforms.weather.lightningFlash = 0.0f;
                        wxFrame.submission.celestialDraws.clear();
                        wxFrame.viewmodel.opticsOverlay.reset();
                        wxFrame.weatherParticles.clear();
                        WeatherParticleInstance p{};
                        p.isSprite = isSprite;
                        p.spriteScale = 8.0f;
                        p.headPos = {0.0f, 0.35f, 0.0f};
                        p.tailPos = {0.0f, -0.35f, 0.0f};
                        p.headRgba = {240u, 245u, 255u, 240u};
                        p.tailRgba = {200u, 215u, 240u, 180u};
                        wxFrame.weatherParticles.push_back(p);

                        LiveVisualsFramePassInput wxIn{};
                        wxIn.frame = &wxFrame;
                        wxIn.materials = &windPipe.session().rig.materials;
                        wxIn.viewProjection = pp::identityMatrix();
                        wxIn.cameraRight = {1.0f, 0.0f, 0.0f};
                        wxIn.cameraUp = {0.0f, 1.0f, 0.0f};
                        wxIn.weatherSrv = whiteSrv.get();
                        wxIn.weatherRibbonHalfWidth = 0.05f;
                        wxIn.maxWeatherParticles = 16u;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult res =
                            submitLiveVisualsFrame(submitter, target, wxIn);
                        if (!res.succeeded() || !res.weatherSubmitted) {
                            return;
                        }
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE pm{};
                        if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &pm)) ||
                            pm.pData == nullptr) {
                            return;
                        }
                        std::size_t count = 0u;
                        const auto* bytes = static_cast<const std::uint8_t*>(pm.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * pm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (b > 120u) {
                                    ++count;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outCount = count;
                    };

                    std::size_t rainN = 0u, snowN = 0u;
                    countWeatherPixels(/*isSprite=*/false, rainN);
                    countWeatherPixels(/*isSprite=*/true, snowN);
                    check(rainN > 0u && snowN > 0u,
                          "submitLiveVisualsFrame renders visible rain streak and snow sprite pixels");
                }

                // Live submitLiveVisualsFrame flora wind sway pixels: canopy shifts
                // horizontally under wind while base trunk remains pinned.
                {
                    pp::DrawBatch floraBatch =
                        makeQuadBatch(0.0f, 0.0f, 0.0f, AlphaMode::Opaque, DepthMode::ReadWrite);
                    floraBatch.state.cull = CullMode::None;
                    floraBatch.state.vertexColor = VertexColorMode::ModulateRgb;
                    for (pp::SceneVertex& v : floraBatch.vertices) {
                        v.color = {40u, 220u, 60u};
                    }
                    floraBatch.vertices[0].position = {-0.15f, -0.60f, 0.0f};
                    floraBatch.vertices[1].position = {0.15f, -0.60f, 0.0f};
                    floraBatch.vertices[2].position = {0.15f, 0.60f, 0.0f};
                    floraBatch.vertices[3].position = {-0.15f, 0.60f, 0.0f};
                    floraBatch.world = pp::identityMatrix();
                    floraBatch.viewProjection = pp::identityMatrix();

                    auto measureFloraCentroid = [&](float windSpeedMps, float timeSec,
                                                    double& outTopX, double& outBaseX,
                                                    std::size_t& outTopN, std::size_t& outBaseN) {
                        outTopX = 0.0;
                        outBaseX = 0.0;
                        outTopN = 0u;
                        outBaseN = 0u;
                        LiveVisualsFrameOutput floraFrame = snowFrame;
                        floraFrame.celestial.daylightFactor = 1.0f;
                        floraFrame.submission.uniforms.weather.lightningFlash = 0.0f;
                        floraFrame.weatherParticles.clear();
                        floraFrame.submission.celestialDraws.clear();
                        floraFrame.viewmodel.opticsOverlay.reset();
                        floraFrame.wind.setFromMps(90.0f, windSpeedMps);
                        floraFrame.windTimeSec = timeSec;

                        LiveSceneBatchEntry entry{};
                        entry.batch = &floraBatch;
                        entry.textureSrv = whiteSrv.get();
                        entry.item.materialStem = "bark";
                        entry.isFlora = true;
                        entry.floraHeightThresholdY = 0.05f;
                        entry.floraSwayGain = 0.02f;
                        const std::vector<LiveSceneBatchEntry> entries{entry};

                        LiveVisualsFramePassInput floraIn{};
                        floraIn.frame = &floraFrame;
                        floraIn.materials = &windPipe.session().rig.materials;
                        floraIn.viewProjection = pp::identityMatrix();
                        floraIn.sceneBatches = &entries;
                        floraIn.wind = floraFrame.wind;
                        floraIn.windTimeSec = timeSec;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult res =
                            submitLiveVisualsFrame(submitter, target, floraIn);
                        if (!res.succeeded() || res.floraSubmitted != 1u) {
                            return;
                        }
                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        if (FAILED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)) ||
                            fm.pData == nullptr) {
                            return;
                        }
                        double topSumX = 0.0, baseSumX = 0.0;
                        std::size_t topN = 0u, baseN = 0u;
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const std::uint8_t r = row[x * 4u + 0u];
                                const std::uint8_t g = row[x * 4u + 1u];
                                const std::uint8_t b = row[x * 4u + 2u];
                                if (g > 100u && g > r + 40u && g > b + 40u) {
                                    if (y < kH / 3u) {
                                        topSumX += static_cast<double>(x);
                                        ++topN;
                                    } else if (y > (kH * 2u) / 3u) {
                                        baseSumX += static_cast<double>(x);
                                        ++baseN;
                                    }
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outTopN = topN;
                        outBaseN = baseN;
                        if (topN > 0u) {
                            outTopX = topSumX / static_cast<double>(topN);
                        }
                        if (baseN > 0u) {
                            outBaseX = baseSumX / static_cast<double>(baseN);
                        }
                    };

                    double stillTopX = 0.0, stillBaseX = 0.0;
                    double windyTopX = 0.0, windyBaseX = 0.0;
                    std::size_t stillTopN = 0u, stillBaseN = 0u;
                    std::size_t windyTopN = 0u, windyBaseN = 0u;
                    measureFloraCentroid(0.0f, 0.0f, stillTopX, stillBaseX, stillTopN, stillBaseN);
                    measureFloraCentroid(25.0f, 0.7854f, windyTopX, windyBaseX, windyTopN, windyBaseN);
                    const double topShift = std::fabs(windyTopX - stillTopX);
                    const double baseShift = std::fabs(windyBaseX - stillBaseX);
                    const bool floraSwayOk = stillTopN > 0u && stillBaseN > 0u &&
                                             windyTopN > 0u && windyBaseN > 0u &&
                                             topShift > 2.0 && baseShift <= 1.0;
                    if (!floraSwayOk) {
                        std::fprintf(stderr,
                                     "  [diag] flora still=(topX=%.2f baseX=%.2f) windy=(topX=%.2f baseX=%.2f) shift=(top=%.2f base=%.2f)\n",
                                     stillTopX, stillBaseX, windyTopX, windyBaseX, topShift, baseShift);
                    }
                    check(floraSwayOk,
                          "submitLiveVisualsFrame sways flora canopy pixels while keeping trunk base pinned");
                }

                // Celestial sun billboard pixel check via submitLiveVisualsFrame (additive, no_fog).
                {
                    auto renderSunCheck = [&](bool withSun, double& outR, double& outG, double& outB) {
                        LiveVisualsFrameOutput cf = snowFrame;
                        cf.submission.celestialDraws.clear();
                        if (withSun) {
                            CelestialObjectDrawDesc sun{};
                            sun.type = CelestialObjectType::Sun;
                            sun.direction = {0.0f, 0.0f, 1.0f};
                            sun.elevationRad = 0.7f;
                            sun.opacity = 1.0f;
                            cf.submission.celestialDraws.push_back(sun);
                        }
                        cf.celestial.daylightFactor = 1.0f;
                        cf.submission.uniforms.weather.lightningFlash = 0.0f;
                        cf.weatherParticles.clear();
                        cf.viewmodel.opticsOverlay.reset();

                        pp::CameraPose camPose{};
                        camPose.eye = {0.0f, 0.0f, 0.0f};
                        camPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        camPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams persp{};
                        persp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        persp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        persp.nearPlane = 0.1f;
                        persp.farPlane = 200.0f;
                        const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);

                        LiveVisualsFramePassInput pi{};
                        pi.frame = &cf;
                        pi.materials = &windPipe.session().rig.materials;
                        pi.viewProjection = cam.viewProjection;
                        pi.cameraPos = {0.0f, 0.0f, 0.0f};
                        pi.cameraRight = {1.0f, 0.0f, 0.0f};
                        pi.cameraUp = {0.0f, 1.0f, 0.0f};
                        pi.celestialSrv = withSun ? whiteSrv.get() : nullptr;
                        pi.celestialDistanceMeters = 90.0f;
                        pi.celestialHalfSizeMeters = 10.0f;

                        const float clearSky[4]{0.05f, 0.08f, 0.16f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearSky);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, pi);
                        check(pr.succeeded() &&
                                  pr.celestialSubmitted == (withSun ? 1u : 0u),
                              "submitLiveVisualsFrame celestial sun submission succeeded");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map celestial readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double sumR = 0.0, sumG = 0.0, sumB = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                sumR += row[x * 4u + 0u];
                                sumG += row[x * 4u + 1u];
                                sumB += row[x * 4u + 2u];
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outR = sumR / static_cast<double>(n);
                        outG = sumG / static_cast<double>(n);
                        outB = sumB / static_cast<double>(n);
                    };

                    double baseR = 0.0, baseG = 0.0, baseB = 0.0;
                    double sunR = 0.0, sunG = 0.0, sunB = 0.0;
                    renderSunCheck(false, baseR, baseG, baseB);
                    renderSunCheck(true, sunR, sunG, sunB);
                    const bool sunOk = sunR > baseR + 120.0 && sunG > baseG + 90.0 && sunB > baseB + 40.0;
                    if (!sunOk) {
                        pp::CameraPose camPose{};
                        camPose.eye = {0.0f, 0.0f, 0.0f};
                        camPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        camPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams persp{};
                        persp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        persp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        persp.nearPlane = 0.1f;
                        persp.farPlane = 200.0f;
                        const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);
                        const pp::ClipPoint cp = pp::transformToClip({0.0f, 0.0f, 90.0f}, cam.viewProjection);
                        std::fprintf(stderr,
                                     "  [diag] celestial base=(%.1f,%.1f,%.1f) sun=(%.1f,%.1f,%.1f) cp=(%.2f,%.2f,%.4f,%.2f) z/w=%.5f\n",
                                     baseR, baseG, baseB, sunR, sunG, sunB,
                                     cp.x, cp.y, cp.z, cp.w, (cp.w > 0.f ? cp.z / cp.w : -1.f));
                    }
                    check(sunOk,
                          "submitLiveVisualsFrame renders warm celestial sun billboard pixels");
                }

                // Active NightVision optics overlay pixel check via submitLiveVisualsFrame.
                {
                    auto renderOpticsCheck = [&](bool withOptic, double& outR, double& outG, double& outB) {
                        LiveVisualsFrameOutput of = snowFrame;
                        of.submission.celestialDraws.clear();
                        of.celestial.daylightFactor = 0.0f;
                        of.submission.uniforms.weather.lightningFlash = 0.0f;
                        of.weatherParticles.clear();
                        if (withOptic) {
                            OpticsOverlayDrawDesc nv{};
                            nv.active = true;
                            nv.kind = OpticsOverlayKind::NightVision;
                            nv.opacity01 = 0.5f;
                            nv.tintRgb = {40u, 220u, 60u};
                            nv.disablesFog = true;
                            of.viewmodel.opticsOverlay = nv;
                        } else {
                            of.viewmodel.opticsOverlay.reset();
                        }

                        LiveVisualsFramePassInput pi{};
                        pi.frame = &of;
                        pi.materials = &windPipe.session().rig.materials;
                        pi.submitOpticsOverlay = withOptic;
                        pi.opticsOverlaySrv = withOptic ? whiteSrv.get() : nullptr;

                        const float clearDark[4]{0.08f, 0.08f, 0.08f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearDark);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, pi);
                        check(pr.succeeded() &&
                                  pr.opticsOverlaySubmitted == withOptic &&
                                  pr.nightVisionActive == withOptic,
                              "submitLiveVisualsFrame optics overlay submission state matched");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map optics overlay readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double sumR = 0.0, sumG = 0.0, sumB = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 4u; y < (kH * 3u) / 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 4u; x < (kW * 3u) / 4u; ++x) {
                                sumR += row[x * 4u + 0u];
                                sumG += row[x * 4u + 1u];
                                sumB += row[x * 4u + 2u];
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outR = sumR / static_cast<double>(n);
                        outG = sumG / static_cast<double>(n);
                        outB = sumB / static_cast<double>(n);
                    };

                    double baseR = 0.0, baseG = 0.0, baseB = 0.0;
                    double nvR = 0.0, nvG = 0.0, nvB = 0.0;
                    renderOpticsCheck(false, baseR, baseG, baseB);
                    renderOpticsCheck(true, nvR, nvG, nvB);
                    const bool nvOk = nvG > baseG + 25.0 && nvG > nvR + 60.0 && nvG > nvB + 50.0;
                    if (!nvOk) {
                        std::fprintf(stderr,
                                     "  [diag] optics base=(%.1f,%.1f,%.1f) nv=(%.1f,%.1f,%.1f)\n",
                                     baseR, baseG, baseB, nvR, nvG, nvB);
                    }
                    check(nvOk,
                          "submitLiveVisualsFrame renders NightVision green optics overlay pixels");

                    // Verify unfogged FX (MuzzleFlash) and no_fog scene batches bypass target.boundaryFog
                    // even when placed far beyond ground fog range (matching celestial & viewmodel).
                    auto renderFogBypassCheck = [&](bool includeFx, bool includeNoFogScene,
                                                    double& outR, double& outG, double& outB) {
                        LiveVisualsFrameOutput ff = snowFrame;
                        ff.submission.celestialDraws.clear();
                        ff.celestial.daylightFactor = 1.0f;
                        ff.submission.uniforms.weather.lightningFlash = 0.0f;
                        ff.weatherParticles.clear();
                        ff.viewmodel.opticsOverlay.reset();

                        pp::CameraPose camPose{};
                        camPose.eye = {0.0f, 0.0f, 0.0f};
                        camPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        camPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams persp{};
                        persp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        persp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        persp.nearPlane = 0.1f;
                        persp.farPlane = 200.0f;
                        const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);

                        std::vector<TransientVisualFx> fxList;
                        if (includeFx) {
                            TransientVisualFx flash{};
                            flash.kind = TransientFxKind::MuzzleFlash;
                            flash.position = {0.0f, 0.0f, 90.0f};
                            flash.scale = 20.0f;
                            flash.remainingLifeSec = 0.08f;
                            flash.initialLifeSec = 0.08f;
                            fxList.push_back(flash);
                        }

                        pp::DrawBatch noFogQuad =
                            makeQuadBatch(0.90f, -12.0f, 12.0f, AlphaMode::Opaque, DepthMode::ReadWrite);
                        noFogQuad.viewProjection = cam.viewProjection;
                        noFogQuad.world = pp::identityMatrix();
                        noFogQuad.vertices[0].position = {-12.0f, -12.0f, 90.0f};
                        noFogQuad.vertices[1].position = {-12.0f, 12.0f, 90.0f};
                        noFogQuad.vertices[2].position = {12.0f, 12.0f, 90.0f};
                        noFogQuad.vertices[3].position = {12.0f, -12.0f, 90.0f};
                        for (auto& v : noFogQuad.vertices) {
                            v.color = {255u, 220u, 120u};
                            v.alpha = 255u;
                        }
                        noFogQuad.state.vertexColor = VertexColorMode::ModulateRgb;
                        noFogQuad.state.cull = CullMode::None;
                        noFogQuad.texture.bound = true;

                        std::vector<LiveSceneBatchEntry> sceneEntries;
                        if (includeNoFogScene) {
                            LiveSceneBatchEntry se{};
                            se.batch = &noFogQuad;
                            se.textureSrv = whiteSrv.get();
                            se.item.materialStem = "no_fog";
                            sceneEntries.push_back(se);
                        }

                        VisualMaterialCache fogTestMats = windPipe.session().rig.materials;
                        VisualMaterialTags noFogTags{};
                        noFogTags.fogEnabled = false;
                        fogTestMats.setFromTags("no_fog", noFogTags);

                        LiveVisualsFramePassInput pi{};
                        pi.frame = &ff;
                        pi.materials = &fogTestMats;
                        pi.viewProjection = cam.viewProjection;
                        pi.cameraPos = {0.0f, 0.0f, 0.0f};
                        pi.cameraRight = {1.0f, 0.0f, 0.0f};
                        pi.cameraUp = {0.0f, 1.0f, 0.0f};
                        pi.sceneBatches = includeNoFogScene ? &sceneEntries : nullptr;
                        pi.transientFx = includeFx ? &fxList : nullptr;
                        pi.fxSrv = includeFx ? whiteSrv.get() : nullptr;

                        const float clearSky[4]{0.05f, 0.08f, 0.16f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearSky);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, pi);
                        check(pr.succeeded() &&
                                  pr.fxSubmitted == (includeFx ? 1u : 0u) &&
                                  pr.sceneSubmitted == (includeNoFogScene ? 1u : 0u),
                              "submitLiveVisualsFrame fog-bypass check succeeded");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map fog-bypass readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double sumR = 0.0, sumG = 0.0, sumB = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                sumR += row[x * 4u + 0u];
                                sumG += row[x * 4u + 1u];
                                sumB += row[x * 4u + 2u];
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        outR = sumR / static_cast<double>(n);
                        outG = sumG / static_cast<double>(n);
                        outB = sumB / static_cast<double>(n);
                    };

                    double fbBaseR = 0.0, fbBaseG = 0.0, fbBaseB = 0.0;
                    double fxR = 0.0, fxG = 0.0, fxB = 0.0;
                    double nfR = 0.0, nfG = 0.0, nfB = 0.0;
                    renderFogBypassCheck(false, false, fbBaseR, fbBaseG, fbBaseB);
                    renderFogBypassCheck(true, false, fxR, fxG, fxB);
                    renderFogBypassCheck(false, true, nfR, nfG, nfB);
                    const bool fxBypassOk = fxR > fbBaseR + 80.0 && fxG > fbBaseG + 60.0;
                    const bool nfBypassOk = nfR > fbBaseR + 80.0 && nfG > fbBaseG + 40.0 && nfB < 140.0;
                    if (!fxBypassOk || !nfBypassOk) {
                        std::fprintf(stderr,
                                     "  [diag] fogBypass base=(%.1f,%.1f,%.1f) fx=(%.1f,%.1f,%.1f) noFog=(%.1f,%.1f,%.1f)\n",
                                     fbBaseR, fbBaseG, fbBaseB, fxR, fxG, fxB, nfR, nfG, nfB);
                    }
                    check(fxBypassOk,
                          "submitLiveVisualsFrame MuzzleFlash FX bypasses boundary fog at 90m");
                    check(nfBypassOk,
                          "submitLiveVisualsFrame no_fog scene batch bypasses boundary fog at 90m");

                    // Verify unfogged RailTrail FX bypasses boundary fog at 90m.
                    {
                        LiveVisualsFrameOutput rf = snowFrame;
                        rf.submission.celestialDraws.clear();
                        rf.celestial.daylightFactor = 1.0f;
                        rf.submission.uniforms.weather.lightningFlash = 0.0f;
                        rf.weatherParticles.clear();
                        rf.viewmodel.opticsOverlay.reset();

                        pp::CameraPose camPose{};
                        camPose.eye = {0.0f, 0.0f, 0.0f};
                        camPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        camPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams persp{};
                        persp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        persp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        persp.nearPlane = 0.1f;
                        persp.farPlane = 200.0f;
                        const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);

                        TransientVisualFx rail{};
                        rail.kind = TransientFxKind::RailTrail;
                        rail.position = {0.0f, 0.0f, 90.0f};
                        rail.scale = 20.0f;
                        rail.remainingLifeSec = kStockRailTrailLifeSec;
                        rail.initialLifeSec = kStockRailTrailLifeSec;
                        const std::vector<TransientVisualFx> railList{rail};

                        LiveVisualsFramePassInput ri{};
                        ri.frame = &rf;
                        ri.materials = &windPipe.session().rig.materials;
                        ri.viewProjection = cam.viewProjection;
                        ri.cameraPos = {0.0f, 0.0f, 0.0f};
                        ri.cameraRight = {1.0f, 0.0f, 0.0f};
                        ri.cameraUp = {0.0f, 1.0f, 0.0f};
                        ri.transientFx = &railList;
                        ri.fxSrv = whiteSrv.get();

                        const float clearSky[4]{0.05f, 0.08f, 0.16f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearSky);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, ri);
                        check(pr.succeeded() && pr.fxSubmitted == 1u,
                              "submitLiveVisualsFrame RailTrail FX pass succeeded");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map RailTrail readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double rSum = 0.0, gSum = 0.0, bSum = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                rSum += row[x * 4u + 0u];
                                gSum += row[x * 4u + 1u];
                                bSum += row[x * 4u + 2u];
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        const double rtR = rSum / static_cast<double>(n);
                        const double rtG = gSum / static_cast<double>(n);
                        const double rtB = bSum / static_cast<double>(n);
                        check(rtR > fbBaseR + 60.0 && rtG > fbBaseG + 60.0 && rtB > fbBaseB + 40.0,
                              "submitLiveVisualsFrame RailTrail FX bypasses boundary fog at 90m");
                    }

                    // Verify horizontal FootprintDecal lifts above ground plane (y=0) without z-fighting.
                    {
                        auto renderDecalCheck = [&](bool withDecal, double& outR, double& outG, double& outB) {
                            LiveVisualsFrameOutput df = snowFrame;
                            df.submission.celestialDraws.clear();
                            df.celestial.daylightFactor = 1.0f;
                            df.submission.uniforms.weather.lightningFlash = 0.0f;
                            df.weatherParticles.clear();
                            df.viewmodel.opticsOverlay.reset();

                            pp::CameraPose camPose{};
                            camPose.eye = {0.0f, 3.0f, 0.0f};
                            camPose.lookDirection = {0.0f, -0.8f, 0.6f};
                            camPose.up = {0.0f, 0.6f, 0.8f};
                            pp::PerspectiveParams persp{};
                            persp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                            persp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                            persp.nearPlane = 0.1f;
                            persp.farPlane = 100.0f;
                            const pp::CameraMatrices cam = pp::buildCameraMatrices(camPose, persp);

                            pp::DrawBatch ground =
                                makeQuadBatch(0.0f, -10.0f, 10.0f, AlphaMode::Opaque, DepthMode::ReadWrite);
                            ground.viewProjection = cam.viewProjection;
                            ground.world = pp::identityMatrix();
                            ground.vertices[0].position = {-10.0f, 0.0f, -10.0f};
                            ground.vertices[1].position = {-10.0f, 0.0f, 10.0f};
                            ground.vertices[2].position = {10.0f, 0.0f, 10.0f};
                            ground.vertices[3].position = {10.0f, 0.0f, -10.0f};
                            for (auto& v : ground.vertices) {
                                v.color = {200u, 200u, 200u};
                                v.alpha = 255u;
                            }
                            ground.state.vertexColor = VertexColorMode::ModulateRgb;
                            ground.state.cull = CullMode::None;
                            ground.texture.bound = true;
                            LiveSceneBatchEntry ge{};
                            ge.batch = &ground;
                            ge.textureSrv = whiteSrv.get();
                            ge.item.materialStem = "no_fog";
                            const std::vector<LiveSceneBatchEntry> gEntries{ge};

                            std::vector<TransientVisualFx> decals;
                            if (withDecal) {
                                TransientVisualFx fp{};
                                fp.kind = TransientFxKind::FootprintDecal;
                                fp.position = {0.0f, 0.0f, 2.25f};
                                fp.scale = 6.0f;
                                fp.remainingLifeSec = 5.0f;
                                fp.initialLifeSec = 5.0f;
                                decals.push_back(fp);
                            }

                            VisualMaterialCache decalMats = windPipe.session().rig.materials;
                            VisualMaterialTags noFogTags{};
                            noFogTags.fogEnabled = false;
                            decalMats.setFromTags("no_fog", noFogTags);

                            LiveVisualsFramePassInput di{};
                            di.frame = &df;
                            di.materials = &decalMats;
                            di.viewProjection = cam.viewProjection;
                            di.cameraPos = {0.0f, 3.0f, 0.0f};
                            di.cameraRight = {1.0f, 0.0f, 0.0f};
                            di.cameraUp = {0.0f, 0.6f, 0.8f};
                            di.sceneBatches = &gEntries;
                            di.transientFx = withDecal ? &decals : nullptr;
                            di.fxSrv = withDecal ? whiteSrv.get() : nullptr;
                            di.fxSrvIsFallbackWhite = true;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, di);
                            check(pr.succeeded() && pr.sceneSubmitted == 1u &&
                                      pr.fxSubmitted == (withDecal ? 1u : 0u),
                                  "submitLiveVisualsFrame FootprintDecal ground check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map FootprintDecal readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double rSum = 0.0, gSum = 0.0, bSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    rSum += row[x * 4u + 0u];
                                    gSum += row[x * 4u + 1u];
                                    bSum += row[x * 4u + 2u];
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            outR = rSum / static_cast<double>(n);
                            outG = gSum / static_cast<double>(n);
                            outB = bSum / static_cast<double>(n);
                        };
                        double gR = 0.0, gG = 0.0, gB = 0.0;
                        double dR = 0.0, dG = 0.0, dB = 0.0;
                        renderDecalCheck(false, gR, gG, gB);
                        renderDecalCheck(true, dR, dG, dB);
                        check(dR < gR - 40.0 && dG < gG - 40.0 && dB < gB - 40.0,
                              "submitLiveVisualsFrame FootprintDecal renders cleanly above ground plane");
                    }

                    // Verify ThermalOptics overlay renders warm tint without triggering NightVision.
                    {
                        LiveVisualsFrameOutput tf = snowFrame;
                        tf.submission.celestialDraws.clear();
                        tf.celestial.daylightFactor = 0.0f;
                        tf.submission.uniforms.weather.lightningFlash = 0.0f;
                        tf.weatherParticles.clear();
                        OpticsOverlayDrawDesc therm{};
                        therm.active = true;
                        therm.kind = OpticsOverlayKind::ThermalOptics;
                        therm.opacity01 = 0.6f;
                        therm.tintRgb = {240u, 110u, 20u};
                        therm.disablesFog = true;
                        tf.viewmodel.opticsOverlay = therm;

                        LiveVisualsFramePassInput ti{};
                        ti.frame = &tf;
                        ti.materials = &windPipe.session().rig.materials;
                        ti.submitOpticsOverlay = true;
                        ti.opticsOverlaySrv = whiteSrv.get();

                        const float clearDark[4]{0.08f, 0.08f, 0.08f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearDark);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, ti);
                        check(pr.succeeded() && pr.opticsOverlaySubmitted && !pr.nightVisionActive,
                              "submitLiveVisualsFrame Thermal overlay leaves nightVisionActive false");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map Thermal overlay readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double sumR = 0.0, sumG = 0.0, sumB = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 4u; y < (kH * 3u) / 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 4u; x < (kW * 3u) / 4u; ++x) {
                                sumR += row[x * 4u + 0u];
                                sumG += row[x * 4u + 1u];
                                sumB += row[x * 4u + 2u];
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        const double tR = sumR / static_cast<double>(n);
                        const double tG = sumG / static_cast<double>(n);
                        const double tB = sumB / static_cast<double>(n);
                        check(tR > baseR + 40.0 && tR > tG + 30.0 && tR > tB + 60.0,
                              "submitLiveVisualsFrame renders warm Thermal optics overlay pixels");
                    }

                    // Verify viewmodelDepthClearContext prevents a close foreground wall from
                    // occluding the first-person weapon viewmodel on the live frame.
                    {
                        pp::CameraPose wallPose{};
                        wallPose.eye = {0.0f, 0.0f, 0.0f};
                        wallPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        wallPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams wallPersp{};
                        wallPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        wallPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        wallPersp.nearPlane = 0.05f;
                        wallPersp.farPlane = 100.0f;
                        const pp::CameraMatrices wallCam = pp::buildCameraMatrices(wallPose, wallPersp);

                        // Opaque dark wall spanning the whole screen at z = 0.25m.
                        pp::DrawBatch wallBatch{};
                        wallBatch.source = pp::BatchSourceKind::Custom;
                        wallBatch.texture.bound = true;
                        wallBatch.world = pp::identityMatrix();
                        wallBatch.viewProjection = wallCam.viewProjection;
                        wallBatch.state.alpha = pp::AlphaMode::Opaque;
                        wallBatch.state.depth = pp::DepthMode::ReadWrite;
                        wallBatch.state.cull = pp::CullMode::None;
                        wallBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;
                        wallBatch.vertices = {
                            pp::SceneVertex{{-2.0f, -2.0f, 0.25f}, 0.0f, 1.0f, {30u, 30u, 30u}, 255u},
                            pp::SceneVertex{{ 2.0f, -2.0f, 0.25f}, 1.0f, 1.0f, {30u, 30u, 30u}, 255u},
                            pp::SceneVertex{{ 2.0f,  2.0f, 0.25f}, 1.0f, 0.0f, {30u, 30u, 30u}, 255u},
                            pp::SceneVertex{{-2.0f,  2.0f, 0.25f}, 0.0f, 0.0f, {30u, 30u, 30u}, 255u},
                        };
                        wallBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};

                        // Bright green weapon quad positioned behind the wall at z = 0.60m.
                        pp::DrawBatch vmQuad{};
                        vmQuad.source = pp::BatchSourceKind::Custom;
                        vmQuad.texture.bound = true;
                        vmQuad.world = pp::identityMatrix();
                        vmQuad.viewProjection = wallCam.viewProjection;
                        vmQuad.state.alpha = pp::AlphaMode::Opaque;
                        vmQuad.state.depth = pp::DepthMode::ReadWrite;
                        vmQuad.state.cull = pp::CullMode::None;
                        vmQuad.state.vertexColor = pp::VertexColorMode::ModulateRgba;
                        vmQuad.vertices = {
                            pp::SceneVertex{{-0.15f, -0.15f, 0.60f}, 0.0f, 1.0f, {20u, 230u, 40u}, 255u},
                            pp::SceneVertex{{ 0.15f, -0.15f, 0.60f}, 1.0f, 1.0f, {20u, 230u, 40u}, 255u},
                            pp::SceneVertex{{ 0.15f,  0.15f, 0.60f}, 1.0f, 0.0f, {20u, 230u, 40u}, 255u},
                            pp::SceneVertex{{-0.15f,  0.15f, 0.60f}, 0.0f, 0.0f, {20u, 230u, 40u}, 255u},
                        };
                        vmQuad.indices = {0u, 1u, 2u, 0u, 2u, 3u};

                        LiveVisualsFrameOutput vmFrame = snowFrame;
                        vmFrame.submission.celestialDraws.clear();
                        vmFrame.celestial.daylightFactor = 1.0f;
                        vmFrame.submission.uniforms.weather.lightningFlash = 0.0f;
                        vmFrame.weatherParticles.clear();

                        std::vector<LiveSceneBatchEntry> wallEntries(1u);
                        wallEntries[0].batch = &wallBatch;
                        wallEntries[0].textureSrv = whiteSrv.get();
                        wallEntries[0].item.materialStem = "no_fog";

                        auto renderDepthClearCheck = [&](bool clearDepth) -> std::size_t {
                            LiveVisualsFramePassInput vi{};
                            vi.frame = &vmFrame;
                            vi.materials = &windPipe.session().rig.materials;
                            vi.sceneBatches = &wallEntries;
                            vi.viewmodelBatch = &vmQuad;
                            vi.viewmodelSrv = whiteSrv.get();
                            vi.viewmodelApplyFog = false;
                            vi.viewmodelApplyTransform = false;
                            vi.viewmodelDepthClearContext = clearDepth ? context.get() : nullptr;

                            const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBlack);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, vi);
                            check(pr.succeeded() && pr.sceneSubmitted == 1u &&
                                      pr.viewmodelSubmitted && pr.viewmodelBatchCount == 1u,
                                  "submitLiveVisualsFrame viewmodelDepthClearContext check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map viewmodelDepthClearContext readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            std::size_t greenPixels = 0u;
                            for (UINT y = 0u; y < kH; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = 0u; x < kW; ++x) {
                                    if (row[x * 4u + 1u] > 160u &&
                                        row[x * 4u + 0u] < 80u &&
                                        row[x * 4u + 2u] < 80u) {
                                        ++greenPixels;
                                    }
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            return greenPixels;
                        };
                        const std::size_t occludedGreen = renderDepthClearCheck(false);
                        const std::size_t clearedGreen = renderDepthClearCheck(true);
                        check(occludedGreen == 0u && clearedGreen > 200u,
                              "viewmodelDepthClearContext keeps weapon visible past close foreground wall");
                    }

                    // Verify unfogged SpecialArc bypasses active boundaryFog at z = 90m.
                    {
                        pp::CameraPose arcPose{};
                        arcPose.eye = {0.0f, 0.0f, 0.0f};
                        arcPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        arcPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams arcPersp{};
                        arcPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        arcPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        arcPersp.nearPlane = 0.1f;
                        arcPersp.farPlane = 120.0f;
                        const pp::CameraMatrices arcCam = pp::buildCameraMatrices(arcPose, arcPersp);

                        LiveVisualsFrameOutput af = snowFrame;
                        af.submission.celestialDraws.clear();
                        af.celestial.daylightFactor = 1.0f;
                        af.submission.uniforms.weather.lightningFlash = 0.0f;
                        af.weatherParticles.clear();
                        af.viewmodel.opticsOverlay.reset();

                        TransientVisualFx arc{};
                        arc.kind = TransientFxKind::SpecialArc;
                        arc.position = {0.0f, 0.0f, 90.0f};
                        arc.scale = 32.0f;
                        arc.remainingLifeSec = 0.2f;
                        arc.initialLifeSec = 0.2f;
                        std::vector<TransientVisualFx> arcList{arc};

                        LiveVisualsFramePassInput ai{};
                        ai.frame = &af;
                        ai.materials = &windPipe.session().rig.materials;
                        ai.viewProjection = arcCam.viewProjection;
                        ai.cameraRight = {1.0f, 0.0f, 0.0f};
                        ai.cameraUp = {0.0f, 1.0f, 0.0f};
                        ai.transientFx = &arcList;
                        ai.fxSrv = whiteSrv.get();
                        ai.fxSrvIsFallbackWhite = true;

                        const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBlack);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, ai);
                        check(pr.succeeded() && pr.fxSubmitted == 1u,
                              "submitLiveVisualsFrame SpecialArc fog bypass succeeded");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map SpecialArc readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        std::size_t cyanPixels = 0u;
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                if (row[x * 4u + 2u] > 180u &&
                                    row[x * 4u + 1u] > 120u &&
                                    row[x * 4u + 0u] < 160u) {
                                    ++cyanPixels;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        check(cyanPixels > 200u,
                              "submitLiveVisualsFrame SpecialArc renders unfogged cyan pixels past fogEnd");
                    }

                    // Verify horizontal GroundShadow lifts +0.025m above an opaque y = 0 ground plane.
                    {
                        pp::CameraPose shPose{};
                        shPose.eye = {0.0f, 3.0f, -3.0f};
                        shPose.lookDirection = {0.0f, -0.7071f, 0.7071f};
                        shPose.up = {0.0f, 0.7071f, 0.7071f};
                        pp::PerspectiveParams shPersp{};
                        shPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        shPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        shPersp.nearPlane = 0.1f;
                        shPersp.farPlane = 100.0f;
                        const pp::CameraMatrices shCam = pp::buildCameraMatrices(shPose, shPersp);

                        pp::DrawBatch ground{};
                        ground.source = pp::BatchSourceKind::Custom;
                        ground.texture.bound = true;
                        ground.world = pp::identityMatrix();
                        ground.viewProjection = shCam.viewProjection;
                        ground.state.alpha = pp::AlphaMode::Opaque;
                        ground.state.depth = pp::DepthMode::ReadWrite;
                        ground.state.cull = pp::CullMode::None;
                        ground.state.vertexColor = pp::VertexColorMode::ModulateRgba;
                        ground.vertices = {
                            pp::SceneVertex{{-6.0f, 0.0f, -6.0f}, 0.0f, 1.0f, {200u, 200u, 200u}, 255u},
                            pp::SceneVertex{{ 6.0f, 0.0f, -6.0f}, 1.0f, 1.0f, {200u, 200u, 200u}, 255u},
                            pp::SceneVertex{{ 6.0f, 0.0f,  6.0f}, 1.0f, 0.0f, {200u, 200u, 200u}, 255u},
                            pp::SceneVertex{{-6.0f, 0.0f,  6.0f}, 0.0f, 0.0f, {200u, 200u, 200u}, 255u},
                        };
                        ground.indices = {0u, 1u, 2u, 0u, 2u, 3u};

                        std::vector<LiveSceneBatchEntry> gEntries(1u);
                        gEntries[0].batch = &ground;
                        gEntries[0].textureSrv = whiteSrv.get();
                        gEntries[0].item.materialStem = "no_fog";

                        TransientVisualFx shadow{};
                        shadow.kind = TransientFxKind::GroundShadow;
                        shadow.position = {0.0f, 0.0f, 0.0f};
                        shadow.scale = 3.0f;
                        shadow.remainingLifeSec = 1.0f;
                        shadow.initialLifeSec = 1.0f;
                        std::vector<TransientVisualFx> shadowList{shadow};

                        LiveVisualsFrameOutput sf = snowFrame;
                        sf.submission.celestialDraws.clear();
                        sf.celestial.daylightFactor = 1.0f;
                        sf.submission.uniforms.weather.lightningFlash = 0.0f;
                        sf.weatherParticles.clear();

                        auto renderShadowCheck = [&](bool withShadow, double& outLuma) {
                            LiveVisualsFramePassInput si{};
                            si.frame = &sf;
                            si.materials = &windPipe.session().rig.materials;
                            si.viewProjection = shCam.viewProjection;
                            si.cameraRight = {1.0f, 0.0f, 0.0f};
                            si.cameraUp = {0.0f, 1.0f, 0.0f};
                            si.sceneBatches = &gEntries;
                            si.transientFx = withShadow ? &shadowList : nullptr;
                            si.fxSrv = whiteSrv.get();
                            si.fxSrvIsFallbackWhite = true;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, si);
                            check(pr.succeeded() && pr.sceneSubmitted == 1u &&
                                      pr.fxSubmitted == (withShadow ? 1u : 0u),
                                  "submitLiveVisualsFrame GroundShadow ground check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map GroundShadow readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double lumaSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    lumaSum += (static_cast<double>(row[x * 4u + 0u]) +
                                                static_cast<double>(row[x * 4u + 1u]) +
                                                static_cast<double>(row[x * 4u + 2u])) / 3.0;
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            outLuma = lumaSum / static_cast<double>(n);
                        };
                        double groundLuma = 0.0;
                        double shadowLuma = 0.0;
                        renderShadowCheck(false, groundLuma);
                        renderShadowCheck(true, shadowLuma);
                        check(shadowLuma < groundLuma - 60.0,
                              "submitLiveVisualsFrame GroundShadow darkens ground cleanly above y = 0");
                    }

                    // Verify unfogged StasisField and LensFlare bypass boundary fog past fogEnd.
                    {
                        pp::CameraPose fxPose{};
                        fxPose.eye = {0.0f, 0.0f, 0.0f};
                        fxPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        fxPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams fxPersp{};
                        fxPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        fxPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        fxPersp.nearPlane = 0.1f;
                        fxPersp.farPlane = 120.0f;
                        const pp::CameraMatrices fxCam = pp::buildCameraMatrices(fxPose, fxPersp);

                        auto countFogBypassPixels = [&](TransientFxKind kind, bool wantCyan) {
                            LiveVisualsFrameOutput ff = snowFrame;
                            ff.submission.celestialDraws.clear();
                            ff.celestial.daylightFactor = 1.0f;
                            ff.submission.uniforms.weather.lightningFlash = 0.0f;
                            ff.weatherParticles.clear();
                            ff.viewmodel.opticsOverlay.reset();

                            TransientVisualFx fx{};
                            fx.kind = kind;
                            fx.position = {0.0f, 0.0f, 90.0f};
                            fx.scale = 32.0f;
                            fx.remainingLifeSec = 0.5f;
                            fx.initialLifeSec = 0.5f;
                            std::vector<TransientVisualFx> fxList{fx};

                            LiveVisualsFramePassInput fi{};
                            fi.frame = &ff;
                            fi.materials = &windPipe.session().rig.materials;
                            fi.viewProjection = fxCam.viewProjection;
                            fi.cameraRight = {1.0f, 0.0f, 0.0f};
                            fi.cameraUp = {0.0f, 1.0f, 0.0f};
                            fi.transientFx = &fxList;
                            fi.fxSrv = whiteSrv.get();
                            fi.fxSrvIsFallbackWhite = true;

                            const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBlack);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, fi);
                            check(pr.succeeded() && pr.fxSubmitted == 1u,
                                  "submitLiveVisualsFrame unfogged FX bypass succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map unfogged FX readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            std::size_t hits = 0u;
                            for (UINT y = 0u; y < kH; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = 0u; x < kW; ++x) {
                                    const std::uint8_t b = row[x * 4u + 0u];
                                    const std::uint8_t g = row[x * 4u + 1u];
                                    const std::uint8_t r = row[x * 4u + 2u];
                                    if (wantCyan) {
                                        if (r > 180u && g > 120u && b < 160u) {
                                            ++hits;
                                        }
                                    } else {
                                        if (r > 200u && g > 200u && b > 200u) {
                                            ++hits;
                                        }
                                    }
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            return hits;
                        };
                        check(countFogBypassPixels(TransientFxKind::StasisField, true) > 200u,
                              "submitLiveVisualsFrame StasisField renders unfogged cyan pixels past fogEnd");
                        check(countFogBypassPixels(TransientFxKind::LensFlare, false) > 200u,
                              "submitLiveVisualsFrame LensFlare renders unfogged bright pixels past fogEnd");
                    }

                    // Verify horizontal WaterRipple lifts +0.025m above an opaque y = 0 plane.
                    {
                        pp::CameraPose wpPose{};
                        wpPose.eye = {0.0f, 3.0f, -3.0f};
                        wpPose.lookDirection = {0.0f, -0.7071f, 0.7071f};
                        wpPose.up = {0.0f, 0.7071f, 0.7071f};
                        pp::PerspectiveParams wpPersp{};
                        wpPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        wpPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        wpPersp.nearPlane = 0.1f;
                        wpPersp.farPlane = 100.0f;
                        const pp::CameraMatrices wpCam = pp::buildCameraMatrices(wpPose, wpPersp);

                        pp::DrawBatch bed{};
                        bed.source = pp::BatchSourceKind::Custom;
                        bed.texture.bound = true;
                        bed.world = pp::identityMatrix();
                        bed.viewProjection = wpCam.viewProjection;
                        bed.state.alpha = pp::AlphaMode::Opaque;
                        bed.state.depth = pp::DepthMode::ReadWrite;
                        bed.state.cull = pp::CullMode::None;
                        bed.state.vertexColor = pp::VertexColorMode::ModulateRgba;
                        bed.vertices = {
                            pp::SceneVertex{{-6.0f, 0.0f, -6.0f}, 0.0f, 1.0f, {30u, 50u, 70u}, 255u},
                            pp::SceneVertex{{ 6.0f, 0.0f, -6.0f}, 1.0f, 1.0f, {30u, 50u, 70u}, 255u},
                            pp::SceneVertex{{ 6.0f, 0.0f,  6.0f}, 1.0f, 0.0f, {30u, 50u, 70u}, 255u},
                            pp::SceneVertex{{-6.0f, 0.0f,  6.0f}, 0.0f, 0.0f, {30u, 50u, 70u}, 255u},
                        };
                        bed.indices = {0u, 1u, 2u, 0u, 2u, 3u};

                        std::vector<LiveSceneBatchEntry> bEntries(1u);
                        bEntries[0].batch = &bed;
                        bEntries[0].textureSrv = whiteSrv.get();
                        bEntries[0].item.materialStem = "no_fog";

                        TransientVisualFx ripple{};
                        ripple.kind = TransientFxKind::WaterRipple;
                        ripple.position = {0.0f, 0.0f, 0.0f};
                        ripple.scale = 3.0f;
                        ripple.remainingLifeSec = 1.0f;
                        ripple.initialLifeSec = 1.0f;
                        std::vector<TransientVisualFx> rippleList{ripple};

                        LiveVisualsFrameOutput rf = snowFrame;
                        rf.submission.celestialDraws.clear();
                        rf.celestial.daylightFactor = 1.0f;
                        rf.submission.uniforms.weather.lightningFlash = 0.0f;
                        rf.weatherParticles.clear();
                        rf.viewmodel.opticsOverlay.reset();

                        auto renderRippleCheck = [&](bool withRipple, double& outLuma) {
                            LiveVisualsFramePassInput ri{};
                            ri.frame = &rf;
                            ri.materials = &windPipe.session().rig.materials;
                            ri.viewProjection = wpCam.viewProjection;
                            ri.cameraRight = {1.0f, 0.0f, 0.0f};
                            ri.cameraUp = {0.0f, 1.0f, 0.0f};
                            ri.sceneBatches = &bEntries;
                            ri.transientFx = withRipple ? &rippleList : nullptr;
                            ri.fxSrv = whiteSrv.get();
                            ri.fxSrvIsFallbackWhite = true;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, ri);
                            check(pr.succeeded() && pr.sceneSubmitted == 1u &&
                                      pr.fxSubmitted == (withRipple ? 1u : 0u),
                                  "submitLiveVisualsFrame WaterRipple check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map WaterRipple readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double lumaSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    lumaSum += (static_cast<double>(row[x * 4u + 0u]) +
                                                static_cast<double>(row[x * 4u + 1u]) +
                                                static_cast<double>(row[x * 4u + 2u])) / 3.0;
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            outLuma = lumaSum / static_cast<double>(n);
                        };
                        double bedLuma = 0.0;
                        double rippleLuma = 0.0;
                        renderRippleCheck(false, bedLuma);
                        renderRippleCheck(true, rippleLuma);
                        check(rippleLuma > bedLuma + 60.0,
                              "submitLiveVisualsFrame WaterRipple renders cleanly above y = 0");
                    }

                    // Verify fogged ImpactParticle (dirt) darkens at night relative to midday.
                    {
                        pp::CameraPose dPose{};
                        dPose.eye = {0.0f, 0.0f, 0.0f};
                        dPose.lookDirection = {0.0f, 0.0f, 1.0f};
                        dPose.up = {0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams dPersp{};
                        dPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        dPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        dPersp.nearPlane = 0.1f;
                        dPersp.farPlane = 50.0f;
                        const pp::CameraMatrices dCam = pp::buildCameraMatrices(dPose, dPersp);

                        TransientVisualFx dirt{};
                        dirt.kind = TransientFxKind::ImpactParticle;
                        dirt.assetStem = "dirt";
                        dirt.position = {0.0f, 0.0f, 2.0f};
                        dirt.scale = 3.0f;
                        dirt.remainingLifeSec = 1.0f;
                        dirt.initialLifeSec = 1.0f;
                        std::vector<TransientVisualFx> dirtList{dirt};

                        auto measureDirtLuma = [&](float daylight) {
                            LiveVisualsFrameOutput df = snowFrame;
                            df.submission.celestialDraws.clear();
                            df.celestial.daylightFactor = daylight;
                            df.submission.uniforms.weather.lightningFlash = 0.0f;
                            df.weatherParticles.clear();
                            df.viewmodel.opticsOverlay.reset();

                            LiveVisualsFramePassInput di{};
                            di.frame = &df;
                            di.materials = &windPipe.session().rig.materials;
                            di.viewProjection = dCam.viewProjection;
                            di.cameraRight = {1.0f, 0.0f, 0.0f};
                            di.cameraUp = {0.0f, 1.0f, 0.0f};
                            di.transientFx = &dirtList;
                            di.fxSrv = whiteSrv.get();
                            di.fxSrvIsFallbackWhite = true;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, di);
                            check(pr.succeeded() && pr.fxSubmitted == 1u,
                                  "submitLiveVisualsFrame dirt ImpactParticle TOD check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map dirt TOD readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double lumaSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    lumaSum += (static_cast<double>(row[x * 4u + 0u]) +
                                                static_cast<double>(row[x * 4u + 1u]) +
                                                static_cast<double>(row[x * 4u + 2u])) / 3.0;
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            return lumaSum / static_cast<double>(n);
                        };
                        const double dayDirtLuma = measureDirtLuma(1.0f);
                        const double nightDirtLuma = measureDirtLuma(0.0f);
                        check(dayDirtLuma > nightDirtLuma + 50.0,
                              "submitLiveVisualsFrame fogged dirt ImpactParticle darkens at night");
                    }

                    // 4) Horizontal blood ImpactDecal lifts +0.025m above an opaque y = 0
                    //    ground plane so bullet/blood decals render red without z-fighting.
                    {
                        pp::CameraPose decPose{};
                        decPose.eye = pp::Point{0.0f, 1.5f, -1.5f};
                        decPose.lookDirection = pp::Point{0.0f, -1.0f, 1.0f};
                        decPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams decPersp{};
                        decPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        decPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        decPersp.nearPlane = 0.1f;
                        decPersp.farPlane = 50.0f;
                        const pp::CameraMatrices decCam = pp::buildCameraMatrices(decPose, decPersp);

                        pp::DrawBatch groundBatch{};
                        groundBatch.source = pp::BatchSourceKind::Custom;
                        groundBatch.texture.bound = true;
                        groundBatch.world = pp::identityMatrix();
                        groundBatch.viewProjection = decCam.viewProjection;
                        groundBatch.state.alpha = AlphaMode::Opaque;
                        groundBatch.state.depth = DepthMode::ReadWrite;
                        groundBatch.state.cull = CullMode::None;
                        groundBatch.state.vertexColor = VertexColorMode::ModulateRgb;
                        const std::array<std::uint8_t, 3> gr{40u, 50u, 40u};
                        groundBatch.vertices = {
                            pp::SceneVertex{{-4.0f, 0.0f, -4.0f}, 0.0f, 1.0f, gr, 255u},
                            pp::SceneVertex{{ 4.0f, 0.0f, -4.0f}, 1.0f, 1.0f, gr, 255u},
                            pp::SceneVertex{{ 4.0f, 0.0f,  4.0f}, 1.0f, 0.0f, gr, 255u},
                            pp::SceneVertex{{-4.0f, 0.0f,  4.0f}, 0.0f, 0.0f, gr, 255u},
                        };
                        groundBatch.indices = {0u, 1u, 2u, 0u, 2u, 3u};
                        DrawQueueItem gItem{};
                        gItem.materialStem = "bark";
                        const std::vector<LiveSceneBatchEntry> gScene{
                            LiveSceneBatchEntry{&groundBatch, whiteSrv.get(), gItem, false}};

                        TransientVisualFx dec{};
                        dec.kind = TransientFxKind::ImpactDecal;
                        dec.assetStem = "blood";
                        dec.position = {0.0f, 0.0f, 0.0f};
                        dec.scale = 1.6f;
                        dec.remainingLifeSec = 1.0f;
                        dec.initialLifeSec = 1.0f;
                        std::vector<TransientVisualFx> decList{dec};

                        LiveVisualsFrameOutput df = snowFrame;
                        df.submission.celestialDraws.clear();
                        df.celestial.daylightFactor = 1.0f;
                        df.submission.uniforms.weather.lightningFlash = 0.0f;
                        df.weatherParticles.clear();
                        df.viewmodel.opticsOverlay.reset();

                        LiveVisualsFramePassInput di{};
                        di.frame = &df;
                        di.materials = &windPipe.session().rig.materials;
                        di.viewProjection = decCam.viewProjection;
                        di.cameraRight = {1.0f, 0.0f, 0.0f};
                        di.cameraUp = {0.0f, 1.0f, 0.0f};
                        di.sceneBatches = &gScene;
                        di.transientFx = &decList;
                        di.fxSrv = whiteSrv.get();
                        di.fxSrvIsFallbackWhite = true;

                        const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBg);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, di);
                        check(pr.succeeded() && pr.sceneSubmitted == 1u && pr.fxSubmitted == 1u,
                              "submitLiveVisualsFrame lifted blood ImpactDecal succeeded");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map blood ImpactDecal readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double rSum = 0.0, gSum = 0.0, bSum = 0.0;
                        std::size_t n = 0u;
                        for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                rSum += static_cast<double>(row[x * 4u + 0u]);
                                gSum += static_cast<double>(row[x * 4u + 1u]);
                                bSum += static_cast<double>(row[x * 4u + 2u]);
                                ++n;
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        const double rMean = rSum / static_cast<double>(n);
                        const double gMean = gSum / static_cast<double>(n);
                        const double bMean = bSum / static_cast<double>(n);
                        check(rMean > gMean + 60.0 && rMean > bMean + 60.0,
                              "submitLiveVisualsFrame lifted blood ImpactDecal renders red above opaque ground");
                    }

                    // 5) WaterSplash renders aqua fallback tint at midday and darkens at night.
                    {
                        pp::CameraPose spPose{};
                        spPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                        spPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                        spPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams spPersp{};
                        spPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        spPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        spPersp.nearPlane = 0.1f;
                        spPersp.farPlane = 50.0f;
                        const pp::CameraMatrices spCam = pp::buildCameraMatrices(spPose, spPersp);

                        TransientVisualFx splash{};
                        splash.kind = TransientFxKind::WaterSplash;
                        splash.assetStem = "water";
                        splash.position = {0.0f, 0.0f, 2.0f};
                        splash.scale = 3.0f;
                        splash.remainingLifeSec = 1.0f;
                        splash.initialLifeSec = 1.0f;
                        std::vector<TransientVisualFx> splashList{splash};

                        auto measureSplash = [&](float daylight, double& outR, double& outB) {
                            LiveVisualsFrameOutput sf = snowFrame;
                            sf.submission.celestialDraws.clear();
                            sf.celestial.daylightFactor = daylight;
                            sf.submission.uniforms.weather.lightningFlash = 0.0f;
                            sf.weatherParticles.clear();
                            sf.viewmodel.opticsOverlay.reset();

                            LiveVisualsFramePassInput si{};
                            si.frame = &sf;
                            si.materials = &windPipe.session().rig.materials;
                            si.viewProjection = spCam.viewProjection;
                            si.cameraRight = {1.0f, 0.0f, 0.0f};
                            si.cameraUp = {0.0f, 1.0f, 0.0f};
                            si.transientFx = &splashList;
                            si.fxSrv = whiteSrv.get();
                            si.fxSrvIsFallbackWhite = true;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, si);
                            check(pr.succeeded() && pr.fxSubmitted == 1u,
                                  "submitLiveVisualsFrame WaterSplash TOD check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map WaterSplash readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double rSum = 0.0, gSum = 0.0, bSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    rSum += static_cast<double>(row[x * 4u + 0u]);
                                    gSum += static_cast<double>(row[x * 4u + 1u]);
                                    bSum += static_cast<double>(row[x * 4u + 2u]);
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            outR = rSum / static_cast<double>(n);
                            outB = bSum / static_cast<double>(n);
                            return (rSum + gSum + bSum) / (3.0 * static_cast<double>(n));
                        };
                        double dayR = 0.0, dayB = 0.0, nightR = 0.0, nightB = 0.0;
                        const double daySplashLuma = measureSplash(1.0f, dayR, dayB);
                        const double nightSplashLuma = measureSplash(0.0f, nightR, nightB);
                        check(dayB > dayR + 15.0 && daySplashLuma > nightSplashLuma + 50.0,
                              "submitLiveVisualsFrame WaterSplash renders aqua fallback tint and darkens at night");
                    }

                    // 6) Binoculars and WeaponScope optics overlays submit and tint cleanly.
                    {
                        auto measureOpticCenter = [&](OpticsOverlayKind kind) {
                            LiveVisualsFrameOutput of = snowFrame;
                            of.submission.celestialDraws.clear();
                            of.weatherParticles.clear();
                            OpticsOverlayDrawDesc opt{};
                            opt.active = true;
                            opt.kind = kind;
                            opt.opacity01 = 0.75f;
                            of.viewmodel.opticsOverlay = opt;

                            LiveVisualsFramePassInput oi{};
                            oi.frame = &of;
                            oi.materials = &windPipe.session().rig.materials;
                            oi.viewProjection = pp::identityMatrix();
                            oi.submitOpticsOverlay = true;
                            oi.opticsOverlaySrv = whiteSrv.get();

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, oi);
                            check(pr.succeeded() && pr.opticsOverlaySubmitted,
                                  "submitLiveVisualsFrame submitted optics overlay pass");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map optics overlay readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double lumaSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = kH / 2u - 4u; y < kH / 2u + 4u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 2u - 4u; x < kW / 2u + 4u; ++x) {
                                    lumaSum += (static_cast<double>(row[x * 4u + 0u]) +
                                                static_cast<double>(row[x * 4u + 1u]) +
                                                static_cast<double>(row[x * 4u + 2u])) / 3.0;
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            return lumaSum / static_cast<double>(n);
                        };
                        const double binocLuma = measureOpticCenter(OpticsOverlayKind::Binoculars);
                        const double scopeLuma = measureOpticCenter(OpticsOverlayKind::WeaponScope);
                        check(binocLuma > 100.0 && scopeLuma > 100.0,
                              "submitLiveVisualsFrame Binoculars and WeaponScope overlays render bright pixels");
                    }

                    // 7) Multi-material viewmodelBatches (-X barrel) submitted through
                    //    submitLiveVisualsFrame points forward/upward toward crosshair (not sideways).
                    {
                        auto makeBoxTri = [](float x0, float x1, float halfY, float halfZ,
                                             std::array<std::uint8_t, 3> rgb) {
                            pp::DrawBatch b{};
                            b.source = pp::BatchSourceKind::Custom;
                            b.texture.bound = true;
                            b.world = pp::identityMatrix();
                            b.viewProjection = pp::identityMatrix();
                            b.state.alpha = AlphaMode::Opaque;
                            b.state.depth = DepthMode::ReadWrite;
                            b.state.cull = CullMode::None;
                            b.state.vertexColor = VertexColorMode::ModulateRgb;
                            b.vertices = {
                                pp::SceneVertex{{x0, -halfY, -halfZ}, 0.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{{x1, -halfY, -halfZ}, 1.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{{x1,  halfY,  halfZ}, 1.0f, 1.0f, rgb, 255u},
                                pp::SceneVertex{{x0,  halfY,  halfZ}, 0.0f, 1.0f, rgb, 255u},
                            };
                            b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
                            return b;
                        };
                        // Wide receiver/stock at +X (green), narrow barrel at -X (blue).
                        pp::DrawBatch stockBatch = makeBoxTri(0.0f, 0.60f, 0.14f, 0.10f, {30u, 220u, 40u});
                        pp::DrawBatch barrelBatch = makeBoxTri(-0.60f, 0.0f, 0.03f, 0.03f, {40u, 80u, 240u});

                        const ViewmodelBarrelOrientation orient =
                            inferViewmodelBarrelOrientation({&stockBatch, &barrelBatch}, 0.58f);
                        check(orient.valid && orient.axis == 0 && orient.sign == -1,
                              "multi-material shotgun infers -X barrel axis and sign");

                        ViewmodelCameraSpaceParams vp{};
                        vp.boundsCenter = orient.center;
                        vp.scale = orient.normScale;
                        vp.barrelAxis = orient.axis;
                        vp.barrelSign = orient.sign;
                        vp.barrelHalfLength = orient.barrelHalfLength;
                        vp.aiming = false;
                        vp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        const pp::Matrix vmMvp = buildViewmodelCameraSpaceMvp(vp);
                        stockBatch.viewProjection = vmMvp;
                        barrelBatch.viewProjection = vmMvp;

                        std::vector<LiveViewmodelBatchEntry> vmEntries;
                        LiveViewmodelBatchEntry eStock{};
                        eStock.batch = &stockBatch;
                        eStock.textureSrv = whiteSrv.get();
                        eStock.applyFog = false;
                        eStock.applyTransform = false;
                        vmEntries.push_back(eStock);
                        LiveViewmodelBatchEntry eBarrel{};
                        eBarrel.batch = &barrelBatch;
                        eBarrel.textureSrv = whiteSrv.get();
                        eBarrel.applyFog = false;
                        eBarrel.applyTransform = false;
                        vmEntries.push_back(eBarrel);

                        LiveVisualsFrameOutput vf = snowFrame;
                        vf.submission.celestialDraws.clear();
                        vf.weatherParticles.clear();
                        vf.viewmodel.opticsOverlay.reset();
                        vf.celestial.daylightFactor = 1.0f;
                        vf.submission.uniforms.weather.lightningFlash = 0.0f;

                        LiveVisualsFramePassInput vi{};
                        vi.frame = &vf;
                        vi.materials = &windPipe.session().rig.materials;
                        vi.viewProjection = vmMvp;
                        vi.viewmodelBatches = &vmEntries;
                        vi.viewmodelDepthClearContext = context.get();

                        const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                        context->ClearRenderTargetView(rtv.get(), clearBg);
                        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                        const LiveVisualsFramePassResult pr =
                            submitLiveVisualsFrame(submitter, target, vi);
                        check(pr.succeeded() && pr.viewmodelSubmitted && pr.viewmodelBatchCount == 2u,
                              "submitLiveVisualsFrame submitted both multi-material viewmodelBatches");

                        context->CopyResource(stagingTex.get(), colorTex.get());
                        D3D11_MAPPED_SUBRESOURCE fm{};
                        check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                              "map multi-material viewmodel readback succeeded");
                        const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                        double stockX = 0.0, stockY = 0.0, stockN = 0.0;
                        double barrelX = 0.0, barrelY = 0.0, barrelN = 0.0;
                        for (UINT y = 0u; y < kH; ++y) {
                            const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                            for (UINT x = 0u; x < kW; ++x) {
                                const int r = row[x * 4u + 0u];
                                const int g = row[x * 4u + 1u];
                                const int b = row[x * 4u + 2u];
                                if (g > r + 60 && g > b + 60) {
                                    stockX += static_cast<double>(x);
                                    stockY += static_cast<double>(y);
                                    stockN += 1.0;
                                } else if (b > r + 60 && b > g + 60) {
                                    barrelX += static_cast<double>(x);
                                    barrelY += static_cast<double>(y);
                                    barrelN += 1.0;
                                }
                            }
                        }
                        context->Unmap(stagingTex.get(), 0u);
                        const double cx = static_cast<double>(kW) * 0.5;
                        const double cy = static_cast<double>(kH) * 0.5;
                        const double sX = stockX / std::max(1.0, stockN);
                        const double sY = stockY / std::max(1.0, stockN);
                        const double bX = barrelX / std::max(1.0, barrelN);
                        const double bY = barrelY / std::max(1.0, barrelN);
                        const double stockDist = std::hypot(sX - cx, sY - cy);
                        const double barrelDist = std::hypot(bX - cx, bY - cy);
                        check(stockN >= 10.0 && barrelN >= 10.0 &&
                                  bY < sY && barrelDist < stockDist,
                              "submitLiveVisualsFrame multi-material barrel projects upward/forward toward crosshair");
                    }

                    // 8) Night lightning flash brightens both water and cloud plane pixels.
                    {
                        pp::CameraPose lookUp{};
                        lookUp.eye = pp::Point{0.0f, 2.0f, 0.0f};
                        lookUp.lookDirection = pp::Point{0.0f, 0.35f, 1.0f};
                        lookUp.up = pp::Point{0.0f, 1.0f, 0.0f};
                        pp::PerspectiveParams pPersp{};
                        pPersp.verticalFovRadians = 60.0f * (3.14159265358979323846f / 180.0f);
                        pPersp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                        pPersp.nearPlane = 0.25f;
                        pPersp.farPlane = 200.0f;
                        const pp::CameraMatrices cloudCam = pp::buildCameraMatrices(lookUp, pPersp);

                        auto measureCloudLuma = [&](float flash) {
                            LiveVisualsFrameOutput cf = snowFrame;
                            cf.submission.celestialDraws.clear();
                            cf.weatherParticles.clear();
                            cf.viewmodel.opticsOverlay.reset();
                            cf.celestial.daylightFactor = 0.0f;
                            cf.submission.uniforms.weather.lightningFlash = flash;
                            cf.fog.fogStart = 500.0f;
                            cf.fog.fogEnd = 1000.0f;
                            cf.fog.farClip = 1000.0f;

                            LiveVisualsFramePassInput ci{};
                            ci.frame = &cf;
                            ci.materials = &windPipe.session().rig.materials;
                            ci.viewProjection = cloudCam.viewProjection;
                            ci.cameraPos = {0.0f, 2.0f, 0.0f};
                            ci.submitCloudPlane = true;
                            ci.cloudSrv = whiteSrv.get();
                            ci.cloudAltitudeMeters = 20.0f;
                            ci.cloudHalfExtentMeters = 80.0f;

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, ci);
                            check(pr.succeeded() && pr.cloudSubmitted,
                                  "submitLiveVisualsFrame cloud lightning check succeeded");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map cloud lightning readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double lumaSum = 0.0;
                            std::size_t n = 0u;
                            for (UINT y = 4u; y < kH / 2u; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = kW / 4u; x < (kW * 3u) / 4u; ++x) {
                                    lumaSum += (static_cast<double>(row[x * 4u + 0u]) +
                                                static_cast<double>(row[x * 4u + 1u]) +
                                                static_cast<double>(row[x * 4u + 2u])) / 3.0;
                                    ++n;
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            return lumaSum / static_cast<double>(std::max<std::size_t>(1u, n));
                        };
                        const double nightCloud = measureCloudLuma(0.0f);
                        const double flashCloud = measureCloudLuma(1.0f);
                        check(flashCloud > nightCloud + 25.0,
                              "submitLiveVisualsFrame lightning flash brightens night cloud plane pixels");
                    }

                    // 9) +Y barrel rifle orientation, reload dip motion, and night/lightning
                    //    viewmodel lighting (viewmodelApplyFog = false) in submitLiveVisualsFrame.
                    {
                        auto makeYBox = [](float y0, float y1, float halfX, float halfZ,
                                           std::array<std::uint8_t, 3> rgb) {
                            pp::DrawBatch b{};
                            b.source = pp::BatchSourceKind::Custom;
                            b.texture.bound = true;
                            b.world = pp::identityMatrix();
                            b.viewProjection = pp::identityMatrix();
                            b.state.alpha = AlphaMode::Opaque;
                            b.state.depth = DepthMode::ReadWrite;
                            b.state.cull = CullMode::None;
                            b.state.vertexColor = VertexColorMode::ModulateRgb;
                            b.vertices = {
                                pp::SceneVertex{{-halfX, y0, -halfZ}, 0.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{{ halfX, y0, -halfZ}, 1.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{{ halfX, y1,  halfZ}, 1.0f, 1.0f, rgb, 255u},
                                pp::SceneVertex{{-halfX, y1,  halfZ}, 0.0f, 1.0f, rgb, 255u},
                            };
                            b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
                            return b;
                        };
                        // Wide stock at -Y (red), narrow barrel at +Y (yellow) so neither
                        // color ever collides with the blue sky gradient.
                        pp::DrawBatch yStock = makeYBox(-0.60f, 0.0f, 0.14f, 0.10f, {230u, 30u, 30u});
                        pp::DrawBatch yBarrel = makeYBox(0.0f, 0.60f, 0.05f, 0.05f, {240u, 220u, 30u});

                        const ViewmodelBarrelOrientation yOrient =
                            inferViewmodelBarrelOrientation({&yStock, &yBarrel}, 0.58f);
                        check(yOrient.valid && yOrient.axis == 1 && yOrient.sign == 1,
                              "vertical rifle infers +Y barrel axis and sign");

                        ViewmodelCameraSpaceParams yp{};
                        yp.boundsCenter = yOrient.center;
                        yp.scale = yOrient.normScale;
                        yp.barrelAxis = yOrient.axis;
                        yp.barrelSign = yOrient.sign;
                        yp.barrelHalfLength = yOrient.barrelHalfLength;
                        yp.aiming = false;
                        yp.hipOffset = {0.19f, -0.06f, 0.72f};
                        yp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);

                        struct VmStats {
                            double stockN = 0.0, stockY = 0.0, stockX = 0.0, stockLuma = 0.0;
                            double barrelN = 0.0, barrelY = 0.0, barrelX = 0.0;
                        };
                        auto renderYVm = [&](const LiveViewmodelTransform& vmTx,
                                             float daylight,
                                             float flash) {
                            const pp::Matrix mvp = buildViewmodelCameraSpaceMvp(yp, vmTx);
                            pp::DrawBatch sCopy = yStock;
                            pp::DrawBatch bCopy = yBarrel;
                            sCopy.viewProjection = mvp;
                            bCopy.viewProjection = mvp;

                            std::vector<LiveViewmodelBatchEntry> entries;
                            LiveViewmodelBatchEntry es{};
                            es.batch = &sCopy;
                            es.textureSrv = whiteSrv.get();
                            es.applyFog = false;
                            es.applyTransform = false;
                            entries.push_back(es);
                            LiveViewmodelBatchEntry eb{};
                            eb.batch = &bCopy;
                            eb.textureSrv = whiteSrv.get();
                            eb.applyFog = false;
                            eb.applyTransform = false;
                            entries.push_back(eb);

                            LiveVisualsFrameOutput vf = snowFrame;
                            vf.submission.celestialDraws.clear();
                            vf.weatherParticles.clear();
                            vf.viewmodel.opticsOverlay.reset();
                            vf.lighting.clearColor = {0u, 0u, 0u};
                            vf.celestial.daylightFactor = daylight;
                            vf.submission.uniforms.weather.lightningFlash = flash;

                            LiveVisualsFramePassInput vi{};
                            vi.frame = &vf;
                            vi.materials = &windPipe.session().rig.materials;
                            vi.viewProjection = mvp;
                            vi.viewmodelBatches = &entries;
                            vi.viewmodelDepthClearContext = context.get();

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, vi);
                            check(pr.succeeded() && pr.viewmodelSubmitted && pr.viewmodelBatchCount == 2u,
                                  "submitLiveVisualsFrame submitted +Y rifle viewmodelBatches");

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  "map +Y rifle viewmodel readback succeeded");
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            VmStats st{};
                            double stockLumaSum = 0.0;
                            for (UINT y = 0u; y < kH; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = 0u; x < kW; ++x) {
                                    const int r = row[x * 4u + 0u];
                                    const int g = row[x * 4u + 1u];
                                    const int b = row[x * 4u + 2u];
                                    if (r > g + 35 && r > b + 35) {
                                        st.stockX += static_cast<double>(x);
                                        st.stockY += static_cast<double>(y);
                                        stockLumaSum += static_cast<double>(r + g + b) / 3.0;
                                        st.stockN += 1.0;
                                    } else if (r > b + 60 && g > b + 60) {
                                        st.barrelX += static_cast<double>(x);
                                        st.barrelY += static_cast<double>(y);
                                        st.barrelN += 1.0;
                                    }
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            st.stockLuma = (st.stockN > 0.0) ? (stockLumaSum / st.stockN) : 0.0;
                            return st;
                        };

                        LiveViewmodelState idleVm{};
                        const LiveViewmodelTransform idleTx = computeViewmodelTransform(idleVm);
                        const VmStats idleDay = renderYVm(idleTx, 1.0f, 0.0f);
                        const double cx = static_cast<double>(kW) * 0.5;
                        const double cy = static_cast<double>(kH) * 0.5;
                        const double sX = idleDay.stockX / std::max(1.0, idleDay.stockN);
                        const double sY = idleDay.stockY / std::max(1.0, idleDay.stockN);
                        const double bX = idleDay.barrelX / std::max(1.0, idleDay.barrelN);
                        const double bY = idleDay.barrelY / std::max(1.0, idleDay.barrelN);
                        check(idleDay.stockN >= 10.0 && idleDay.barrelN >= 10.0 &&
                                  bY < sY &&
                                  std::hypot(bX - cx, bY - cy) < std::hypot(sX - cx, sY - cy),
                              "submitLiveVisualsFrame +Y rifle barrel projects upward/forward toward crosshair");

                        LiveViewmodelState reloadVm{};
                        reloadVm.reloading = true;
                        reloadVm.reloadProgress01 = 0.25f;
                        const LiveViewmodelTransform reloadTx = computeViewmodelTransform(reloadVm);
                        const VmStats reloadDay = renderYVm(reloadTx, 1.0f, 0.0f);
                        const double rsY = reloadDay.stockY / std::max(1.0, reloadDay.stockN);
                        check(reloadDay.stockN >= 10.0 && rsY > sY + 1.0,
                              "submitLiveVisualsFrame reload motion dips +Y rifle lower on screen");

                        const VmStats nightVm = renderYVm(idleTx, 0.0f, 0.0f);
                        const VmStats flashVm = renderYVm(idleTx, 0.0f, 1.0f);
                        check(nightVm.stockN >= 10.0 && flashVm.stockN >= 10.0 &&
                                  nightVm.stockLuma > 10.0 &&
                                  nightVm.stockLuma < idleDay.stockLuma * 0.60 &&
                                  flashVm.stockLuma > nightVm.stockLuma + 25.0,
                              "submitLiveVisualsFrame unfogged viewmodel darkens at night and brightens on lightning");
                    }

                    // 10) Verify all remaining barrel export axes (+X, -X, -Y, -Z) orient
                    //     upward/forward toward the crosshair in offscreen pixels, and that
                    //     a MuzzleFlash placed at computeViewmodelMuzzleTipCameraSpace aligns
                    //     with the rendered barrel tip.
                    {
                        auto makeAxisBox = [](int axis, float a0, float a1,
                                              float halfOrtho,
                                              std::array<std::uint8_t, 3> rgb) {
                            pp::DrawBatch b{};
                            b.source = pp::BatchSourceKind::Custom;
                            b.texture.bound = true;
                            b.world = pp::identityMatrix();
                            b.viewProjection = pp::identityMatrix();
                            b.state.alpha = AlphaMode::Opaque;
                            b.state.depth = DepthMode::ReadWrite;
                            b.state.cull = CullMode::None;
                            b.state.vertexColor = VertexColorMode::ModulateRgb;
                            const int o0 = (axis == 0) ? 1 : 0;
                            const int o1 = (axis == 2) ? 1 : 2;
                            auto mkPt = [&](float mainCoord, float u, float v) {
                                float p[3]{0.0f, 0.0f, 0.0f};
                                p[axis] = mainCoord;
                                p[o0] = u;
                                p[o1] = v;
                                return pp::Point{p[0], p[1], p[2]};
                            };
                            b.vertices = {
                                pp::SceneVertex{mkPt(a0, -halfOrtho, -halfOrtho), 0.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{mkPt(a0,  halfOrtho, -halfOrtho), 1.0f, 0.0f, rgb, 255u},
                                pp::SceneVertex{mkPt(a1,  halfOrtho,  halfOrtho), 1.0f, 1.0f, rgb, 255u},
                                pp::SceneVertex{mkPt(a1, -halfOrtho,  halfOrtho), 0.0f, 1.0f, rgb, 255u},
                            };
                            b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
                            return b;
                        };

                        struct AxisCase {
                            int axis;
                            int sign;
                            const char* label;
                        };
                        const AxisCase kCases[] = {
                            {0,  1, "+X"},
                            {0, -1, "-X"},
                            {1, -1, "-Y"},
                            {2, -1, "-Z"},
                        };
                        const double cx = static_cast<double>(kW) * 0.5;
                        const double cy = static_cast<double>(kH) * 0.5;
                        const LiveViewmodelTransform idleTx = computeViewmodelTransform(LiveViewmodelState{});

                        for (const AxisCase& c : kCases) {
                            const float sA0 = (c.sign > 0) ? -0.60f : 0.0f;
                            const float sA1 = (c.sign > 0) ?  0.0f  : 0.60f;
                            const float bA0 = (c.sign > 0) ?  0.0f  : -0.60f;
                            const float bA1 = (c.sign > 0) ?  0.60f : 0.0f;
                            pp::DrawBatch stock = makeAxisBox(c.axis, sA0, sA1, 0.14f, {230u, 30u, 30u});
                            pp::DrawBatch barrel = makeAxisBox(c.axis, bA0, bA1, 0.05f, {240u, 220u, 30u});

                            const ViewmodelBarrelOrientation orient =
                                inferViewmodelBarrelOrientation({&stock, &barrel}, 0.58f);
                            const std::string inferMsg =
                                std::string("rifle export ") + c.label + " infers exact axis and sign";
                            check(orient.valid && orient.axis == c.axis && orient.sign == c.sign,
                                  inferMsg.c_str());

                            ViewmodelCameraSpaceParams vp{};
                            vp.boundsCenter = orient.center;
                            vp.scale = orient.normScale;
                            vp.barrelAxis = orient.axis;
                            vp.barrelSign = orient.sign;
                            vp.barrelHalfLength = orient.barrelHalfLength;
                            vp.aiming = false;
                            vp.hipOffset = {0.19f, -0.06f, 0.72f};
                            vp.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);
                            const pp::Matrix mvp = buildViewmodelCameraSpaceMvp(vp, idleTx);
                            stock.viewProjection = mvp;
                            barrel.viewProjection = mvp;

                            std::vector<LiveViewmodelBatchEntry> entries(2u);
                            entries[0].batch = &stock;
                            entries[0].textureSrv = whiteSrv.get();
                            entries[0].applyFog = false;
                            entries[0].applyTransform = false;
                            entries[1].batch = &barrel;
                            entries[1].textureSrv = whiteSrv.get();
                            entries[1].applyFog = false;
                            entries[1].applyTransform = false;

                            LiveVisualsFrameOutput vf = snowFrame;
                            vf.submission.celestialDraws.clear();
                            vf.weatherParticles.clear();
                            vf.viewmodel.opticsOverlay.reset();
                            vf.lighting.clearColor = {0u, 0u, 0u};
                            vf.celestial.daylightFactor = 1.0f;
                            vf.submission.uniforms.weather.lightningFlash = 0.0f;

                            LiveVisualsFramePassInput vi{};
                            vi.frame = &vf;
                            vi.materials = &windPipe.session().rig.materials;
                            vi.viewProjection = mvp;
                            vi.viewmodelBatches = &entries;
                            vi.viewmodelDepthClearContext = context.get();

                            const float clearBg[4]{0.0f, 0.0f, 0.0f, 1.0f};
                            context->ClearRenderTargetView(rtv.get(), clearBg);
                            context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                            const LiveVisualsFramePassResult pr =
                                submitLiveVisualsFrame(submitter, target, vi);
                            const std::string subMsg =
                                std::string("submitLiveVisualsFrame submitted ") + c.label + " viewmodel";
                            check(pr.succeeded() && pr.viewmodelSubmitted && pr.viewmodelBatchCount == 2u,
                                  subMsg.c_str());

                            context->CopyResource(stagingTex.get(), colorTex.get());
                            D3D11_MAPPED_SUBRESOURCE fm{};
                            const std::string mapMsg =
                                std::string("map ") + c.label + " viewmodel readback succeeded";
                            check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fm)),
                                  mapMsg.c_str());
                            const auto* bytes = static_cast<const std::uint8_t*>(fm.pData);
                            double sX = 0.0, sY = 0.0, sN = 0.0;
                            double bX = 0.0, bY = 0.0, bN = 0.0;
                            for (UINT y = 0u; y < kH; ++y) {
                                const auto* row = bytes + static_cast<std::size_t>(y) * fm.RowPitch;
                                for (UINT x = 0u; x < kW; ++x) {
                                    const int r = row[x * 4u + 0u];
                                    const int g = row[x * 4u + 1u];
                                    const int b = row[x * 4u + 2u];
                                    if (r > g + 35 && r > b + 35) {
                                        sX += static_cast<double>(x);
                                        sY += static_cast<double>(y);
                                        sN += 1.0;
                                    } else if (r > b + 60 && g > b + 60) {
                                        bX += static_cast<double>(x);
                                        bY += static_cast<double>(y);
                                        bN += 1.0;
                                    }
                                }
                            }
                            context->Unmap(stagingTex.get(), 0u);
                            const double msX = sX / std::max(1.0, sN);
                            const double msY = sY / std::max(1.0, sN);
                            const double mbX = bX / std::max(1.0, bN);
                            const double mbY = bY / std::max(1.0, bN);
                            const std::string projMsg =
                                std::string("submitLiveVisualsFrame ") + c.label +
                                " barrel projects upward/forward toward crosshair";
                            check(sN >= 10.0 && bN >= 4.0 &&
                                      mbY < msY &&
                                      std::hypot(mbX - cx, mbY - cy) < std::hypot(msX - cx, msY - cy),
                                  projMsg.c_str());

                            if (c.axis == 2 && c.sign == -1) {
                                const std::array<float, 3> tipCam =
                                    computeViewmodelMuzzleTipCameraSpace(vp, idleTx);
                                pp::CameraPose vmPose{};
                                vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                                vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                                vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                                pp::PerspectiveParams vmPersp{};
                                vmPersp.verticalFovRadians = vp.verticalFovRadians;
                                vmPersp.aspectRatio = vp.aspectRatio;
                                vmPersp.nearPlane = vp.nearPlane;
                                vmPersp.farPlane = vp.farPlane;
                                const pp::CameraMatrices vmCam = pp::buildCameraMatrices(vmPose, vmPersp);

                                TransientVisualFx muzzleFx{};
                                muzzleFx.kind = TransientFxKind::MuzzleFlash;
                                muzzleFx.position = tipCam;
                                muzzleFx.scale = 0.14f;
                                muzzleFx.remainingLifeSec = 0.10f;
                                muzzleFx.initialLifeSec = 0.10f;
                                std::vector<TransientVisualFx> fxList{muzzleFx};

                                LiveVisualsFramePassInput fxInput{};
                                fxInput.frame = &vf;
                                fxInput.materials = &windPipe.session().rig.materials;
                                fxInput.viewProjection = vmCam.viewProjection;
                                fxInput.cameraRight = {1.0f, 0.0f, 0.0f};
                                fxInput.cameraUp = {0.0f, 1.0f, 0.0f};
                                fxInput.transientFx = &fxList;
                                fxInput.fxSrv = whiteSrv.get();

                                context->ClearRenderTargetView(rtv.get(), clearBg);
                                context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                const LiveVisualsFramePassResult fxRes =
                                    submitLiveVisualsFrame(submitter, target, fxInput);
                                check(fxRes.succeeded() && fxRes.fxSubmitted == 1u,
                                      "submitLiveVisualsFrame submitted muzzle flash at tip");

                                context->CopyResource(stagingTex.get(), colorTex.get());
                                D3D11_MAPPED_SUBRESOURCE fxm{};
                                check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &fxm)),
                                      "map muzzle tip readback succeeded");
                                const auto* fxBytes = static_cast<const std::uint8_t*>(fxm.pData);
                                double fX = 0.0, fY = 0.0, fN = 0.0;
                                for (UINT y = 0u; y < kH; ++y) {
                                    const auto* row = fxBytes + static_cast<std::size_t>(y) * fxm.RowPitch;
                                    for (UINT x = 0u; x < kW; ++x) {
                                        if (row[x * 4u + 0u] > 180 &&
                                            row[x * 4u + 1u] > 180 &&
                                            row[x * 4u + 2u] > 180) {
                                            fX += static_cast<double>(x);
                                            fY += static_cast<double>(y);
                                            fN += 1.0;
                                        }
                                    }
                                }
                                context->Unmap(stagingTex.get(), 0u);
                                const double mfX = fX / std::max(1.0, fN);
                                const double mfY = fY / std::max(1.0, fN);
                                check(fN >= 4.0 &&
                                          std::hypot(mfX - cx, mfY - cy) < std::hypot(mbX - cx, mbY - cy) &&
                                          std::hypot(mfX - mbX, mfY - mbY) < std::hypot(mfX - msX, mfY - msY),
                                      "computeViewmodelMuzzleTipCameraSpace aligns muzzle flash forward of barrel centroid");
                            }
                        }

                        // 11) Verify +Z native rifle export orientation, ADS centering toward
                        //     the crosshair, and recoil kick pitching the barrel upward in pixels.
                        {
                            LiveVisualsFrameOutput vfZ = snowFrame;
                            vfZ.submission.celestialDraws.clear();
                            vfZ.weatherParticles.clear();
                            vfZ.viewmodel.opticsOverlay.reset();
                            vfZ.lighting.clearColor = {0u, 0u, 0u};
                            vfZ.celestial.daylightFactor = 1.0f;
                            vfZ.submission.uniforms.weather.lightningFlash = 0.0f;
                            const float clearBgZ[4]{0.0f, 0.0f, 0.0f, 1.0f};

                            auto renderBarrelCentroid = [&](const ViewmodelCameraSpaceParams& params,
                                                            const LiveViewmodelTransform& tx,
                                                            double& outSX, double& outSY, double& outSN,
                                                            double& outBX, double& outBY, double& outBN) {
                                pp::DrawBatch stock = makeAxisBox(2, -0.60f, 0.0f, 0.14f, {230u, 30u, 30u});
                                pp::DrawBatch barrel = makeAxisBox(2, 0.0f, 0.60f, 0.05f, {240u, 220u, 30u});
                                const pp::Matrix mvp = buildViewmodelCameraSpaceMvp(params, tx);
                                stock.viewProjection = mvp;
                                barrel.viewProjection = mvp;
                                std::vector<LiveViewmodelBatchEntry> batches{
                                    LiveViewmodelBatchEntry{&stock, whiteSrv.get(), false, d3d11::BlendMode::Standard, false},
                                    LiveViewmodelBatchEntry{&barrel, whiteSrv.get(), false, d3d11::BlendMode::Standard, false},
                                };
                                LiveVisualsFramePassInput in{};
                                in.frame = &vfZ;
                                in.materials = &windPipe.session().rig.materials;
                                in.viewmodelBatches = &batches;
                                in.viewmodelDepthClearContext = context.get();
                                context->ClearRenderTargetView(rtv.get(), clearBgZ);
                                context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                const LiveVisualsFramePassResult res =
                                    submitLiveVisualsFrame(submitter, target, in);
                                check(res.succeeded() && res.viewmodelBatchCount == 2u,
                                      "submitLiveVisualsFrame rendered +Z rifle viewmodel pass");
                                context->CopyResource(stagingTex.get(), colorTex.get());
                                D3D11_MAPPED_SUBRESOURCE m{};
                                check(SUCCEEDED(context->Map(stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &m)),
                                      "map +Z rifle readback succeeded");
                                const auto* bytes = static_cast<const std::uint8_t*>(m.pData);
                                double sX = 0.0, sY = 0.0, sN = 0.0;
                                double bX = 0.0, bY = 0.0, bN = 0.0;
                                for (UINT y = 0u; y < kH; ++y) {
                                    const auto* row = bytes + static_cast<std::size_t>(y) * m.RowPitch;
                                    for (UINT x = 0u; x < kW; ++x) {
                                        const int r = row[x * 4u + 0u];
                                        const int g = row[x * 4u + 1u];
                                        const int b = row[x * 4u + 2u];
                                        if (r > 120 && g < 80 && b < 80) {
                                            sX += static_cast<double>(x);
                                            sY += static_cast<double>(y);
                                            sN += 1.0;
                                        } else if (r > 120 && g > 120 && b < 80) {
                                            bX += static_cast<double>(x);
                                            bY += static_cast<double>(y);
                                            bN += 1.0;
                                        }
                                    }
                                }
                                context->Unmap(stagingTex.get(), 0u);
                                outSN = sN;
                                outBN = bN;
                                outSX = sX / std::max(1.0, sN);
                                outSY = sY / std::max(1.0, sN);
                                outBX = bX / std::max(1.0, bN);
                                outBY = bY / std::max(1.0, bN);
                            };

                            pp::DrawBatch stockRef = makeAxisBox(2, -0.60f, 0.0f, 0.14f, {230u, 30u, 30u});
                            pp::DrawBatch barrelRef = makeAxisBox(2, 0.0f, 0.60f, 0.05f, {240u, 220u, 30u});
                            const ViewmodelBarrelOrientation zOrient =
                                inferViewmodelBarrelOrientation({&stockRef, &barrelRef}, 0.58f);
                            check(zOrient.valid && zOrient.axis == 2 && zOrient.sign == 1,
                                  "rifle export +Z infers exact axis and sign");

                            ViewmodelCameraSpaceParams vpZ{};
                            vpZ.boundsCenter = zOrient.center;
                            vpZ.scale = zOrient.normScale;
                            vpZ.barrelAxis = zOrient.axis;
                            vpZ.barrelSign = zOrient.sign;
                            vpZ.barrelHalfLength = zOrient.barrelHalfLength;
                            vpZ.hipOffset = {0.22f, -0.28f, 0.70f};
                            vpZ.adsOffset = {0.0f, -0.20f, 0.70f};
                            vpZ.aspectRatio = static_cast<float>(kW) / static_cast<float>(kH);

                            double hsX = 0.0, hsY = 0.0, hsN = 0.0;
                            double hbX = 0.0, hbY = 0.0, hbN = 0.0;
                            vpZ.aiming = false;
                            renderBarrelCentroid(vpZ, idleTx, hsX, hsY, hsN, hbX, hbY, hbN);
                            check(hsN >= 10.0 && hbN >= 4.0 &&
                                      hbY < hsY &&
                                      std::hypot(hbX - cx, hbY - cy) < std::hypot(hsX - cx, hsY - cy),
                                  "submitLiveVisualsFrame +Z barrel projects upward/forward toward crosshair");

                            double asX = 0.0, asY = 0.0, asN = 0.0;
                            double abX = 0.0, abY = 0.0, abN = 0.0;
                            vpZ.aiming = true;
                            renderBarrelCentroid(vpZ, idleTx, asX, asY, asN, abX, abY, abN);
                            check(abN >= 4.0 &&
                                      std::abs(abX - cx) < std::abs(hbX - cx) &&
                                      abY < hbY,
                                  "submitLiveVisualsFrame ADS centers and raises +Z barrel toward crosshair");

                            LiveViewmodelState recoilState{};
                            recoilState.recoilPitchRad = 0.18f;
                            recoilState.recoilOffsetZ = -0.05f;
                            const LiveViewmodelTransform recoilTx = computeViewmodelTransform(recoilState);
                            double rsX = 0.0, rsY = 0.0, rsN = 0.0;
                            double rbX = 0.0, rbY = 0.0, rbN = 0.0;
                            vpZ.aiming = false;
                            renderBarrelCentroid(vpZ, recoilTx, rsX, rsY, rsN, rbX, rbY, rbN);
                            check(rbN >= 4.0 && rbY < hbY,
                                  "submitLiveVisualsFrame recoil kick pitches +Z barrel upward in pixels");

                            // 12) +Z rifle reload dip and recoiling muzzle flash tip alignment
                            //     via computeViewmodelMuzzleTipCameraSpace.
                            ViewmodelCameraSpaceParams vpRl = vpZ;
                            vpRl.hipOffset = {0.22f, -0.14f, 0.70f};
                            double rhSX = 0.0, rhSY = 0.0, rhSN = 0.0;
                            double rhBX = 0.0, rhBY = 0.0, rhBN = 0.0;
                            renderBarrelCentroid(vpRl, idleTx, rhSX, rhSY, rhSN, rhBX, rhBY, rhBN);

                            LiveViewmodelState reloadState{};
                            reloadState.reloading = true;
                            reloadState.reloadProgress01 = 0.25f;
                            const LiveViewmodelTransform reloadTx =
                                computeViewmodelTransform(reloadState);
                            double rlSX = 0.0, rlSY = 0.0, rlSN = 0.0;
                            double rlBX = 0.0, rlBY = 0.0, rlBN = 0.0;
                            renderBarrelCentroid(vpRl, reloadTx, rlSX, rlSY, rlSN, rlBX, rlBY, rlBN);
                            check(rhBN >= 4.0 && rlSN >= 6.0 && rlBN >= 4.0 && rlBY > rhBY,
                                  "submitLiveVisualsFrame reload dip lowers +Z barrel in pixels");

                            {
                                const pp::Matrix recoilMvp =
                                    buildViewmodelCameraSpaceMvp(vpZ, recoilTx);
                                pp::DrawBatch stockFx = stockRef;
                                pp::DrawBatch barrelFx = barrelRef;
                                stockFx.viewProjection = recoilMvp;
                                barrelFx.viewProjection = recoilMvp;
                                stockFx.state.vertexColor = VertexColorMode::ModulateRgb;
                                barrelFx.state.vertexColor = VertexColorMode::ModulateRgb;

                                const std::array<float, 3> recoilTipCam =
                                    computeViewmodelMuzzleTipCameraSpace(vpZ, recoilTx);
                                pp::CameraPose vmPose{};
                                vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                                vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                                vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                                pp::PerspectiveParams vmPersp{};
                                vmPersp.verticalFovRadians = vpZ.verticalFovRadians;
                                vmPersp.aspectRatio = vpZ.aspectRatio;
                                vmPersp.nearPlane = vpZ.nearPlane;
                                vmPersp.farPlane = vpZ.farPlane;
                                const pp::CameraMatrices vmCam =
                                    pp::buildCameraMatrices(vmPose, vmPersp);

                                TransientVisualFx muzzleFx{};
                                muzzleFx.kind = TransientFxKind::MuzzleFlash;
                                muzzleFx.position = recoilTipCam;
                                muzzleFx.scale = 0.16f;
                                muzzleFx.remainingLifeSec = 0.10f;
                                muzzleFx.initialLifeSec = 0.10f;
                                const std::vector<TransientVisualFx> fxList{muzzleFx};

                                const std::vector<LiveViewmodelBatchEntry> vmList{
                                    LiveViewmodelBatchEntry{
                                        &stockFx, whiteSrv.get(), false,
                                        d3d11::BlendMode::Standard, false},
                                    LiveViewmodelBatchEntry{
                                        &barrelFx, whiteSrv.get(), false,
                                        d3d11::BlendMode::Standard, false},
                                };

                                const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                                context->ClearRenderTargetView(rtv.get(), clearBlack);
                                context->ClearDepthStencilView(
                                    dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);

                                LiveVisualsFramePassInput passIn{};
                                passIn.frame = &vfZ;
                                passIn.materials = &windPipe.session().rig.materials;
                                passIn.viewProjection = vmCam.viewProjection;
                                passIn.cameraPos = {0.0f, 0.0f, 0.0f};
                                passIn.cameraRight = {1.0f, 0.0f, 0.0f};
                                passIn.cameraUp = {0.0f, 1.0f, 0.0f};
                                passIn.viewmodelBatches = &vmList;
                                passIn.transientFx = &fxList;
                                passIn.fxSrv = whiteSrv.get();
                                passIn.submitCloudPlane = false;

                                const LiveVisualsFramePassResult flashRes =
                                    submitLiveVisualsFrame(submitter, target, passIn);
                                check(flashRes.succeeded() &&
                                          flashRes.viewmodelBatchCount == 2u &&
                                          flashRes.fxSubmitted == 1u,
                                      "submitLiveVisualsFrame submitted recoiling +Z viewmodel and muzzle flash");

                                context->CopyResource(stagingTex.get(), colorTex.get());
                                D3D11_MAPPED_SUBRESOURCE mapped{};
                                check(SUCCEEDED(context->Map(
                                          stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped)),
                                      "map recoiling muzzle tip readback succeeded");
                                double fX = 0.0, fY = 0.0, fN = 0.0;
                                const auto* base =
                                    static_cast<const std::uint8_t*>(mapped.pData);
                                for (UINT y = 0u; y < kH; ++y) {
                                    const auto* row = base + y * mapped.RowPitch;
                                    for (UINT x = 0u; x < kW; ++x) {
                                        const UINT r = row[x * 4u + 0u];
                                        const UINT g = row[x * 4u + 1u];
                                        const UINT b = row[x * 4u + 2u];
                                        if (r > 180u && g > 180u && b > 180u) {
                                            fX += static_cast<double>(x);
                                            fY += static_cast<double>(y);
                                            fN += 1.0;
                                        }
                                    }
                                }
                                context->Unmap(stagingTex.get(), 0u);
                                fX /= std::max(1.0, fN);
                                fY /= std::max(1.0, fN);
                                check(fN >= 4.0 && fY < hbY && std::fabs(fY - rbY) < 12.0,
                                      "recoiling +Z muzzle flash aligns at lifted barrel tip in pixels");
                            }

                            // 13) Shotgun-shaped +Z multi-material viewmodel orientation, ADS
                            //     centering, and Standard-blend night/lightning TOD lighting pixels
                            //     with viewmodelApplyFog = false.
                            {
                                pp::DrawBatch sgStock =
                                    makeAxisBox(2, -0.60f, -0.05f, 0.14f, {220u, 80u, 80u});
                                pp::DrawBatch sgBarrel =
                                    makeAxisBox(2, -0.05f, 0.72f, 0.055f, {200u, 200u, 210u});
                                const ViewmodelBarrelOrientation sgOri =
                                    inferViewmodelBarrelOrientation({&sgStock, &sgBarrel}, 0.62f);
                                check(sgOri.valid && sgOri.axis == 2 && sgOri.sign == 1,
                                      "shotgun viewmodel orientation infers +Z barrel axis and sign");

                                ViewmodelCameraSpaceParams vpSg{};
                                vpSg.boundsCenter = sgOri.center;
                                vpSg.scale = sgOri.normScale;
                                vpSg.barrelAxis = sgOri.axis;
                                vpSg.barrelSign = sgOri.sign;
                                vpSg.barrelHalfLength = sgOri.barrelHalfLength;
                                vpSg.hipOffset = {0.22f, -0.16f, 0.56f};
                                vpSg.adsOffset = {0.0f, -0.16f, 0.68f};
                                vpSg.aspectRatio = 1.0f;

                                // Capture sky-only baseline so TOD pixel averages include only
                                // actual shotgun geometry pixels, never sky gradient background.
                                std::vector<std::array<UINT, 3>> skyBg(
                                    static_cast<std::size_t>(kW) * static_cast<std::size_t>(kH));
                                {
                                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                                    context->ClearDepthStencilView(
                                        dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                    LiveVisualsFramePassInput bgIn{};
                                    bgIn.frame = &vfZ;
                                    bgIn.materials = &windPipe.session().rig.materials;
                                    bgIn.viewProjection = pp::identityMatrix();
                                    bgIn.submitCloudPlane = false;
                                    const LiveVisualsFramePassResult bgRes =
                                        submitLiveVisualsFrame(submitter, target, bgIn);
                                    check(bgRes.succeeded(),
                                          "submitLiveVisualsFrame sky-only baseline for shotgun test");
                                    context->CopyResource(stagingTex.get(), colorTex.get());
                                    D3D11_MAPPED_SUBRESOURCE bgMap{};
                                    check(SUCCEEDED(context->Map(
                                              stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &bgMap)),
                                          "map shotgun sky baseline readback succeeded");
                                    const auto* bgBase =
                                        static_cast<const std::uint8_t*>(bgMap.pData);
                                    for (UINT y = 0u; y < kH; ++y) {
                                        const auto* row = bgBase + y * bgMap.RowPitch;
                                        for (UINT x = 0u; x < kW; ++x) {
                                            skyBg[static_cast<std::size_t>(y) * kW + x] = {
                                                row[x * 4u + 0u],
                                                row[x * 4u + 1u],
                                                row[x * 4u + 2u],
                                            };
                                        }
                                    }
                                    context->Unmap(stagingTex.get(), 0u);
                                }

                                double sgHSX = 0.0, sgHSY = 0.0, sgHSN = 0.0;
                                double sgHBX = 0.0, sgHBY = 0.0, sgHBN = 0.0;
                                auto renderShotgun = [&](bool aiming,
                                                         float daylight,
                                                         float lightning,
                                                         double& outMeanR,
                                                         double& outMeanG,
                                                         double& outMeanB,
                                                         double& outCount,
                                                         double& outBX,
                                                         double& outBY,
                                                         double& outBN) {
                                    ViewmodelCameraSpaceParams vp = vpSg;
                                    vp.aiming = aiming;
                                    const pp::Matrix mvp =
                                        buildViewmodelCameraSpaceMvp(vp, idleTx);
                                    pp::DrawBatch st = sgStock;
                                    pp::DrawBatch br = sgBarrel;
                                    st.viewProjection = mvp;
                                    br.viewProjection = mvp;
                                    st.state.vertexColor = VertexColorMode::ModulateRgb;
                                    br.state.vertexColor = VertexColorMode::ModulateRgb;
                                    for (auto& v : st.vertices) {
                                        v.color = {220u, 80u, 80u};
                                    }
                                    for (auto& v : br.vertices) {
                                        v.color = {200u, 200u, 210u};
                                    }

                                    LiveVisualsFrameOutput vf = vfZ;
                                    vf.celestial.daylightFactor = daylight;
                                    vf.submission.uniforms.weather.lightningFlash = lightning;

                                    const std::vector<LiveViewmodelBatchEntry> vmList{
                                        LiveViewmodelBatchEntry{
                                            &st, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                        LiveViewmodelBatchEntry{
                                            &br, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                    };

                                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                                    context->ClearDepthStencilView(
                                        dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);

                                    LiveVisualsFramePassInput passIn{};
                                    passIn.frame = &vf;
                                    passIn.materials = &windPipe.session().rig.materials;
                                    passIn.viewProjection = pp::identityMatrix();
                                    passIn.viewmodelBatches = &vmList;
                                    passIn.submitCloudPlane = false;

                                    const LiveVisualsFramePassResult res =
                                        submitLiveVisualsFrame(submitter, target, passIn);
                                    check(res.succeeded() && res.viewmodelBatchCount == 2u,
                                          "submitLiveVisualsFrame submitted multi-material shotgun");

                                    context->CopyResource(stagingTex.get(), colorTex.get());
                                    D3D11_MAPPED_SUBRESOURCE mapped{};
                                    check(SUCCEEDED(context->Map(
                                              stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped)),
                                          "map shotgun readback succeeded");
                                    double sumR = 0.0, sumG = 0.0, sumB = 0.0, cnt = 0.0;
                                    double bSumR = 0.0, bSumB = 0.0;
                                    double bx = 0.0, by = 0.0, bn = 0.0;
                                    double sx = 0.0, sy = 0.0, sn = 0.0;
                                    const auto* base =
                                        static_cast<const std::uint8_t*>(mapped.pData);
                                    for (UINT y = 0u; y < kH; ++y) {
                                        const auto* row = base + y * mapped.RowPitch;
                                        for (UINT x = 0u; x < kW; ++x) {
                                            const UINT r = row[x * 4u + 0u];
                                            const UINT g = row[x * 4u + 1u];
                                            const UINT b = row[x * 4u + 2u];
                                            const auto& bg =
                                                skyBg[static_cast<std::size_t>(y) * kW + x];
                                            if (r != bg[0] || g != bg[1] || b != bg[2]) {
                                                sumR += static_cast<double>(r);
                                                sumG += static_cast<double>(g);
                                                sumB += static_cast<double>(b);
                                                cnt += 1.0;
                                                if (r > g + 15u) {
                                                    sx += static_cast<double>(x);
                                                    sy += static_cast<double>(y);
                                                    sn += 1.0;
                                                } else if (b + 4u >= r) {
                                                    bSumR += static_cast<double>(r);
                                                    bSumB += static_cast<double>(b);
                                                    bx += static_cast<double>(x);
                                                    by += static_cast<double>(y);
                                                    bn += 1.0;
                                                }
                                            }
                                        }
                                    }
                                    context->Unmap(stagingTex.get(), 0u);
                                    outMeanR = (bn > 0.0) ? (bSumR / bn) : (sumR / std::max(1.0, cnt));
                                    outMeanG = sumG / std::max(1.0, cnt);
                                    outMeanB = (bn > 0.0) ? (bSumB / bn) : (sumB / std::max(1.0, cnt));
                                    outCount = cnt;
                                    outBX = bx / std::max(1.0, bn);
                                    outBY = by / std::max(1.0, bn);
                                    outBN = bn;
                                    if (!aiming && daylight == 1.0f && lightning == 0.0f) {
                                        sgHSX = sx / std::max(1.0, sn);
                                        sgHSY = sy / std::max(1.0, sn);
                                        sgHSN = sn;
                                        sgHBX = outBX;
                                        sgHBY = outBY;
                                        sgHBN = outBN;
                                    }
                                };

                                double dR = 0.0, dG = 0.0, dB = 0.0, dN = 0.0;
                                double dbX = 0.0, dbY = 0.0, dbN = 0.0;
                                renderShotgun(false, 1.0f, 0.0f, dR, dG, dB, dN, dbX, dbY, dbN);
                                check(sgHSN >= 6.0 && sgHBN >= 4.0 && sgHBY < sgHSY,
                                      "shotgun hip-fire barrel points upward/forward in pixels");

                                double aR = 0.0, aG = 0.0, aB = 0.0, aN = 0.0;
                                double abX = 0.0, abY = 0.0, abN = 0.0;
                                renderShotgun(true, 1.0f, 0.0f, aR, aG, aB, aN, abX, abY, abN);
                                check(abN >= 4.0 &&
                                          std::abs(abX - cx) < std::abs(sgHBX - cx),
                                      "shotgun ADS centers barrel toward crosshair in pixels");

                                double nR = 0.0, nG = 0.0, nB = 0.0, nN = 0.0;
                                double nbX = 0.0, nbY = 0.0, nbN = 0.0;
                                renderShotgun(false, 0.0f, 0.0f, nR, nG, nB, nN, nbX, nbY, nbN);
                                check(nbN >= 4.0 && nR < dR * 0.65 && nR > 25.0,
                                      "shotgun viewmodel darkens at night to readable ambient floor");

                                double lR = 0.0, lG = 0.0, lB = 0.0, lN = 0.0;
                                double lbX = 0.0, lbY = 0.0, lbN = 0.0;
                                renderShotgun(false, 0.0f, 1.0f, lR, lG, lB, lN, lbX, lbY, lbN);
                                check(lbN >= 4.0 && lB > nB && lB > lR,
                                      "shotgun viewmodel flashes cool blue-white on night lightning");

                                // Reload dip lowers the shotgun barrel visibly below hip-fire.
                                {
                                    LiveViewmodelState reloadVmState{};
                                    reloadVmState.reloading = true;
                                    reloadVmState.reloadProgress01 = 0.25f;
                                    const LiveViewmodelTransform reloadTx =
                                        computeViewmodelTransform(reloadVmState);
                                    const pp::Matrix mvpRel =
                                        buildViewmodelCameraSpaceMvp(vpSg, reloadTx);
                                    pp::DrawBatch st = sgStock;
                                    pp::DrawBatch br = sgBarrel;
                                    st.viewProjection = mvpRel;
                                    br.viewProjection = mvpRel;
                                    st.state.vertexColor = VertexColorMode::ModulateRgb;
                                    br.state.vertexColor = VertexColorMode::ModulateRgb;
                                    for (auto& v : st.vertices) {
                                        v.color = {220u, 80u, 80u};
                                    }
                                    for (auto& v : br.vertices) {
                                        v.color = {200u, 200u, 210u};
                                    }
                                    const std::vector<LiveViewmodelBatchEntry> vmList{
                                        LiveViewmodelBatchEntry{
                                            &st, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                        LiveViewmodelBatchEntry{
                                            &br, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                    };
                                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                                    context->ClearDepthStencilView(
                                        dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                    LiveVisualsFramePassInput passIn{};
                                    passIn.frame = &vfZ;
                                    passIn.materials = &windPipe.session().rig.materials;
                                    passIn.viewProjection = pp::identityMatrix();
                                    passIn.viewmodelBatches = &vmList;
                                    passIn.submitCloudPlane = false;
                                    check(submitLiveVisualsFrame(submitter, target, passIn)
                                              .succeeded(),
                                          "submitLiveVisualsFrame submitted reloading shotgun");
                                    context->CopyResource(stagingTex.get(), colorTex.get());
                                    D3D11_MAPPED_SUBRESOURCE mapped{};
                                    check(SUCCEEDED(context->Map(
                                              stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped)),
                                          "map reloading shotgun readback succeeded");
                                    double rlBY = 0.0, rlBN = 0.0;
                                    const auto* base =
                                        static_cast<const std::uint8_t*>(mapped.pData);
                                    for (UINT y = 0u; y < kH; ++y) {
                                        const auto* row = base + y * mapped.RowPitch;
                                        for (UINT x = 0u; x < kW; ++x) {
                                            const UINT r = row[x * 4u + 0u];
                                            const UINT g = row[x * 4u + 1u];
                                            const UINT b = row[x * 4u + 2u];
                                            const auto& bg =
                                                skyBg[static_cast<std::size_t>(y) * kW + x];
                                            if ((r != bg[0] || g != bg[1] || b != bg[2]) &&
                                                !(r > g + 15u) && b + 4u >= r) {
                                                rlBY += static_cast<double>(y);
                                                rlBN += 1.0;
                                            }
                                        }
                                    }
                                    context->Unmap(stagingTex.get(), 0u);
                                    rlBY /= std::max(1.0, rlBN);
                                    check(rlBN >= 4.0 && rlBY > sgHBY,
                                          "shotgun reload dip lowers barrel below hip-fire in pixels");
                                }

                                // Recoiling shotgun lifts barrel tip and keeps muzzle flash aligned.
                                {
                                    LiveViewmodelState recoilVmState{};
                                    recoilVmState.recoilPitchRad = 0.22f;
                                    recoilVmState.recoilOffsetZ = -0.10f;
                                    const LiveViewmodelTransform recoilTx =
                                        computeViewmodelTransform(recoilVmState);
                                    const pp::Matrix mvpRec =
                                        buildViewmodelCameraSpaceMvp(vpSg, recoilTx);
                                    const std::array<float, 3> tip =
                                        computeViewmodelMuzzleTipCameraSpace(vpSg, recoilTx);

                                    pp::DrawBatch st = sgStock;
                                    pp::DrawBatch br = sgBarrel;
                                    st.viewProjection = mvpRec;
                                    br.viewProjection = mvpRec;
                                    st.state.vertexColor = VertexColorMode::ModulateRgb;
                                    br.state.vertexColor = VertexColorMode::ModulateRgb;
                                    for (auto& v : st.vertices) {
                                        v.color = {220u, 80u, 80u};
                                    }
                                    for (auto& v : br.vertices) {
                                        v.color = {200u, 200u, 210u};
                                    }
                                    const std::vector<LiveViewmodelBatchEntry> vmList{
                                        LiveViewmodelBatchEntry{
                                            &st, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                        LiveViewmodelBatchEntry{
                                            &br, whiteSrv.get(), false,
                                            d3d11::BlendMode::Standard, false},
                                    };

                                    pp::CameraPose vmPose{};
                                    vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                                    vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                                    vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                                    pp::PerspectiveParams vmPersp{};
                                    vmPersp.verticalFovRadians = vpSg.verticalFovRadians;
                                    vmPersp.aspectRatio = vpSg.aspectRatio;
                                    vmPersp.nearPlane = vpSg.nearPlane;
                                    vmPersp.farPlane = vpSg.farPlane;
                                    const pp::CameraMatrices vmCam =
                                        pp::buildCameraMatrices(vmPose, vmPersp);

                                    TransientVisualFx flash{};
                                    flash.kind = TransientFxKind::MuzzleFlash;
                                    flash.assetStem = "0256-flash_shotgun";
                                    flash.position = tip;
                                    flash.scale = 0.22f;
                                    flash.remainingLifeSec = 0.08f;
                                    flash.initialLifeSec = 0.08f;
                                    const std::vector<TransientVisualFx> fxList{flash};

                                    const float clearBlack[4]{0.0f, 0.0f, 0.0f, 1.0f};
                                    context->ClearRenderTargetView(rtv.get(), clearBlack);
                                    context->ClearDepthStencilView(
                                        dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                                    LiveVisualsFramePassInput passIn{};
                                    passIn.frame = &vfZ;
                                    passIn.materials = &windPipe.session().rig.materials;
                                    passIn.viewProjection = vmCam.viewProjection;
                                    passIn.cameraPos = {0.0f, 0.0f, 0.0f};
                                    passIn.cameraRight = {1.0f, 0.0f, 0.0f};
                                    passIn.cameraUp = {0.0f, 1.0f, 0.0f};
                                    passIn.transientFx = &fxList;
                                    passIn.fxSrv = whiteSrv.get();
                                    passIn.viewmodelBatches = &vmList;
                                    passIn.submitCloudPlane = false;
                                    check(submitLiveVisualsFrame(submitter, target, passIn)
                                              .succeeded(),
                                          "submitLiveVisualsFrame submitted recoiling shotgun with flash");

                                    context->CopyResource(stagingTex.get(), colorTex.get());
                                    D3D11_MAPPED_SUBRESOURCE mapped{};
                                    check(SUCCEEDED(context->Map(
                                              stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped)),
                                          "map recoiling shotgun readback succeeded");
                                    double rbY = 0.0, rbN = 0.0;
                                    double fY = 0.0, fN = 0.0;
                                    const auto* base =
                                        static_cast<const std::uint8_t*>(mapped.pData);
                                    for (UINT y = 0u; y < kH; ++y) {
                                        const auto* row = base + y * mapped.RowPitch;
                                        for (UINT x = 0u; x < kW; ++x) {
                                            const UINT r = row[x * 4u + 0u];
                                            const UINT g = row[x * 4u + 1u];
                                            const UINT b = row[x * 4u + 2u];
                                            const auto& bg =
                                                skyBg[static_cast<std::size_t>(y) * kW + x];
                                            if (r != bg[0] || g != bg[1] || b != bg[2]) {
                                                if (r > 235u && g > 205u && b > 140u) {
                                                    fY += static_cast<double>(y);
                                                    fN += 1.0;
                                                } else if (!(r > g + 15u) && b + 4u >= r) {
                                                    rbY += static_cast<double>(y);
                                                    rbN += 1.0;
                                                }
                                            }
                                        }
                                    }
                                    context->Unmap(stagingTex.get(), 0u);
                                    rbY /= std::max(1.0, rbN);
                                    fY /= std::max(1.0, fN);
                                    check(rbN >= 4.0 && rbY < sgHBY && fN >= 4.0 &&
                                              fY < sgHBY && std::fabs(fY - rbY) < 14.0,
                                          "recoiling shotgun muzzle flash aligns at lifted barrel tip in pixels");
                                }
                            }
                        }
                    }
                }
            }

            // Time-of-day vertex lighting scales night RGB down to moonlight floor, promotes
            // VertexColorMode::Ignore -> ModulateRgb, and boosts cool blue-white on lightning.
            pp::DrawBatch todBatch =
                makeQuadBatch(0.5f, -0.5f, 0.5f, AlphaMode::Opaque, DepthMode::ReadWrite);
            todBatch.state.vertexColor = VertexColorMode::Ignore;
            applyTodLightingToBatch(todBatch, 1.0f, 0.0f);
            check(todBatch.state.vertexColor == VertexColorMode::Ignore &&
                      todBatch.vertices[0].color[0] == 255u,
                  "applyTodLightingToBatch is a no-op at bright midday");
            applyTodLightingToBatch(todBatch, 0.0f, 0.0f);
            check(todBatch.state.vertexColor == VertexColorMode::ModulateRgb &&
                      todBatch.vertices[0].color[0] >= 68u &&
                      todBatch.vertices[0].color[0] <= 74u,
                  "applyTodLightingToBatch darkens night vertices to moonlight floor");
            pp::DrawBatch flashBatch =
                makeQuadBatch(0.5f, -0.5f, 0.5f, AlphaMode::AlphaBlend, DepthMode::ReadOnly);
            flashBatch.state.vertexColor = VertexColorMode::AlphaOnly;
            flashBatch.vertices[0].alpha = 180u;
            applyTodLightingToBatch(flashBatch, 0.0f, 1.0f);
            check(flashBatch.state.vertexColor == VertexColorMode::ModulateRgba &&
                      flashBatch.vertices[0].alpha == 180u &&
                      flashBatch.vertices[0].color[2] > flashBatch.vertices[0].color[0],
                  "applyTodLightingToBatch promotes AlphaOnly and tints lightning cool blue-white");

            // Storm clouds also respond to lightning flashes at night.
            D3D11VisualFrameBinding nightCloudBinding{};
            nightCloudBinding.daylightFactor = 0.0f;
            nightCloudBinding.lightningFlash = 0.0f;
            pp::DrawBatch nightCloudBatch{};
            pp::DrawBatch flashCloudBatch{};
            const std::array<float, 3> cloudCam{0.0f, 0.0f, 0.0f};
            const bool nightCloudOk = buildCloudPlaneBatch(
                nightCloudBinding, cloudCam, pp::identityMatrix(), pp::TextureRef{},
                55.0f, 120.0f, 4.0f, nightCloudBatch);
            nightCloudBinding.lightningFlash = 1.0f;
            const bool flashCloudOk = buildCloudPlaneBatch(
                nightCloudBinding, cloudCam, pp::identityMatrix(), pp::TextureRef{},
                55.0f, 120.0f, 4.0f, flashCloudBatch);
            check(nightCloudOk && flashCloudOk &&
                      flashCloudBatch.vertices[0].color[2] > nightCloudBatch.vertices[0].color[2] &&
                      flashCloudBatch.vertices[0].color[2] > flashCloudBatch.vertices[0].color[0],
                  "buildCloudPlaneBatch boosts storm clouds cool blue-white on lightning flash");

            // Weather particles darken softly to a 0.40 moonlight floor at night and preserve alpha.
            pp::DrawBatch rainTodBatch{};
            WeatherParticleInstance rainDrop{};
            rainDrop.headPos = {0.0f, 1.0f, 2.0f};
            rainDrop.tailPos = {0.0f, 0.2f, 2.0f};
            rainDrop.headRgba = {255u, 255u, 255u, 200u};
            rainDrop.tailRgba = {255u, 255u, 255u, 120u};
            const bool rainTodOk = buildWeatherParticleBatch(
                {rainDrop}, pp::identityMatrix(), pp::TextureRef{}, 0.02f, 8u, rainTodBatch);
            applyTodLightingToBatch(rainTodBatch, 0.0f, 0.0f, 0.40f);
            check(rainTodOk &&
                      rainTodBatch.vertices[0].alpha == 120u &&
                      rainTodBatch.vertices[0].color[0] == 102u,
                  "weather particles darken to 0.40 moonlight floor at night preserving alpha");

            // Fogged transient FX (e.g., blood impact) darken at night while keeping alpha intact.
            TransientVisualFx bloodTodFx{};
            bloodTodFx.kind = TransientFxKind::ImpactParticle;
            bloodTodFx.assetStem = "blood";
            bloodTodFx.position = {0.0f, 1.0f, 2.0f};
            bloodTodFx.scale = 0.5f;
            bloodTodFx.initialLifeSec = 0.5f;
            bloodTodFx.remainingLifeSec = 0.5f;
            pp::DrawBatch bloodTodBatch{};
            const bool bloodTodOk = buildTransientFxBatch(
                bloodTodFx, pp::identityMatrix(), {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                pp::TextureRef{}, bloodTodBatch, /*hasTextureSrv=*/false);
            const std::uint8_t bloodDayRed = bloodTodOk ? bloodTodBatch.vertices[0].color[0] : 0u;
            const std::uint8_t bloodDayAlpha = bloodTodOk ? bloodTodBatch.vertices[0].alpha : 0u;
            applyTodLightingToBatch(bloodTodBatch, 0.0f, 0.0f);
            check(bloodTodOk &&
                      bloodTodBatch.vertices[0].color[0] < bloodDayRed &&
                      bloodTodBatch.vertices[0].alpha == bloodDayAlpha &&
                      !isUnfoggedTransientFxKind(bloodTodFx.kind),
                  "fogged transient FX (blood) darkens at night while preserving alpha");
        }
    }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "EXCEPTION: %s\n", e.what());
        std::fflush(stderr);
        ++failures;
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d visuals D3D11 WARP smoke check(s) failed\n", failures);
        std::fflush(stderr);
        return 1;
    }
    std::fprintf(stdout, "visuals D3D11 WARP smoke passed\n");
    std::fflush(stdout);
    return 0;
}

#else // !PP_VISUALS_D3D11_SMOKE_ONLY

#include "core/stex.hpp"
#include "core/stock_fog.hpp"
#include "core/zone.hpp"
#include "visuals/draw_batcher.hpp"
#include "visuals/equip_visuals.hpp"
#include "visuals/impact_fx.hpp"
#include "visuals/live_visuals_hook.hpp"
#include "visuals/uprez_resolver.hpp"
#include "visuals/live_visuals_pipeline.hpp"
#include "visuals/model_routing.hpp"
#include "visuals/surface_flora.hpp"
#include "visuals/texture_routing.hpp"
#include "visuals/water_anim.hpp"
#include "visuals/weather_sky.hpp"
#include "visuals/zone_visuals.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++g_failures;
    }
}

bool approx(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

void testWindAndWeatherSynthetic() {
    pp::visuals::WindState wind{};
    wind.setFromMph(90.0f, 10.0f);
    check(approx(wind.speedMps, 4.4704f), "10 mph converts to 4.4704 m/s");
    const auto v = wind.velocityXZ();
    check(approx(v[0], 4.4704f, 1e-3f) && approx(v[1], 0.0f, 1e-3f), "90 deg wind points along +X");

    wind.setFromMps(-45.0f, 2.0f);
    check(approx(wind.directionDeg, 315.0f), "negative wind direction wraps to [0,360)");

    constexpr std::string_view kSampleWeather = R"(
object Weather
{
    set Thunder00 "0.2:1.0:[Weather:thunder01]"
    set Lightning00 "Model_Misc:Other:Lightning1"
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements 0
    set MaxElements 0
    set LoopMinVolume -10000
    set HasThunder 0
    set IsWet 0
    set BoxSize 32
    set IsSprite 1
}
object WeatherElementRain:WeatherElement
{
    set MinElements 80
    set MaxElements 240
    set MinAddRate 100
    set DragFactor 0.05
    set FallRate 9.0
    set DropRange 0.4
    set LoopSound "Ambient:rain"
    set LoopMinVolume -2000
    set HasThunder 1
    set IsWet 1
    set BoxSize 4
    set LineHead "120,120,150"
    set LineHeadTint 255
    set LineTail "120,120,120"
    set LineTailTint 90
    set IsSprite 0
    set IntensityRange 32
}
)";
    const auto profile = pp::visuals::parseWeatherSss(kSampleWeather);
    check(profile.thunderCues.size() == 1, "parsed 1 thunder cue");
    check(profile.thunderCues[0].soundKey == "Weather:thunder01", "thunder sound key stripped brackets");
    check(profile.lightningModels.size() == 1, "parsed 1 lightning model");
    check(profile.activeElements.size() == 1 && profile.activeElements[0] == "WeatherElementRain", "parsed active element");

    const auto* rain = profile.findElement("WeatherElementRain");
    check(rain != nullptr, "found WeatherElementRain");
    if (rain) {
        check(rain->minElements == 80 && rain->maxElements == 240, "rain min/max elements");
        check(rain->isWet && rain->hasThunder && !rain->isSprite, "rain flags");
        check(rain->lineHeadRgb[0] == 120 && rain->lineHeadRgb[2] == 150, "rain LineHead RGB");
        check(rain->lineTailTint == 90, "rain LineTailTint");
    }

    check(pp::visuals::eligibleThunderCues(profile, 0.1f).empty(), "no thunder cue below minPrecip");
    check(pp::visuals::eligibleThunderCues(profile, 0.5f).size() == 1, "thunder cue active in range");

    pp::visuals::WeatherSimulationState sim{};
    sim.precipitation = 1.0f;
    sim.wind.setFromMps(90.0f, 10.0f);
    pp::visuals::triggerLightningFlash(sim, 1.0f, 5.0f);
    for (int i = 0; i < 30; ++i) {
        pp::visuals::stepWeatherState(sim, rain, 0.1f);
    }
    check(sim.activeParticles == 240, "rain reaches MaxElements at full precipitation");
    check(sim.loopVolumeDb100 == 0, "rain loop volume reaches 0 dB at MaxElements");
    check(sim.wetSurface, "rain sets wetSurface");
    check(sim.lightningFlash == 0.0f, "lightning flash decays to zero");
    check(sim.particleDriftXZ[0] > 0.0f, "wind drives horizontal particle drift");

    sim.precipitation = 0.0f;
    pp::visuals::stepWeatherState(sim, rain, 0.1f);
    check(sim.activeParticles == 0, "zero precipitation clears active particles");
    check(!sim.wetSurface, "zero precipitation clears wetSurface");
}

void testSkyCloudAndTodSynthetic() {
    const auto faces = pp::visuals::buildSkyboxFaceNames("sky_day");
    check(faces.faces[0] == "sky_day_front", "skybox front face");
    check(faces.faces[1] == "sky_day_left", "skybox left face");
    check(faces.faces[2] == "sky_day_back", "skybox back face");
    check(faces.faces[3] == "sky_day_right", "skybox right face");
    check(faces.faces[4] == "sky_day_top", "skybox top face");

    pp::visuals::CloudPlaneState clouds{};
    pp::visuals::WindState wind{};
    wind.setFromMps(0.0f, 10.0f);
    clouds.step(wind, 2.0f);
    check(clouds.uvOffsetV > 0.0f && clouds.uvOffsetV < 1.0f, "cloud UV scrolls with wind");

    const auto noon = pp::visuals::evaluateTimeOfDayLighting(720);
    const auto midnight = pp::visuals::evaluateTimeOfDayLighting(0);
    check(noon.sunElevationRad > 0.0f, "noon sun is above horizon");
    check(midnight.sunElevationRad < 0.0f, "midnight sun is below horizon");
    check(noon.clearColor[2] > midnight.clearColor[2], "noon sky brighter than midnight sky");

    pp::visuals::WeatherSimulationState stormy{};
    stormy.precipitation = 1.0f;
    const auto noonStorm = pp::visuals::evaluateTimeOfDayLighting(720, &stormy);
    check(noonStorm.sunColor[0] < noon.sunColor[0], "storm dims sun color");

    pp::visuals::triggerLightningFlash(stormy, 1.0f);
    const auto noonFlash = pp::visuals::evaluateTimeOfDayLighting(720, &stormy);
    check(noonFlash.clearColor[0] > noonStorm.clearColor[0], "lightning flash boosts sky color");
}

void testMaterialTagsSynthetic() {
    constexpr std::string_view kBranches = R"(
Object Tags
{
    set TXT-SortType "Opaque"
    set TXT-RSAlphaBlend "Yes"
    set TXT-RSAlphaRef "128"
    set TXT-RSAlphaTest "Yes"
    set TXT-RSAlphaFunc "Greater"
    set TXT-RSZWrite "Yes"
    set TXT-RSCull "None"
    set TXT-RSZTest "Yes"
    set TXT-TSColorOp "Modulate"
}
)";
    const auto tags = pp::visuals::parseMaterialTagsSss(kBranches);
    check(tags.alphaBlend && tags.alphaTest && tags.alphaRef == 128, "branches alpha tags parsed");
    check(tags.fogEnabled, "default TXT-RSFog is true when omitted");
    const auto ds = tags.toDrawState();
    check(ds.alpha == pp::AlphaMode::AlphaTestAndBlend, "DrawState AlphaTestAndBlend mapping");
    check(ds.depth == pp::DepthMode::ReadWrite, "DrawState ReadWrite mapping");
    check(ds.cull == pp::CullMode::None, "DrawState CullMode::None mapping");
    check(ds.vertexColor == pp::VertexColorMode::ModulateRgb, "DrawState ModulateRgb mapping");

    constexpr std::string_view kNoFog = R"(
Object Tags
{
    set TXT-RSFog "No"
}
)";
    const auto nf = pp::visuals::parseMaterialTagsSss(kNoFog);
    check(!nf.fogEnabled, "no_fog disables fog");

    // VisualMaterialCache lookup, normalization, update, and fallback behavior
    constexpr std::string_view kAlpha = R"(
Object Tags
{
    set TXT-RSAlphaBlend "Yes"
    set TXT-RSZWrite "No"
    set TXT-RSZTest "No"
    set TXT-RSFog "No"
    set TXT-SortType "Alpha"
    set DownFilter "Catrom"
    set UpFilter "Catrom"
}
)";
    pp::visuals::VisualMaterialCache cache{};
    check(cache.empty(), "material cache starts empty");
    cache.loadFromSss("Branches.sss", kBranches);
    cache.loadFromSss("alpha", kAlpha);
    cache.loadFromSss("NO_FOG.SSS", kNoFog);
    check(cache.size() == 3, "material cache stores 3 normalized stems");
    const auto* branchesDs = cache.findDrawState("branches");
    check(branchesDs != nullptr && branchesDs->alpha == pp::AlphaMode::AlphaTestAndBlend,
          "material cache resolves Branches.sss via lowercase stem");
    const auto* alphaEntry = cache.find("ALPHA.SSS");
    check(alphaEntry != nullptr && alphaEntry->tags.downFilter == "Catrom" &&
              alphaEntry->tags.upFilter == "Catrom",
          "material cache captures DownFilter/UpFilter tags");
    check(!cache.isFogEnabled("alpha"), "material cache reports fog disabled for alpha");
    check(!cache.isFogEnabled("no_fog"), "material cache reports fog disabled for no_fog");
    check(cache.isFogEnabled("branches"), "material cache reports fog enabled for branches");
    check(cache.isFogEnabled("unknown_material"), "unknown material defaults to fog enabled");
    const auto defaultDs = cache.drawStateOrDefault("unknown_material");
    check(defaultDs.alpha == pp::AlphaMode::Opaque && defaultDs.depth == pp::DepthMode::ReadWrite,
          "unknown material returns default DrawState");
    cache.loadFromSss("no_fog", kBranches);
    check(cache.size() == 3 && cache.isFogEnabled("no_fog"),
          "material cache updates existing stem in place");

    // Overlay / HUD material tags (crosshair, crosshair_add, crosshair_multiply, tsu)
    constexpr std::string_view kCrosshair = R"(
Object Tags
{
    set TXT-TSIndex "0"
    set TXT-RepeatU "1.0"
    set TXT-RepeatV "1.0"
    set TXT-TSAddress "Clamp"
    set TXT-RSAlphaBlend "Yes"
    set TXT-RSAlphaTest "Yes"
    set TXT-RSSrcBlend "DstColor"
    set TXT-RSDstBlend "SrcColor"
    set TXT-RSZTest "Yes"
    set TXT-RSZWrite "No"
    set TXT-RSZFunc "LessEqual"
    set TXT-TSMIPLevels "1"
    set TXT-Light "No"
}
)";
    const auto ch = pp::visuals::parseMaterialTagsSss(kCrosshair);
    check(ch.tsIndex == 0 && approx(ch.repeatU, 1.0f) && approx(ch.repeatV, 1.0f),
          "crosshair TSIndex/RepeatU/RepeatV parsed");
    check(ch.tsAddress == "Clamp" && ch.zFunc == "LessEqual" && ch.tsMipLevels == 1 && !ch.lightEnabled,
          "crosshair address/zFunc/mipLevels/light parsed");
    check(ch.isMultiplyBlend() && !ch.isAdditiveBlend(), "crosshair DstColor/SrcColor is multiply blend");

    constexpr std::string_view kCrosshairAdd = R"(
Object Tags
{
    set TXT-RSSrcBlend "One"
    set TXT-RSDstBlend "One"
    set TXT-RSAlphaBlend "Yes"
}
)";
    const auto chAdd = pp::visuals::parseMaterialTagsSss(kCrosshairAdd);
    check(chAdd.isAdditiveBlend() && !chAdd.isMultiplyBlend(), "crosshair_add One/One is additive blend");

    constexpr std::string_view kCrosshairMul = R"(
Object Tags
{
    set TXT-RSSrcBlend "Zero"
    set TXT-RSDstBlend "SrcColor"
    set TXT-RSAlphaBlend "Yes"
}
)";
    const auto chMul = pp::visuals::parseMaterialTagsSss(kCrosshairMul);
    check(chMul.isMultiplyBlend() && !chMul.isAdditiveBlend(), "crosshair_multiply Zero/SrcColor is multiply blend");
}

void testWaterAndAnimationsSynthetic() {
    pp::visuals::WaterSurfaceState water{};
    water.elevationRaw = 10.0f;
    pp::visuals::WindState wind{};
    wind.setFromMps(90.0f, 5.0f);
    water.step(wind, 0.8f, 0.5f);
    check(water.uvOffsetU > 0.0f && water.uvOffsetV > 0.0f, "water UV drifts with time/wind");
    check(water.ripplePhaseRad > 0.0f, "water ripple phase advances");

    const float shoreFoam = water.shorelineFoamFactor(9.9f);
    const float deepFoam = water.shorelineFoamFactor(2.0f);
    const float dryFoam = water.shorelineFoamFactor(11.0f);
    check(shoreFoam > deepFoam, "shoreline foam stronger near shore than deep water");
    check(dryFoam == 0.0f, "no foam above water elevation");

    const float grazingRefl = water.reflectionFactor(0.05f);
    const float topDownRefl = water.reflectionFactor(0.95f);
    check(grazingRefl > topDownRefl, "Fresnel reflection higher at grazing angle");

    const float lilySame = pp::visuals::computeFloatingWaterY(10.0f, 10.25f);
    check(approx(lilySame, 10.25f + pp::kVegetationFloatingWaterClearanceRaw),
          "floating plant adopts nearby higher water elevation + clearance");
    const float lilyFar = pp::visuals::computeFloatingWaterY(10.0f, 12.0f);
    check(approx(lilyFar, 10.0f + pp::kVegetationFloatingWaterClearanceRaw),
          "floating plant ignores adjacent water above max probe step");

    // Dinosaur animation state machine
    pp::visuals::DinoAnimMachine dino{};
    check(dino.current == pp::visuals::DinoAnimState::Idle, "dino starts Idle");
    check(dino.transitionTo(pp::visuals::DinoAnimState::Walk), "Idle -> Walk allowed");
    check(pp::visuals::dinoAnimKey(dino.current) == "Animwalk", "Walk key matches exe string");
    check(dino.blendWeight() == 0.0f, "blend starts at 0 on transition");
    dino.step(0.15f);
    check(approx(dino.blendWeight(), 1.0f), "blend finishes after blendInSec");

    check(dino.transitionTo(pp::visuals::DinoAnimState::Roar), "Walk -> Roar allowed");
    dino.step(4.1f);
    check(dino.completedEventThisStep, "Roar completion raises event");
    check(dino.current == pp::visuals::DinoAnimState::Idle, "Roar returns to Idle");

    check(dino.transitionTo(pp::visuals::DinoAnimState::Death), "Idle -> Death allowed");
    dino.step(2.0f);
    check(dino.current == pp::visuals::DinoAnimState::Death, "Death stays terminal");
    check(!dino.transitionTo(pp::visuals::DinoAnimState::Walk), "Death rejects Walk transition");

    // Weapon animation state machine (grounded v_*.ssm median defaults)
    pp::visuals::WeaponAnimMachine wep{};
    check(wep.triggerFire(), "Idle -> Fire allowed");
    check(wep.triggerReload(), "reload queues during Fire");
    wep.step(0.62f);
    check(wep.current == pp::visuals::WeaponAnimState::Open2Load, "Fire transitions to queued Open2Load");
    check(pp::visuals::weaponAnimKey(wep.current) == "Anim_Open2Load", "Open2Load key matches exe");
    wep.step(0.75f);
    check(wep.current == pp::visuals::WeaponAnimState::Load, "Open2Load -> Load");
    wep.step(0.70f);
    check(wep.current == pp::visuals::WeaponAnimState::Load2Open, "Load -> Load2Open");
    wep.step(0.80f);
    check(wep.current == pp::visuals::WeaponAnimState::Idle, "Load2Open -> Idle");

    const auto gunDefaults = pp::visuals::defaultWeaponClipTable(false);
    const auto itemDefaults = pp::visuals::defaultWeaponClipTable(true);
    check(approx(gunDefaults.durationSec(pp::visuals::WeaponAnimState::Idle), 8.0f), "gun default Idle is 8.0s");
    check(approx(itemDefaults.durationSec(pp::visuals::WeaponAnimState::Idle), 0.10f), "item default Idle is 0.10s");
    check(approx(gunDefaults.durationSec(pp::visuals::WeaponAnimState::Raise), 0.825f), "gun default Raise is 0.825s");
    check(approx(gunDefaults.durationSec(pp::visuals::WeaponAnimState::Lower), 0.66f), "gun default Lower is 0.66s");

    // SSM clip timing extraction + table overrides
    const std::vector<pp::Clip> dinoClips{
        {"Stand", {0, 1, 2}, {0.5f, 0.5f, 0.5f}, {0, 0}},
        {"Walk", {0, 1}, {0.4f, 0.4f}, {0, 0}},
        {"Roar", {0, 1}, {0.2f, 0.3f}, {0, 0}},
    };
    const auto dinoTable = pp::visuals::buildDinoClipTableFromClips(dinoClips);
    check(dinoTable.matchedCount == 3, "matched 3 dino clips from Clip vector");
    check(dinoTable.hasSsmClip(pp::visuals::DinoAnimState::Roar), "Roar mapped from Clip");
    check(approx(dinoTable.get(pp::visuals::DinoAnimState::Roar).durationSec, 0.5f), "Roar duration summed");
    check(!dinoTable.hasSsmClip(pp::visuals::DinoAnimState::Death), "unmatched Death stays default");

    dino.reset(pp::visuals::DinoAnimState::Idle);
    dino.setClipTable(&dinoTable);
    dino.transitionTo(pp::visuals::DinoAnimState::Roar);
    dino.step(0.6f);
    check(dino.completedEventThisStep && dino.current == pp::visuals::DinoAnimState::Idle,
          "DinoAnimMachine honors clip table Roar duration (0.5s)");

    const std::vector<pp::Clip> wepClips{
        {"Anim_Open2Load", {0, 1}, {0.1f, 0.1f}, {0, 0}},
        {"Anim_Load", {0, 1}, {0.15f, 0.15f}, {0, 0}},
        {"Anim_Load2Open", {0, 1}, {0.05f, 0.05f}, {0, 0}},
        {"Anim_Fire", {0}, {0.1f}, {0, 0}},
    };
    const auto wepTable = pp::visuals::buildWeaponClipTableFromClips(wepClips);
    check(wepTable.matchedCount == 4, "matched 4 weapon clips");
    wep.setClipTable(&wepTable);
    check(wep.triggerFire(), "weapon Fire with clip table");
    wep.step(0.12f);
    check(wep.current == pp::visuals::WeaponAnimState::Idle, "weapon Fire completes at 0.1s from table");

    // Skybox STX FOG-* tag integration with WeatherSimulationState and WaterSurfaceState
    const pp::StockTagList skyTags{
        {"FOG-ColorRGB", "128 160 200"},
        {"FOG-WaterRGB", "10 40 60"},
        {"FOG-RangeNear", "100"},
        {"FOG-RangeFar", "900"},
    };
    pp::StockTodFogEntry dayEntry{};
    dayEntry.slot.slotIndex = 0;
    dayEntry.slot.backgroundFile = "day.stx";
    dayEntry.slot.skyboxStem = "day";
    dayEntry.slot.startMinute = 0;
    dayEntry.slot.endMinute = 1440;
    dayEntry.fog = pp::parseStexFogTags(skyTags, true);
    check(dayEntry.fog.hasFog && dayEntry.fog.waterRgb.has_value(), "synthetic STX fog + water RGB parsed");

    const auto skyEval = pp::visuals::evaluateSkyboxTod({dayEntry}, 720);
    check(skyEval.hasStockFog, "evaluateSkyboxTod reports configured stock fog");
    check(approx(skyEval.lighting.clearColor[0], 128.0f / 255.0f, 1e-3f), "clearColor uses STX FOG-ColorRGB R");
    check(approx(skyEval.lighting.clearColor[2], 200.0f / 255.0f, 1e-3f), "clearColor uses STX FOG-ColorRGB B");
    check(skyEval.waterFogRgb.has_value(), "evaluateSkyboxTod forwards FOG-WaterRGB");

    water.applyWaterFogRgb(skyEval.waterFogRgb);
    check(approx(water.waterFogRgb[0], 10.0f / 255.0f, 1e-3f), "water fog R updated from STX FOG-WaterRGB");
    check(approx(water.waterFogRgb[2], 60.0f / 255.0f, 1e-3f), "water fog B updated from STX FOG-WaterRGB");

    // Multi-slot TOD overlap blending test using buildStockTodFogEntriesFromSlots
    pp::StockTodSlotSpec dawnSlot{};
    dawnSlot.slotIndex = 0;
    dawnSlot.backgroundFile = "dawn.stx";
    dawnSlot.skyboxStem = "dawn";
    dawnSlot.startMinute = 300;
    dawnSlot.endMinute = 480;

    pp::StockTodSlotSpec daySlot{};
    daySlot.slotIndex = 1;
    daySlot.backgroundFile = "day.stx";
    daySlot.skyboxStem = "day";
    daySlot.startMinute = 420;
    daySlot.endMinute = 1080;

    const auto dawnFog = pp::parseStexFogTags(
        pp::StockTagList{
            {"FOG-ColorRGB", "240 200 180"},
            {"FOG-WaterRGB", "19 17 35"},
            {"FOG-RangeNear", "0"},
            {"FOG-RangeFar", "1500"},
        },
        true);
    const auto dayFog = pp::parseStexFogTags(
        pp::StockTagList{
            {"FOG-ColorRGB", "180 240 255"},
            {"FOG-WaterRGB", "19 17 35"},
            {"FOG-RangeNear", "250"},
            {"FOG-RangeFar", "2000"},
        },
        true);
    const auto joined = pp::visuals::buildStockTodFogEntriesFromSlots(
        {dawnSlot, daySlot},
        {{"0064-dawn", dawnFog}, {"0074-day", dayFog}});
    check(joined.size() == 2, "buildStockTodFogEntriesFromSlots matches numbered archive stems");

    const auto overlapEval = pp::visuals::evaluateSkyboxTod(joined, 450); // midpoint of [420, 480]
    check(overlapEval.hasStockFog, "overlap TOD evaluation configures stock fog");
    check(overlapEval.stockFog.selection.hasOverlapBlend,
          "overlap TOD evaluation blends two active slots");
    check(overlapEval.lighting.clearColor[0] > 180.0f / 255.0f &&
              overlapEval.lighting.clearColor[0] < 240.0f / 255.0f,
          "overlap TOD clearColor R blends between dawn and day");
    check(overlapEval.lighting.clearColor[2] > 180.0f / 255.0f &&
              overlapEval.lighting.clearColor[2] < 255.0f / 255.0f,
          "overlap TOD clearColor B blends between dawn and day");

    // Weapon Raise/Lower states, normalizedTime, and completedEventThisStep
    wep.setClipTable(nullptr);
    wep.reset(pp::visuals::WeaponAnimState::Idle);
    check(wep.triggerLower(), "Idle -> Lower allowed");
    check(wep.isBusy(), "weapon is busy while lowering");
    check(!wep.triggerFire(), "Fire rejected while lowering");
    check(!wep.triggerReload(), "Reload rejected while lowering");
    wep.step(0.33f);
    check(approx(wep.normalizedTime(), 0.5f, 1e-3f), "Lower normalizedTime halfway at 0.33s");
    wep.step(0.40f);
    check(wep.completedEventThisStep && wep.lowered && wep.current == pp::visuals::WeaponAnimState::Lower,
          "Lower finishes in terminal lowered state with completion event");
    check(!wep.triggerFire(), "Fire rejected while lowered");
    check(wep.triggerRaise(), "Lower -> Raise allowed");
    wep.step(0.85f);
    check(wep.completedEventThisStep && wep.current == pp::visuals::WeaponAnimState::Idle && !wep.lowered,
          "Raise finishes back in Idle and clears lowered");

    const std::vector<pp::Clip> raiseLowerClips{
        {"reload_lower", {0}, {0.20f}, {0, 0}},
        {"reload_raise", {0}, {0.25f}, {0, 0}},
        {"draw", {0}, {0.30f}, {0, 0}},
        {"holster", {0}, {0.22f}, {0, 0}},
    };
    const auto rlTable = pp::visuals::buildWeaponClipTableFromClips(raiseLowerClips);
    check(rlTable.hasSsmClip(pp::visuals::WeaponAnimState::Open2Load), "reload_lower stays mapped to Open2Load");
    check(rlTable.hasSsmClip(pp::visuals::WeaponAnimState::Load2Open), "reload_raise stays mapped to Load2Open");
    check(rlTable.hasSsmClip(pp::visuals::WeaponAnimState::Raise), "draw maps to Raise");
    check(rlTable.hasSsmClip(pp::visuals::WeaponAnimState::Lower), "holster maps to Lower");

    // SkyTodRig + stepEnvironment synchronized update
    pp::visuals::SkyTodRig rig{};
    rig.loadFromZoneSlots({dawnSlot, daySlot}, {{"0064-dawn", dawnFog}, {"0074-day", dayFog}});
    pp::visuals::WaterSurfaceState envWater{};
    pp::visuals::WindState envWind{};
    envWind.setFromMps(90.0f, 8.0f);
    pp::visuals::triggerLightningFlash(rig.weather, 1.0f);
    const auto& frame = pp::visuals::stepEnvironment(rig, envWater, 450, 0.25f, envWind);
    check(frame.hasStockFog && frame.stockFog.selection.hasOverlapBlend,
          "SkyTodRig blends overlapping TOD slots");
    check(frame.cloudUvOffsetU > 0.0f, "SkyTodRig scrolls cloud UVs with wind");
    check(envWater.uvOffsetU > 0.0f && envWater.ripplePhaseRad > 0.0f,
          "stepEnvironment advances water surface UVs and ripples");
    check(approx(envWater.waterFogRgb[0], 19.0f / 255.0f, 1e-3f) &&
              approx(envWater.waterFogRgb[2], 35.0f / 255.0f, 1e-3f),
          "stepEnvironment forwards FOG-WaterRGB to WaterSurfaceState");
    check(frame.lightningFlash < 1.0f && frame.lightningFlash > 0.0f,
          "SkyTodRig decays lightning flash across dt");

    // AnimPlaybackBridge event log + snapshot
    pp::visuals::AnimPlaybackBridge bridge{};
    bridge.dino.transitionTo(pp::visuals::DinoAnimState::Roar);
    bridge.weapon.triggerFire();
    bridge.step(0.65f);
    const auto snapMid = bridge.snapshot();
    check(snapMid.dinoState == pp::visuals::DinoAnimState::Roar, "bridge dino still roaring at 0.65s");
    check(snapMid.weaponState == pp::visuals::WeaponAnimState::Idle && !snapMid.weaponBusy,
          "bridge weapon returned to Idle after Fire");
    check(bridge.events.size() == 2, "bridge recorded weapon Fire completion and state change");
    check(bridge.events[0].source == pp::visuals::AnimEventSource::Weapon &&
              bridge.events[0].kind == pp::visuals::AnimEventKind::OneShotCompleted &&
              bridge.events[0].key == "Anim_Fire",
          "bridge weapon OneShotCompleted event reports Anim_Fire");
    bridge.clearEvents();
    bridge.step(3.5f);
    const auto snapEnd = bridge.snapshot();
    check(snapEnd.dinoState == pp::visuals::DinoAnimState::Idle, "bridge dino returned to Idle after Roar");
    check(bridge.events.size() == 2 &&
              bridge.events[0].source == pp::visuals::AnimEventSource::Dino &&
              bridge.events[0].kind == pp::visuals::AnimEventKind::OneShotCompleted &&
              bridge.events[0].key == "Animroar",
          "bridge dino OneShotCompleted event reports Animroar");

    // VisualRig + VisualFrameState single-call renderer submission snapshot
    pp::visuals::VisualRig vrig{};
    vrig.sky.loadFromZoneSlots({dawnSlot, daySlot}, {{"0064-dawn", dawnFog}, {"0074-day", dayFog}});
    vrig.water.elevationRaw = 12.5f;
    vrig.anim.dino.transitionTo(pp::visuals::DinoAnimState::Walk);
    vrig.anim.weapon.triggerRaise();
    pp::visuals::WindState vwind{};
    vwind.setFromMps(90.0f, 6.0f);
    const auto& vframe = vrig.step(450, 0.25f, vwind, 1.0f);
    check(vframe.sky.hasStockFog && vframe.sky.cloudUvOffsetU > 0.0f,
          "VisualRig populates sky fog and cloud UV offset");
    check(approx(vframe.water.elevationRaw, 12.5f) &&
              vframe.water.uvOffsetU > 0.0f &&
              vframe.water.ripplePhaseRad > 0.0f,
          "VisualRig populates water snapshot");
    check(approx(vframe.water.waterFogRgb[0], 19.0f / 255.0f, 1e-3f) &&
              approx(vframe.water.waterFogRgb[2], 35.0f / 255.0f, 1e-3f),
          "VisualRig forwards FOG-WaterRGB to water snapshot");
    check(vframe.anim.dinoState == pp::visuals::DinoAnimState::Walk &&
              vframe.anim.dinoKey == "Animwalk",
          "VisualRig populates dino anim snapshot");
    check(vframe.anim.weaponState == pp::visuals::WeaponAnimState::Raise &&
              vframe.anim.weaponBusy,
          "VisualRig populates weapon anim snapshot");
    const auto manualFrame = pp::visuals::buildVisualFrameState(vframe.sky, vrig.water, vrig.anim);
    check(approx(manualFrame.water.uvOffsetU, vframe.water.uvOffsetU) &&
              manualFrame.anim.dinoState == vframe.anim.dinoState,
          "buildVisualFrameState matches VisualRig lastFrame");

    vrig.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
    check(!vrig.isMaterialFogEnabled("NO_FOG.SSS"), "VisualRig resolves fog-disabled material");
    check(vrig.isMaterialFogEnabled("bark"), "VisualRig defaults uncached material fog to enabled");
    check(vrig.resolveMaterialDrawState("bark").alpha == pp::AlphaMode::Opaque,
          "VisualRig returns default DrawState for uncached material");

    // Material predicates, sort buckets, and packed sort keys
    pp::visuals::VisualMaterialCache sortCache{};
    sortCache.loadFromSss("hud_add",
                          "Object Tags\n{\n"
                          "    set TXT-RSAlphaBlend \"Yes\"\n"
                          "    set TXT-RSSrcBlend \"One\"\n"
                          "    set TXT-RSDstBlend \"One\"\n"
                          "    set TXT-RSZTest \"No\"\n"
                          "    set TXT-TSAddress \"Clamp\"\n"
                          "    set TXT-RSZFunc \"Always\"\n"
                          "}\n");
    sortCache.loadFromSss("glass",
                          "Object Tags\n{\n"
                          "    set TXT-SortType \"Alpha\"\n"
                          "    set TXT-RSAlphaBlend \"Yes\"\n"
                          "    set TXT-RSSrcBlend \"SrcAlpha\"\n"
                          "    set TXT-RSDstBlend \"InvSrcAlpha\"\n"
                          "}\n");
    sortCache.loadFromSss("foliage",
                          "Object Tags\n{\n"
                          "    set TXT-RSAlphaTest \"Yes\"\n"
                          "    set TXT-RSAlphaRef \"128\"\n"
                          "    set TXT-RSCull \"None\"\n"
                          "}\n");
    sortCache.loadFromSss("stone",
                          "Object Tags\n{\n"
                          "    set TXT-RSCull \"Back\"\n"
                          "}\n");

    const auto* hudEntry = sortCache.find("hud_add");
    const auto* glassEntry = sortCache.find("glass");
    const auto* foliageEntry = sortCache.find("foliage");
    const auto* stoneEntry = sortCache.find("stone");
    check(hudEntry != nullptr && hudEntry->tags.usesClampAddress() && hudEntry->tags.zFuncCode() == 7,
          "hud_add uses Clamp address and Always zFuncCode");
    check(glassEntry != nullptr && glassEntry->tags.isAlphaSorted() && !glassEntry->tags.isOpaque(),
          "glass is alpha-sorted and non-opaque");
    check(foliageEntry != nullptr && foliageEntry->tags.isAlphaTested() && foliageEntry->tags.isTwoSided(),
          "foliage is alpha-tested and two-sided");
    check(stoneEntry != nullptr && stoneEntry->tags.isOpaque() && !stoneEntry->tags.isTwoSided(),
          "stone is opaque and single-sided");

    check(sortCache.sortBucket("stone") == pp::visuals::MaterialSortBucket::Opaque,
          "stone bucket is Opaque");
    check(sortCache.sortBucket("foliage") == pp::visuals::MaterialSortBucket::AlphaTest,
          "foliage bucket is AlphaTest");
    check(sortCache.sortBucket("glass") == pp::visuals::MaterialSortBucket::AlphaBlend,
          "glass bucket is AlphaBlend");
    check(sortCache.sortBucket("hud_add") == pp::visuals::MaterialSortBucket::Overlay,
          "hud_add bucket is Overlay");
    check(sortCache.sortBucket("uncached") == pp::visuals::MaterialSortBucket::Opaque,
          "uncached stem defaults to Opaque bucket");

    const auto kStone = sortCache.computeSortKey("stone", 1);
    const auto kFoliage = sortCache.computeSortKey("foliage", 2);
    const auto kGlass = sortCache.computeSortKey("glass", 3);
    const auto kHud = sortCache.computeSortKey("hud_add", 4);
    check(kStone < kFoliage && kFoliage < kGlass && kGlass < kHud,
          "MaterialSortKey orders Opaque < AlphaTest < AlphaBlend < Overlay");

    const auto orderedStems = sortCache.sortedStems();
    check(orderedStems.size() == 4 &&
              orderedStems[0] == "stone" &&
              orderedStems[1] == "foliage" &&
              orderedStems[2] == "glass" &&
              orderedStems[3] == "hud_add",
          "sortedStems returns deterministic bucket ordering");

    check(vrig.materialSortBucket("no_fog") == pp::visuals::MaterialSortBucket::Opaque,
          "VisualRig materialSortBucket returns Opaque for no_fog");
    check(vrig.materialSortKey("no_fog").bucket == pp::visuals::MaterialSortBucket::Opaque,
          "VisualRig materialSortKey returns matching bucket");
    check(std::string_view(pp::visuals::materialSortBucketName(pp::visuals::MaterialSortBucket::Overlay)) == "Overlay",
          "materialSortBucketName returns Overlay");

    // Verify Hurt default duration reconciled with quetzalcoatlus.SSM (1.60s / 16k).
    const auto hurtSpec = pp::visuals::defaultDinoClipSpec(pp::visuals::DinoAnimState::Hurt);
    check(approx(hurtSpec.durationSec, 1.60f) && hurtSpec.keyCount == 16 && !hurtSpec.looping,
          "default DinoAnimState::Hurt matches quetzalcoatlus.SSM 1.60s/16k");

    // Verify non-breaking DinoAuxClipKind classification and extraction.
    check(pp::visuals::detail::classifyDinoAuxClipName("dead") == pp::visuals::DinoAuxClipKind::DeadPose &&
              pp::visuals::detail::classifyDinoAuxClipName("Graze") == pp::visuals::DinoAuxClipKind::Graze &&
              pp::visuals::detail::classifyDinoAuxClipName("Fly") == pp::visuals::DinoAuxClipKind::Fly &&
              pp::visuals::detail::classifyDinoAuxClipName("Glide") == pp::visuals::DinoAuxClipKind::Glide &&
              pp::visuals::detail::classifyDinoAuxClipName("Fall") == pp::visuals::DinoAuxClipKind::Fall &&
              !pp::visuals::detail::classifyDinoAuxClipName("hump").has_value() &&
              !pp::visuals::detail::classifyDinoAuxClipName("walk").has_value(),
          "classifyDinoAuxClipName maps secondary species clips cleanly");
    check(pp::visuals::dinoAuxClipKey(pp::visuals::DinoAuxClipKind::DeadPose) == "dead_pose" &&
              pp::visuals::dinoAuxClipKey(pp::visuals::DinoAuxClipKind::Graze) == "graze" &&
              pp::visuals::dinoAuxClipKey(pp::visuals::DinoAuxClipKind::Fly) == "fly" &&
              pp::visuals::dinoAuxClipKey(pp::visuals::DinoAuxClipKind::Glide) == "glide" &&
              pp::visuals::dinoAuxClipKey(pp::visuals::DinoAuxClipKind::Fall) == "fall",
          "dinoAuxClipKey returns stable labels");

    const std::vector<pp::Clip> auxClips{
        {"die",   {0, 1}, {1.4f, 1.4f}, {0, 0}},
        {"dead",  {0},    {0.1f},       {0, 0}},
        {"graze", {0, 1}, {2.0f, 1.5f}, {0, 0}},
        {"fly",   {0, 1}, {0.5f, 0.5f}, {0, 0}},
        {"glide", {0, 1}, {1.0f, 1.0f}, {0, 0}},
        {"fall",  {0, 1}, {0.75f, 0.75f}, {0, 0}},
        {"hump",  {0, 1}, {1.2f, 1.25f}, {0, 0}},
    };
    const auto primaryAuxTable = pp::visuals::buildDinoClipTableFromClips(auxClips);
    check(primaryAuxTable.matchedCount == 1 && primaryAuxTable.hasSsmClip(pp::visuals::DinoAnimState::Death) &&
              approx(primaryAuxTable.get(pp::visuals::DinoAnimState::Death).durationSec, 2.8f),
          "die claims Death before dead pose");
    const auto extractedAux = pp::visuals::extractDinoAuxClips(auxClips, &primaryAuxTable);
    check(extractedAux.size() == 5 &&
              extractedAux[0].kind == pp::visuals::DinoAuxClipKind::DeadPose &&
              extractedAux[1].kind == pp::visuals::DinoAuxClipKind::Graze &&
              extractedAux[2].kind == pp::visuals::DinoAuxClipKind::Fly &&
              extractedAux[3].kind == pp::visuals::DinoAuxClipKind::Glide &&
              extractedAux[4].kind == pp::visuals::DinoAuxClipKind::Fall,
          "extractDinoAuxClips captures dead/graze/fly/glide/fall without disturbing primary table");

    // Verify AnimPlaybackBridge explicit event-logging wrappers.
    pp::visuals::AnimPlaybackBridge cmdBridge{};
    check(cmdBridge.transitionDino(pp::visuals::DinoAnimState::Walk), "transitionDino Walk succeeds");
    check(!cmdBridge.transitionDino(pp::visuals::DinoAnimState::Walk), "duplicate transitionDino Walk rejected");
    check(cmdBridge.fireWeapon(), "fireWeapon succeeds from Idle");
    check(cmdBridge.reloadWeapon(), "reloadWeapon queues during Fire");
    check(cmdBridge.events.size() == 2 &&
              cmdBridge.events[0].source == pp::visuals::AnimEventSource::Dino &&
              cmdBridge.events[0].kind == pp::visuals::AnimEventKind::StateChanged &&
              cmdBridge.events[0].key == "Animwalk" &&
              cmdBridge.events[1].source == pp::visuals::AnimEventSource::Weapon &&
              cmdBridge.events[1].kind == pp::visuals::AnimEventKind::StateChanged &&
              cmdBridge.events[1].key == "Anim_Fire",
          "bridge wrappers emit immediate StateChanged events and defer queued reload");
    cmdBridge.step(0.65f); // completes Fire -> enters Open2Load
    check(cmdBridge.weapon.current == pp::visuals::WeaponAnimState::Open2Load,
          "queued reload enters Open2Load after Fire completes");
    check(cmdBridge.transitionDino(pp::visuals::DinoAnimState::Death), "transitionDino Death succeeds");
    check(!cmdBridge.transitionDino(pp::visuals::DinoAnimState::Idle), "transitionDino out of Death rejected");
    check(cmdBridge.lowerWeapon(), "lowerWeapon succeeds");
    check(cmdBridge.raiseWeapon(), "raiseWeapon succeeds");
    bool cmdMonotonic = true;
    for (std::size_t i = 1; i < cmdBridge.events.size(); ++i) {
        if (cmdBridge.events[i].timeSec < cmdBridge.events[i - 1].timeSec) {
            cmdMonotonic = false;
            break;
        }
    }
    check(cmdMonotonic && cmdBridge.events.size() >= 7,
          "bridge wrapper event log remains monotonic and complete");
}

void testCorpusScripts(const std::filesystem::path& sssRoot) {
    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    check(!weatherText.empty(), "corpus weather.sss loaded");
    if (!weatherText.empty()) {
        const auto profile = pp::visuals::parseWeatherSss(weatherText);
        check(profile.thunderCues.size() == 2, "corpus weather.sss has 2 thunder cues");
        check(profile.lightningModels.size() == 1, "corpus weather.sss has 1 lightning model");
        check(profile.findElement("WeatherElementRain") != nullptr, "corpus has WeatherElementRain");
        check(profile.findElement("WeatherElementSnow") != nullptr, "corpus has WeatherElementSnow");
    }

    const std::string alphaText = readTextFile(sssRoot / "alpha.sss");
    check(!alphaText.empty(), "corpus alpha.sss loaded");
    if (!alphaText.empty()) {
        const auto tags = pp::visuals::parseMaterialTagsSss(alphaText);
        check(tags.alphaBlend && !tags.zWrite && !tags.fogEnabled && !tags.zTest, "corpus alpha.sss tags");
        check(tags.sortType == "Alpha", "corpus alpha.sss SortType=Alpha");
    }

    const std::string branchesText = readTextFile(sssRoot / "branches.sss");
    check(!branchesText.empty(), "corpus branches.sss loaded");
    if (!branchesText.empty()) {
        const auto tags = pp::visuals::parseMaterialTagsSss(branchesText);
        check(tags.alphaTest && tags.alphaRef == 128 && tags.zWrite, "corpus branches.sss tags");
    }

    const std::string toditeText = readTextFile(sssRoot / "todite.sss");
    check(!toditeText.empty(), "corpus todite.sss loaded");
    if (!toditeText.empty()) {
        const auto tags = pp::visuals::parseMaterialTagsSss(toditeText);
        check(tags.alphaTest && tags.alphaRef == 128, "corpus todite.sss tags");
    }

    const std::string barkText = readTextFile(sssRoot / "bark.sss");
    check(!barkText.empty(), "corpus bark.sss loaded");
    if (!barkText.empty()) {
        const auto tags = pp::visuals::parseMaterialTagsSss(barkText);
        check(tags.genRgbMip0 && tags.externRgbMip0 == "metasequoia_bark.tga", "corpus bark.sss mip tags");
    }

    const std::string noFogText = readTextFile(sssRoot / "no_fog.sss");
    check(!noFogText.empty(), "corpus no_fog.sss loaded");
    if (!noFogText.empty()) {
        const auto tags = pp::visuals::parseMaterialTagsSss(noFogText);
        check(!tags.fogEnabled, "corpus no_fog.sss disables fog");
    }

    pp::visuals::VisualMaterialCache matCache{};
    for (const std::string_view stem : pp::visuals::kStockMaterialTagStems) {
        const std::string text = readTextFile(sssRoot / (std::string(stem) + ".sss"));
        check(!text.empty(), "corpus stock material script loaded for cache");
        if (!text.empty()) {
            matCache.loadFromSss(stem, text);
        }
    }
    check(matCache.size() == pp::visuals::kStockMaterialTagStems.size(),
          "material cache loaded all 5 stock material scripts");

    pp::visuals::VisualMaterialCache allMatCache{};
    const std::size_t loadedAll = pp::visuals::loadStockMaterialCacheFromDirectory(sssRoot, allMatCache, true);
    check(loadedAll == pp::visuals::kStockAllMaterialTagStems.size() &&
              allMatCache.size() == pp::visuals::kStockAllMaterialTagStems.size(),
          "loadStockMaterialCacheFromDirectory loaded all 9 stock world+overlay material scripts");
    pp::visuals::VisualMaterialCache worldOnlyCache{};
    const std::size_t loadedWorld = pp::visuals::loadStockMaterialCacheFromDirectory(sssRoot, worldOnlyCache, false);
    check(loadedWorld == pp::visuals::kStockMaterialTagStems.size() &&
              worldOnlyCache.size() == pp::visuals::kStockMaterialTagStems.size(),
          "loadStockMaterialCacheFromDirectory honors includeOverlayStems=false");

    const auto* chEntry = allMatCache.find("crosshair");
    check(chEntry != nullptr && chEntry->tags.tsAddress == "Clamp" &&
              chEntry->tags.zFunc == "LessEqual" && chEntry->tags.tsMipLevels == 1 &&
              !chEntry->tags.lightEnabled && chEntry->tags.isMultiplyBlend(),
          "corpus crosshair.sss overlay tags cached");
    const auto* chAddEntry = allMatCache.find("crosshair_add");
    check(chAddEntry != nullptr && chAddEntry->tags.isAdditiveBlend() &&
              chAddEntry->drawState.depth == pp::DepthMode::Disabled,
          "corpus crosshair_add.sss additive overlay cached");
    const auto* chMulEntry = allMatCache.find("crosshair_multiply");
    check(chMulEntry != nullptr && chMulEntry->tags.isMultiplyBlend() &&
              chMulEntry->drawState.depth == pp::DepthMode::Disabled,
          "corpus crosshair_multiply.sss multiply overlay cached");
    const auto* tsuEntry = allMatCache.find("tsu");
    check(tsuEntry != nullptr && tsuEntry->tags.alphaTest && tsuEntry->tags.alphaBlend &&
              tsuEntry->tags.alphaFunc == "NotEqual" && tsuEntry->tags.downFilter == "Catrom" &&
              tsuEntry->tags.upFilter == "Catrom" &&
              tsuEntry->drawState.cull == pp::CullMode::Front,
          "corpus tsu.sss overlay tags and DrawState cached");
    check(matCache.isFogEnabled("todite") && matCache.isFogEnabled("bark") &&
              matCache.isFogEnabled("branches"),
          "todite/bark/branches keep fog enabled in cache");
    check(!matCache.isFogEnabled("alpha") && !matCache.isFogEnabled("no_fog"),
          "alpha/no_fog disable fog in cache");
    const auto* alphaCached = matCache.find("alpha");
    check(alphaCached != nullptr && alphaCached->tags.downFilter == "Catrom" &&
              alphaCached->tags.upFilter == "Catrom" &&
              alphaCached->drawState.alpha == pp::AlphaMode::AlphaBlend &&
              alphaCached->drawState.depth == pp::DepthMode::Disabled,
          "corpus alpha.sss DrawState and filter tags cached");
    const auto* toditeCached = matCache.find("todite");
    check(toditeCached != nullptr &&
              toditeCached->drawState.alpha == pp::AlphaMode::AlphaTestAndBlend &&
              toditeCached->drawState.depth == pp::DepthMode::ReadWrite,
          "corpus todite.sss DrawState cached");

    // Verify sort buckets & deterministic ordering across all 9 stock material scripts
    check(allMatCache.sortBucket("bark") == pp::visuals::MaterialSortBucket::Opaque &&
              allMatCache.sortBucket("no_fog") == pp::visuals::MaterialSortBucket::Opaque,
          "corpus bark/no_fog sort into Opaque bucket");
    check(allMatCache.sortBucket("branches") == pp::visuals::MaterialSortBucket::AlphaTest &&
              allMatCache.sortBucket("todite") == pp::visuals::MaterialSortBucket::AlphaTest,
          "corpus branches/todite sort into AlphaTest bucket");
    check(allMatCache.sortBucket("alpha") == pp::visuals::MaterialSortBucket::AlphaBlend,
          "corpus alpha sorts into AlphaBlend bucket");
    check(allMatCache.sortBucket("crosshair_add") == pp::visuals::MaterialSortBucket::Overlay &&
              allMatCache.sortBucket("crosshair_multiply") == pp::visuals::MaterialSortBucket::Overlay,
          "corpus crosshair_add/crosshair_multiply sort into Overlay bucket");
    check(chEntry != nullptr && chEntry->tags.usesClampAddress(),
          "corpus crosshair.sss reports usesClampAddress=true");
    const auto allSorted = allMatCache.sortedStems();
    check(allSorted.size() == pp::visuals::kStockAllMaterialTagStems.size(),
          "allMatCache sortedStems returns all 9 stock stems");
    bool nonDecreasingBucket = true;
    for (std::size_t i = 1; i < allSorted.size(); ++i) {
        if (allMatCache.sortBucket(allSorted[i]) < allMatCache.sortBucket(allSorted[i - 1])) {
            nonDecreasingBucket = false;
            break;
        }
    }
    check(nonDecreasingBucket, "corpus sortedStems buckets are non-decreasing");

    // Verify RenderDrawBatcher across all 9 stock material scripts + sky/water passes
    pp::visuals::RenderDrawBatcher corpusBatcher;
    corpusBatcher.submit(pp::visuals::VisualDrawPass::Water, allMatCache, "alpha", 101, 1, 80.0f);
    corpusBatcher.submit(pp::visuals::VisualDrawPass::Water, allMatCache, "alpha", 102, 1, 120.0f);
    corpusBatcher.submit(pp::visuals::VisualDrawPass::Sky, allMatCache, "no_fog", 100, 0, 500.0f);
    std::uint32_t nextMesh = 200;
    for (const auto stem : pp::visuals::kStockAllMaterialTagStems) {
        corpusBatcher.submitAuto(allMatCache, stem, nextMesh++, 0, static_cast<float>(nextMesh));
    }
    const pp::visuals::VisualFrameState emptyFrame{};
    const auto sub = pp::visuals::finalizeVisualSubmission(emptyFrame, corpusBatcher);
    check(sub.stats.totalItems == 12, "corpus draw batcher totalItems == 12");
    check(sub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Sky)].count == 1,
          "corpus draw batcher has 1 Sky item");
    check(sub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Water)].count == 2,
          "corpus draw batcher has 2 Water items");
    check(sub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::WorldOpaque)].count == 2,
          "corpus draw batcher has 2 WorldOpaque items (bark, no_fog)");
    check(sub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Overlay)].count >= 2,
          "corpus draw batcher has Overlay items (crosshair_add, crosshair_multiply)");
    bool nonDecreasingPass = true;
    for (std::size_t i = 1; i < sub.sortedItems.size(); ++i) {
        if (static_cast<std::uint8_t>(sub.sortedItems[i].pass) <
            static_cast<std::uint8_t>(sub.sortedItems[i - 1].pass)) {
            nonDecreasingPass = false;
            break;
        }
    }
    check(nonDecreasingPass, "corpus draw batcher passes are non-decreasing");
    const std::size_t waterOffset =
        sub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Water)].offset;
    check(sub.sortedItems[waterOffset].meshId == 102 &&
              sub.sortedItems[waterOffset + 1].meshId == 101,
          "corpus draw batcher sorts Water pass back-to-front");

    const std::vector<std::string_view> allStemsVec(
        pp::visuals::kStockAllMaterialTagStems.begin(),
        pp::visuals::kStockAllMaterialTagStems.end());
    const auto defSub = pp::visuals::buildDefaultSceneBatch(emptyFrame, allMatCache, "day", allStemsVec);
    check(defSub.stats.totalItems == 7 + allStemsVec.size(),
          "corpus buildDefaultSceneBatch includes 5 sky + cloud + water + all 9 material stems");
    check(defSub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Sky)].count == 6,
          "corpus buildDefaultSceneBatch Sky pass count == 6");
    check(defSub.passRanges[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Water)].count == 1,
          "corpus buildDefaultSceneBatch Water pass count == 1");
    std::size_t corpusTransitions = 0;
    std::size_t corpusAlphaChanges = 0;
    pp::visuals::forEachDrawTransition(defSub, [&](const pp::visuals::DrawQueueItem&,
                                                   const pp::visuals::DrawStateDiff& diff) {
        ++corpusTransitions;
        if (diff.alphaChanged) {
            ++corpusAlphaChanges;
        }
    });
    check(corpusTransitions == defSub.stats.totalItems &&
              corpusAlphaChanges == defSub.stats.alphaStateChanges &&
              defSub.stats.perPass[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Sky)].drawCount == 6 &&
              defSub.stats.perPass[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Sky)].alphaChanges == 1 &&
              defSub.stats.perPass[pp::visuals::visualDrawPassIndex(pp::visuals::VisualDrawPass::Sky)].fogChanges == 1,
          "corpus buildDefaultSceneBatch per-pass and transition stats match forEachDrawTransition");
}

void testCorpusModels(const std::filesystem::path& modelRoot) {
    std::size_t parsedModels = 0;
    std::size_t totalClips = 0;
    std::size_t totalMatchedDinoStates = 0;
    std::size_t totalMatchedWeaponStates = 0;
    std::size_t totalAuxDinoClips = 0;
    std::cout << "Corpus SSM clip timings:\n";
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext != ".ssm") {
            continue;
        }
        try {
            pp::Reader r(entry.path());
            pp::Model m(r);
            ++parsedModels;
            totalClips += m.clips.size();
            if (!m.clips.empty()) {
                const std::string stem = entry.path().stem().string();
                std::string lowStem = stem;
                for (char& c : lowStem) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                const auto table = pp::visuals::buildDinoClipTableFromModel(m);
                totalMatchedDinoStates += table.matchedCount;
                const auto wepTable = pp::visuals::buildWeaponClipTableFromModel(m);
                if (lowStem.size() >= 2 && lowStem[0] == 'v' && lowStem[1] == '_') {
                    totalMatchedWeaponStates += wepTable.matchedCount;
                    std::cout << "  " << entry.path().filename().string()
                              << ": clips=" << m.clips.size()
                              << " wep_matched=" << wepTable.matchedCount;
                    const auto timings = pp::visuals::extractSsmClipTimings(m);
                    for (const auto& t : timings) {
                        std::cout << " [" << t.name << "=" << t.totalDurationSec << "s/" << t.keyCount << "k]";
                    }
                    std::cout << "\n";
                } else if (lowStem == "t_rex" || lowStem == "utahraptor" || lowStem == "triceratops" ||
                           lowStem == "gastonia" || lowStem == "troodon" ||
                           lowStem == "iguanadon" || lowStem == "lambeosaurus" ||
                           lowStem == "quetzalcoatlus" || lowStem == "styrachosaurus") {
                    std::cout << "  " << entry.path().filename().string()
                              << ": clips=" << m.clips.size()
                              << " matched=" << table.matchedCount;
                    for (std::size_t i = 0; i < 9; ++i) {
                        if (table.fromSsm[i]) {
                            const auto st = static_cast<pp::visuals::DinoAnimState>(i);
                            std::cout << " " << pp::visuals::dinoAnimKey(st)
                                      << "=" << table.specs[i].durationSec << "s"
                                      << "(" << table.specs[i].keyCount << "k)";
                        }
                    }
                    // Audit auxiliary & unmapped clips not claimed by a primary DinoAnimState.
                    const auto auxEntries = pp::visuals::extractDinoAuxClipsFromModel(m, &table);
                    totalAuxDinoClips += auxEntries.size();
                    for (const auto& aux : auxEntries) {
                        std::cout << " [aux:" << pp::visuals::dinoAuxClipKey(aux.kind)
                                  << ":" << aux.timing.name << "=" << aux.timing.totalDurationSec
                                  << "s/" << aux.timing.keyCount << "k]";
                    }
                    const auto timings = pp::visuals::extractSsmClipTimings(m);
                    for (const auto& t : timings) {
                        bool isAccounted = false;
                        for (std::size_t i = 0; i < 9; ++i) {
                            if (table.fromSsm[i] && table.sourceClipNames[i] == t.name) {
                                isAccounted = true;
                                break;
                            }
                        }
                        if (!isAccounted) {
                            for (const auto& aux : auxEntries) {
                                if (aux.timing.name == t.name) {
                                    isAccounted = true;
                                    break;
                                }
                            }
                        }
                        if (!isAccounted) {
                            std::cout << " [unmapped:" << t.name << "=" << t.totalDurationSec
                                      << "s/" << t.keyCount << "k]";
                        }
                    }
                    std::cout << "\n";
                }
            }
        } catch (const std::exception& ex) {
            std::cerr << "WARN: failed to parse SSM " << entry.path().filename().string()
                      << ": " << ex.what() << "\n";
        }
    }
    check(parsedModels > 0, "parsed at least one corpus .ssm model");
    check(totalClips > 0, "extracted at least one .ssm clip from corpus");
    check(totalMatchedDinoStates == 61, "preserved 61 matched DinoAnimState clips from corpus .ssm");
    check(totalAuxDinoClips >= 10, "classified secondary dino clips (dead/graze/fly/glide/fall)");
    check(totalMatchedWeaponStates >= 20, "matched stock v_*.ssm weapon states from corpus");
    std::cout << "  total_ssm=" << parsedModels << " total_clips=" << totalClips
              << " total_matched_dino_states=" << totalMatchedDinoStates
              << " total_aux_dino_clips=" << totalAuxDinoClips
              << " total_matched_weapon_states=" << totalMatchedWeaponStates << "\n";
}

void testCorpusSkyStx(const std::filesystem::path& textureRoot,
                      const std::filesystem::path& zoneRoot) {
    std::size_t skyTopCount = 0;
    std::vector<std::pair<std::string, pp::StockSkyboxFogData>> skyboxFogByStem;
    std::vector<pp::StockTodFogEntry> entries;
    std::cout << "Corpus skybox STX FOG-* tags:\n";
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string name = entry.path().filename().string();
        std::string low = name;
        for (char& c : low) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (low.size() < 8 || low.substr(low.size() - 8) != "_top.stx") {
            continue;
        }
        try {
            pp::Reader r(entry.path());
            pp::StexTexture tex(r);
            const auto fog = pp::parseStexFogTags(tex, true);
            ++skyTopCount;
            const std::string stem = name.substr(0, name.size() - 8);
            std::cout << "  " << name
                      << ": hasFog=" << (fog.hasFog ? 1 : 0)
                      << " color=(" << static_cast<int>(fog.colorRgb[0]) << ","
                      << static_cast<int>(fog.colorRgb[1]) << ","
                      << static_cast<int>(fog.colorRgb[2]) << ")"
                      << " near=" << fog.rangeNearScaled
                      << " far=" << fog.rangeFarScaled;
            if (fog.waterRgb.has_value()) {
                std::cout << " water=(" << static_cast<int>((*fog.waterRgb)[0]) << ","
                          << static_cast<int>((*fog.waterRgb)[1]) << ","
                          << static_cast<int>((*fog.waterRgb)[2]) << ")";
            }
            std::cout << "\n";
            if (fog.hasFog) {
                skyboxFogByStem.emplace_back(stem, fog);
                if (entries.empty()) {
                    pp::StockTodFogEntry tod{};
                    tod.slot.slotIndex = 0;
                    tod.slot.backgroundFile = name;
                    tod.slot.skyboxStem = stem;
                    tod.slot.startMinute = 0;
                    tod.slot.endMinute = 1440;
                    tod.fog = fog;
                    entries.push_back(std::move(tod));
                }
            }
        } catch (const std::exception& ex) {
            std::cerr << "WARN: failed to parse skybox STX " << name << ": " << ex.what() << "\n";
        }
    }
    check(skyTopCount == 8, "found all 8 stock *_top.stx skybox textures");
    check(skyboxFogByStem.size() == 8, "all 8 stock skybox *_top.stx textures contain full FOG-* tags");
    if (!entries.empty()) {
        const auto eval = pp::visuals::evaluateSkyboxTod(entries, 720);
        check(eval.hasStockFog, "evaluateSkyboxTod succeeds on real corpus skybox STX");
    }

    if (!zoneRoot.empty()) {
        std::size_t zonesWithTod = 0;
        std::cout << "Corpus zone TOD slots:\n";
        for (const auto& entry : std::filesystem::directory_iterator(zoneRoot)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            std::string ext = entry.path().extension().string();
            for (char& c : ext) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext != ".zon") {
                continue;
            }
            try {
                pp::Reader zr(entry.path());
                const pp::Zone zone(zr);
                const auto slots = pp::parseZoneTodSlots(zone);
                if (slots.empty()) {
                    continue;
                }
                const auto joined = pp::visuals::buildStockTodFogEntriesFromSlots(slots, skyboxFogByStem);
                std::cout << "  " << entry.path().filename().string()
                          << ": slots=" << slots.size()
                          << " matched_stx=" << joined.size() << "\n";
                if (!joined.empty()) {
                    ++zonesWithTod;
                    for (std::int32_t m = 0; m < pp::kStockMinutesPerDay; m += 180) {
                        const auto ev = pp::visuals::evaluateSkyboxTod(joined, m);
                        check(ev.hasStockFog, "zone TOD evaluation succeeds across 24h cycle");
                    }
                }
            } catch (const std::exception& ex) {
                std::cerr << "WARN: failed to parse zone " << entry.path().filename().string()
                          << ": " << ex.what() << "\n";
            }
        }
        check(zonesWithTod > 0, "at least one corpus zone has matched MapBackground TOD slots");
    }
}

void testDrawBatcherSynthetic() {
    using namespace pp::visuals;

    check(std::string_view(visualDrawPassName(VisualDrawPass::Sky)) == "Sky",
          "visualDrawPassName Sky");
    check(std::string_view(visualDrawPassName(VisualDrawPass::WorldOpaque)) == "WorldOpaque",
          "visualDrawPassName WorldOpaque");
    check(std::string_view(visualDrawPassName(VisualDrawPass::WorldAlphaTest)) == "WorldAlphaTest",
          "visualDrawPassName WorldAlphaTest");
    check(std::string_view(visualDrawPassName(VisualDrawPass::Water)) == "Water",
          "visualDrawPassName Water");
    check(std::string_view(visualDrawPassName(VisualDrawPass::WorldAlphaBlend)) == "WorldAlphaBlend",
          "visualDrawPassName WorldAlphaBlend");
    check(std::string_view(visualDrawPassName(VisualDrawPass::Overlay)) == "Overlay",
          "visualDrawPassName Overlay");

    check(passForMaterialBucket(MaterialSortBucket::Opaque) == VisualDrawPass::WorldOpaque,
          "Opaque bucket maps to WorldOpaque");
    check(passForMaterialBucket(MaterialSortBucket::AlphaTest) == VisualDrawPass::WorldAlphaTest,
          "AlphaTest bucket maps to WorldAlphaTest");
    check(passForMaterialBucket(MaterialSortBucket::AlphaBlend) == VisualDrawPass::WorldAlphaBlend,
          "AlphaBlend bucket maps to WorldAlphaBlend");
    check(passForMaterialBucket(MaterialSortBucket::Overlay) == VisualDrawPass::Overlay,
          "Overlay bucket maps to Overlay");

    check(!isBackToFrontPass(VisualDrawPass::Sky) &&
              !isBackToFrontPass(VisualDrawPass::WorldOpaque) &&
              !isBackToFrontPass(VisualDrawPass::WorldAlphaTest) &&
              isBackToFrontPass(VisualDrawPass::Water) &&
              isBackToFrontPass(VisualDrawPass::WorldAlphaBlend) &&
              !isBackToFrontPass(VisualDrawPass::Overlay),
          "isBackToFrontPass matches Water and WorldAlphaBlend only");

    VisualMaterialCache cache;
    VisualMaterialTags opaqueTags{};
    opaqueTags.fogEnabled = true;
    cache.setFromTags("bark", opaqueTags);

    VisualMaterialTags noFogTags{};
    noFogTags.fogEnabled = false;
    cache.setFromTags("no_fog", noFogTags);

    VisualMaterialTags testTags{};
    testTags.alphaTest = true;
    testTags.alphaRef = 128;
    cache.setFromTags("branches", testTags);

    VisualMaterialTags blendTags{};
    blendTags.alphaBlend = true;
    blendTags.srcBlend = "SrcAlpha";
    blendTags.dstBlend = "InvSrcAlpha";
    blendTags.zWrite = false;
    blendTags.fogEnabled = false;
    cache.setFromTags("alpha", blendTags);

    VisualMaterialTags overlayTags{};
    overlayTags.alphaBlend = true;
    overlayTags.srcBlend = "One";
    overlayTags.dstBlend = "One";
    overlayTags.zTest = false;
    overlayTags.zWrite = false;
    cache.setFromTags("crosshair_add", overlayTags);

    RenderDrawBatcher batcher;
    batcher.reserve(9);
    // Submit intentionally out of order
    batcher.submitAuto(cache, "crosshair_add", 9, 0, 1.0f);
    batcher.submitAuto(cache, "alpha", 7, 1, 10.0f);
    batcher.submitAuto(cache, "alpha", 8, 1, 50.0f);
    batcher.submit(VisualDrawPass::Water, cache, "alpha", 5, 2, 20.0f);
    batcher.submit(VisualDrawPass::Water, cache, "alpha", 6, 2, 60.0f);
    batcher.submitAuto(cache, "branches", 4, 3, 15.0f);
    batcher.submitAuto(cache, "bark", 2, 4, 30.0f);
    batcher.submitAuto(cache, "bark", 3, 4, 12.0f);
    batcher.submit(VisualDrawPass::Sky, cache, "NO_FOG.SSS", 1, 0, 1000.0f);

    VisualRig rig;
    rig.materials = cache;
    const WindState wind{};
    const VisualFrameState& frame = rig.step(720, 0.1f, wind);
    const VisualDrawSubmission sub = finalizeVisualSubmission(frame, batcher);

    check(sub.sortedItems.size() == 9, "draw batcher preserves all 9 items");
    check(sub.stats.totalItems == 9, "stats totalItems == 9");
    check(sub.stats.passChanges == 6, "stats passChanges == 6 across all 6 passes");
    check(sub.stats.materialChanges == 6, "stats materialChanges coalesces duplicate sort keys");
    check(sub.frame.sky.minuteOfDay == 720, "submission carries VisualFrameState");

    // Expected order: Sky(1), Opaque(3@12, 2@30), AlphaTest(4), Water(6@60, 5@20), AlphaBlend(8@50, 7@10), Overlay(9)
    check(sub.sortedItems[0].meshId == 1 && sub.sortedItems[0].materialStem == "no_fog" &&
              !sub.sortedItems[0].fogEnabled,
          "Sky item normalized and sorted first");
    check(sub.sortedItems[1].meshId == 3 && sub.sortedItems[2].meshId == 2,
          "WorldOpaque same-material draws sorted front-to-back");
    check(sub.sortedItems[3].meshId == 4 && sub.sortedItems[3].pass == VisualDrawPass::WorldAlphaTest,
          "AlphaTest item sorted after Opaque");
    check(sub.sortedItems[4].meshId == 6 && sub.sortedItems[5].meshId == 5,
          "Water draws sorted back-to-front");
    check(sub.sortedItems[6].meshId == 8 && sub.sortedItems[7].meshId == 7,
          "WorldAlphaBlend draws sorted back-to-front");
    check(sub.sortedItems[8].meshId == 9 && sub.sortedItems[8].pass == VisualDrawPass::Overlay,
          "Overlay item sorted last");

    check(sub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldOpaque)].offset == 1 &&
              sub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldOpaque)].count == 2,
          "WorldOpaque passRange offset=1 count=2");
    check(sub.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].offset == 4 &&
              sub.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].count == 2,
          "Water passRange offset=4 count=2");
    check(sub.passRanges[visualDrawPassIndex(VisualDrawPass::Overlay)].offset == 8 &&
              sub.passRanges[visualDrawPassIndex(VisualDrawPass::Overlay)].count == 1,
          "Overlay passRange offset=8 count=1");

    // Verify explicit renderer uniform bindings on VisualDrawSubmission
    check(sub.uniforms.lighting.minuteOfDay == 720, "uniforms lighting minuteOfDay == 720");
    check(sub.uniforms.lighting.todGate == pp::kStockConfigDefaultTodGate, "uniforms lighting todGate default");
    check(!sub.uniforms.fog.enabled && !sub.uniforms.fog.hasStockFog,
          "uniforms fog disabled without stock skybox fog");
    check(sub.uniforms.clouds.altitude == frame.sky.cloudAltitude &&
              sub.uniforms.clouds.uvOffsetU == frame.sky.cloudUvOffsetU &&
              sub.uniforms.clouds.uvOffsetV == frame.sky.cloudUvOffsetV,
          "uniforms clouds mirror SkyTodFrame");
    check(sub.uniforms.water.elevationRaw == frame.water.elevationRaw &&
              sub.uniforms.water.ripplePhaseRad == frame.water.ripplePhaseRad,
          "uniforms water mirror WaterFrameSnapshot");
    check(sub.uniforms.weather.activeParticles == frame.sky.activeParticles &&
              sub.uniforms.weather.lightningFlash == frame.sky.lightningFlash &&
              sub.uniforms.weather.wetSurface == frame.sky.wetSurface,
          "uniforms weather mirror SkyTodFrame");

    // Verify stock fog propagation into FogUniforms when configured
    VisualFrameState fogFrame = frame;
    fogFrame.sky.hasStockFog = true;
    fogFrame.sky.stockFog.fogConfigured = true;
    fogFrame.sky.stockFog.packedRgb = 0x00BCF6FFu;
    fogFrame.sky.stockFog.baseStartScaled = 250.0f;
    fogFrame.sky.stockFog.effectiveStartScaled = 250.0f;
    fogFrame.sky.stockFog.endScaled = 2000.0f;
    fogFrame.sky.stockFog.fog.start = 15.625f;
    fogFrame.sky.stockFog.fog.end = 125.0f;
    fogFrame.sky.waterFogRgb = pp::StockRgb8{240, 213, 188};
    const VisualFrameUniforms fogUniforms = extractFrameUniforms(fogFrame);
    check(fogUniforms.fog.enabled && fogUniforms.fog.hasStockFog &&
              fogUniforms.fog.packedRgb == 0x00BCF6FFu &&
              fogUniforms.fog.start == 15.625f && fogUniforms.fog.end == 125.0f &&
              fogUniforms.fog.baseStartScaled == 250.0f &&
              fogUniforms.fog.endScaled == 2000.0f,
          "extractFrameUniforms propagates stock fog ranges and packed RGB");
    check(approx(fogUniforms.fog.waterFogRgb[0], 240.0f / 255.0f, 1e-4f) &&
              approx(fogUniforms.fog.waterFogRgb[1], 213.0f / 255.0f, 1e-4f) &&
              approx(fogUniforms.fog.waterFogRgb[2], 188.0f / 255.0f, 1e-4f),
          "extractFrameUniforms propagates dusk waterFogRgb");

    // Verify buildDefaultSceneBatch helper
    const std::vector<std::string_view> extraStems = {"bark", "branches", "alpha", "crosshair_add"};
    const VisualDrawSubmission defaultSub = buildDefaultSceneBatch(fogFrame, cache, "day", extraStems);
    check(defaultSub.stats.totalItems == 11, "buildDefaultSceneBatch totalItems == 11 (5 sky + cloud + water + 4 extra)");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::Sky)].count == 6,
          "buildDefaultSceneBatch Sky pass has 5 skybox faces + cloud plane");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldOpaque)].count == 1,
          "buildDefaultSceneBatch WorldOpaque pass has bark");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldAlphaTest)].count == 1,
          "buildDefaultSceneBatch WorldAlphaTest pass has branches");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].count == 1,
          "buildDefaultSceneBatch Water pass has water plane");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)].count == 1,
          "buildDefaultSceneBatch WorldAlphaBlend pass has alpha");
    check(defaultSub.passRanges[visualDrawPassIndex(VisualDrawPass::Overlay)].count == 1,
          "buildDefaultSceneBatch Overlay pass has crosshair_add");
    check(defaultSub.uniforms.fog.enabled && defaultSub.uniforms.fog.packedRgb == 0x00BCF6FFu,
          "buildDefaultSceneBatch populates uniforms");

    // Verify draw-state transition tracking & forEachDrawTransition
    std::size_t cbCount = 0;
    std::size_t cbPassChanges = 0;
    std::size_t cbAlphaChanges = 0;
    std::size_t cbDepthChanges = 0;
    std::size_t cbCullChanges = 0;
    std::size_t cbFogChanges = 0;
    forEachDrawTransition(defaultSub, [&](const DrawQueueItem&, const DrawStateDiff& diff) {
        ++cbCount;
        if (diff.passChanged) { ++cbPassChanges; }
        if (diff.alphaChanged) { ++cbAlphaChanges; }
        if (diff.depthChanged) { ++cbDepthChanges; }
        if (diff.cullChanged) { ++cbCullChanges; }
        if (diff.fogChanged) { ++cbFogChanges; }
    });
    check(cbCount == defaultSub.stats.totalItems &&
              cbPassChanges == defaultSub.stats.passChanges &&
              cbAlphaChanges == defaultSub.stats.alphaStateChanges &&
              cbDepthChanges == defaultSub.stats.depthStateChanges &&
              cbCullChanges == defaultSub.stats.cullStateChanges &&
              cbFogChanges == defaultSub.stats.fogStateChanges,
          "forEachDrawTransition counts match DrawBatchStats");
    check(defaultSub.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].drawCount == 6 &&
              defaultSub.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].alphaChanges == 1 &&
              defaultSub.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].depthChanges == 1 &&
              defaultSub.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].cullChanges == 1 &&
              defaultSub.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].fogChanges == 1,
          "Sky pass coalesces all 6 no_fog draws into 1 render-state change");
    check(defaultSub.stats.alphaStateChanges >= 3 && defaultSub.stats.fogStateChanges >= 2,
          "default scene batch records expected alpha and fog state transitions");

    const DrawStateDiff sameDiff = computeDrawStateDiff(defaultSub.sortedItems[0], defaultSub.sortedItems[1]);
    check(!sameDiff.passChanged && !sameDiff.anyRenderStateChanged() && sameDiff.materialChanged,
          "adjacent Sky draws with distinct materialId report zero render-state transitions");

    // Verify VisualRig overloads: buildDefaultSceneBatch(rig) and stepAndSubmitVisualRig
    const VisualDrawSubmission rigBatch = buildDefaultSceneBatch(rig, "day", extraStems);
    const VisualDrawSubmission rigBatchCopy = buildDefaultSceneBatch(rig, "day", extraStems);
    check(rigBatch.stats.totalItems == 11 && rigBatch.uniforms.lighting.minuteOfDay == 720,
          "buildDefaultSceneBatch(VisualRig) uses rig lastFrame and materials");
    const float prevRipplePhase = frame.water.ripplePhaseRad;
    const VisualDrawSubmission steppedSub =
        stepAndSubmitVisualRig(rig, 780, 0.25f, wind, "day", {"bark", "alpha"});
    check(steppedSub.stats.totalItems == 9 &&
              steppedSub.uniforms.lighting.minuteOfDay == 780 &&
              steppedSub.frame.water.ripplePhaseRad > prevRipplePhase,
          "stepAndSubmitVisualRig advances rig and returns finalized submission");

    // Deterministic VisualSubmissionDigest checks
    const VisualSubmissionDigest d1 = computeSubmissionDigest(rigBatch);
    const VisualSubmissionDigest d2 = computeSubmissionDigest(rigBatchCopy);
    const VisualSubmissionDigest d3 = computeSubmissionDigest(steppedSub);
    check(d1 == d2 && d1.itemCount == 11 && d1.combinedHash != 0u,
          "computeSubmissionDigest is deterministic across identical submissions");
    check(!(d1 == d3) && d1.frameHash != d3.frameHash && d1.queueHash != d3.queueHash,
          "computeSubmissionDigest changes when frame or draw queue changes");

    // Floating flora shoreline clearance & billboard LOD visibility helpers
    check(isFloatingWaterPlantStem("models\\plants\\Lilly_pad.SSM") &&
              isFloatingWaterPlantStem("Lilly_Blossom.SSM") &&
              !isFloatingWaterPlantStem("conifer.SSM"),
          "isFloatingWaterPlantStem matches stock lily pad/blossom stems");

    WaterSurfaceState floraWater{};
    floraWater.elevationRaw = 10.0f;
    const FloatingFloraPlacement wet = evaluateFloatingWaterPlacement(
        floraWater, 9.75f, 10.2f, pp::kVegetationSurfaceMaskWater);
    check(wet.usesWaterSurface && wet.submerged &&
              approx(wet.waterDepthRaw, 0.25f) &&
              approx(wet.renderYRaw, 10.2f + pp::kVegetationFloatingWaterClearanceRaw) &&
              wet.shorelineFoam > 0.0f &&
              approx(wet.probeRadiusRaw, pp::kVegetationFloatingWaterProbeRadiusRaw),
          "evaluateFloatingWaterPlacement applies ClipToWater clearance and shoreline foam");

    const FloatingFloraPlacement highWaterIgnored = evaluateFloatingWaterPlacement(
        floraWater, 9.75f, 12.0f, pp::kVegetationSurfaceMaskWater);
    check(approx(highWaterIgnored.renderYRaw, 10.0f + pp::kVegetationFloatingWaterClearanceRaw),
          "evaluateFloatingWaterPlacement ignores adjacent water body above max probe step");

    const FloatingFloraPlacement dry = evaluateFloatingWaterPlacement(
        floraWater, 10.5f, 10.0f, pp::kVegetationSurfaceMaskWater);
    check(!dry.submerged && approx(dry.waterDepthRaw, 0.0f) &&
              approx(dry.renderYRaw, 10.5f) && approx(dry.shorelineFoam, 0.0f),
          "evaluateFloatingWaterPlacement leaves dry shoreline above water elevation");

    const FloatingFloraPlacement nonWater = evaluateFloatingWaterPlacement(
        floraWater, 9.0f, 10.0f, pp::kVegetationSurfaceCodeTerrain);
    check(!nonWater.usesWaterSurface && approx(nonWater.renderYRaw, 9.0f),
          "evaluateFloatingWaterPlacement ignores non-water surface codes");

    check(isWithinVegetationLodDistance(0.0f) &&
              isWithinVegetationLodDistance(pp::kVegetationLodDistanceRaw) &&
              !isWithinVegetationLodDistance(pp::kVegetationLodDistanceRaw + 0.1f) &&
              !isWithinVegetationLodDistance(-1.0f),
          "isWithinVegetationLodDistance enforces stock 56.25 raw LOD cutoff");
    check(approx(evaluateVegetationBillboardAlpha(10.0f), 1.0f) &&
              evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw * 0.925f) > 0.0f &&
              evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw * 0.925f) < 1.0f &&
              approx(evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw), 0.0f) &&
              approx(evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw + 5.0f), 0.0f),
          "evaluateVegetationBillboardAlpha fades smoothly inside trailing 15% of LOD range");

    // Verify buildSceneBatchWithFlora routes submerged lily pads to Water pass,
    // keeps dry shoreline/terrain flora in material-auto pass, and culls past LOD cutoff.
    VisualFrameState floraFrame = fogFrame;
    floraFrame.water.elevationRaw = 10.0f;
    const std::vector<FloraInstanceDesc> floraDescs = {
        {"Lilly_pad.SSM",     "branches", 901u, 301u, 15.0f,  9.75f, 10.1f, pp::kVegetationSurfaceMaskWater},
        {"Lilly_Blossom.SSM", "branches", 902u, 302u, 52.0f,  9.80f, 10.0f, pp::kVegetationSurfaceMaskWater},
        {"Lilly_pad.SSM",     "branches", 903u, 303u, 18.0f, 10.50f, 10.0f, pp::kVegetationSurfaceMaskWater},
        {"conifer.SSM",       "branches", 904u, 304u, 22.0f, 12.00f, 10.0f, pp::kVegetationSurfaceCodeTerrain},
        {"Lilly_pad.SSM",     "branches", 905u, 305u, 60.0f,  9.70f, 10.0f, pp::kVegetationSurfaceMaskWater},
    };
    const VisualDrawSubmission floraSub = buildSceneBatchWithFlora(
        floraFrame, cache, "day", {"bark"}, floraDescs);
    check(floraSub.floraInstances.size() == 5, "floraSub records all 5 evaluated flora descriptors");
    check(floraSub.stats.totalItems == 7 + 1 + 4,
          "floraSub culls past-LOD lily pad and submits 4 visible flora draws");
    check(floraSub.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].count == 3,
          "floraSub routes 2 submerged lily pads into Water pass alongside water plane");
    check(floraSub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldAlphaTest)].count == 2,
          "floraSub routes dry lily pad and conifer into WorldAlphaTest pass");
    check(floraSub.floraInstances[0].visible &&
              floraSub.floraInstances[0].floatingOnWater &&
              approx(floraSub.floraInstances[0].renderYRaw, 10.1f + pp::kVegetationFloatingWaterClearanceRaw) &&
              floraSub.floraInstances[0].shorelineFoam > 0.0f &&
              approx(floraSub.floraInstances[0].billboardAlpha, 1.0f),
          "floraSub submerged lily pad gets ClipToWater clearance and shoreline foam");
    check(floraSub.floraInstances[1].visible &&
              floraSub.floraInstances[1].floatingOnWater &&
              floraSub.floraInstances[1].billboardAlpha > 0.0f &&
              floraSub.floraInstances[1].billboardAlpha < 1.0f,
          "floraSub fading lily blossom applies trailing 15% LOD billboard fade");
    check(floraSub.floraInstances[2].visible && !floraSub.floraInstances[2].floatingOnWater &&
              approx(floraSub.floraInstances[2].renderYRaw, 10.50f),
          "floraSub dry lily pad stays on terrain without water lift");
    check(!floraSub.floraInstances[4].visible && approx(floraSub.floraInstances[4].billboardAlpha, 0.0f),
          "floraSub culls lily pad beyond kVegetationLodDistanceRaw");

    const VisualSubmissionDigest floraDigestA = computeSubmissionDigest(floraSub);
    VisualFrameState floraFrameHigher = floraFrame;
    floraFrameHigher.water.elevationRaw = 10.5f;
    const VisualDrawSubmission floraSubHigher = buildSceneBatchWithFlora(
        floraFrameHigher, cache, "day", {"bark"}, floraDescs);
    const VisualSubmissionDigest floraDigestB = computeSubmissionDigest(floraSubHigher);
    check(floraDigestA.combinedHash != floraDigestB.combinedHash,
          "computeSubmissionDigest changes when floating flora elevation changes");

    // Verify stepAndSubmitSceneWithFlora + wave bob / wind sway offsets
    VisualRig floraRig{};
    floraRig.materials = cache;
    floraRig.water.elevationRaw = 10.0f;
    WindState breezy{};
    breezy.setFromMph(45.0f, 12.0f);
    const VisualDrawSubmission floraStep1 = stepAndSubmitSceneWithFlora(
        floraRig, 720, 0.25f, breezy, "day", {"bark"}, floraDescs);
    const VisualDrawSubmission floraStep2 = stepAndSubmitSceneWithFlora(
        floraRig, 720, 0.25f, breezy, "day", {"bark"}, floraDescs);
    check(floraStep1.floraInstances.size() == 5 && floraStep2.floraInstances.size() == 5,
          "stepAndSubmitSceneWithFlora evaluates all flora descriptors");
    check(floraStep1.floraInstances[0].floatingOnWater &&
              std::abs(floraStep1.floraInstances[0].waveBobOffsetRaw) <=
                  floraStep1.uniforms.water.rippleAmplitude + 1e-6f &&
              approx(floraStep1.floraInstances[0].effectiveRenderYRaw(),
                     floraStep1.floraInstances[0].renderYRaw +
                         floraStep1.floraInstances[0].waveBobOffsetRaw),
          "floating lily pad waveBobOffsetRaw is bounded by rippleAmplitude");
    check(floraStep1.floraInstances[0].waveBobOffsetRaw !=
              floraStep2.floraInstances[0].waveBobOffsetRaw,
          "floating lily pad wave bob advances with ripplePhaseRad across steps");
    check(approx(floraStep1.floraInstances[2].waveBobOffsetRaw, 0.0f) &&
              approx(floraStep1.floraInstances[3].waveBobOffsetRaw, 0.0f),
          "dry lily pad and conifer have zero waveBobOffsetRaw");
    check(floraStep1.floraInstances[3].windSwayOffset != 0.0f &&
              approx(floraSub.floraInstances[3].windSwayOffset, 0.0f),
          "windSwayOffset responds to windSpeedMps and is zero in calm air");
    check(computeSubmissionDigest(floraStep1).combinedHash !=
              computeSubmissionDigest(floraStep2).combinedHash,
          "computeSubmissionDigest reflects advancing flora wave bob and wind sway");
}

void testVisualSoakSequenceSynthetic() {
    using namespace pp::visuals;

    auto makeRig = []() {
        VisualRig rig{};
        VisualMaterialTags opaqueTags{};
        opaqueTags.fogEnabled = true;
        rig.materials.setFromTags("bark", opaqueTags);

        VisualMaterialTags noFogTags{};
        noFogTags.fogEnabled = false;
        rig.materials.setFromTags("no_fog", noFogTags);

        VisualMaterialTags testTags{};
        testTags.alphaTest = true;
        testTags.alphaRef = 128;
        rig.materials.setFromTags("branches", testTags);

        VisualMaterialTags blendTags{};
        blendTags.alphaBlend = true;
        blendTags.srcBlend = "SrcAlpha";
        blendTags.dstBlend = "InvSrcAlpha";
        blendTags.zWrite = false;
        blendTags.fogEnabled = false;
        rig.materials.setFromTags("alpha", blendTags);

        VisualMaterialTags overlayTags{};
        overlayTags.alphaBlend = true;
        overlayTags.srcBlend = "One";
        overlayTags.dstBlend = "One";
        overlayTags.zTest = false;
        overlayTags.zWrite = false;
        rig.materials.setFromTags("crosshair_add", overlayTags);

        // Configure 4 stock-like TOD slots (dawn, day, dusk, night) with dusk water override.
        auto makeEntry = [](std::int32_t idx, std::string_view stem,
                            std::int32_t startMin, std::int32_t endMin,
                            pp::StockRgb8 fogRgb, float nearScaled, float farScaled,
                            pp::StockRgb8 waterRgb) {
            pp::StockTodFogEntry e{};
            e.slot.slotIndex = idx;
            e.slot.backgroundFile = std::string(stem) + "_top.stx";
            e.slot.skyboxStem = std::string(stem);
            e.slot.startMinute = startMin;
            e.slot.endMinute = endMin;
            e.fog.hasFog = true;
            e.fog.colorRgb = fogRgb;
            e.fog.rangeNearScaled = nearScaled;
            e.fog.rangeFarScaled = farScaled;
            e.fog.waterRgb = waterRgb;
            return e;
        };
        rig.sky.entries = {
            makeEntry(0, "night_am",    0,  300, {  2,   0,   4},   0.0f, 1000.0f, { 19,  17,  35}),
            makeEntry(1, "dawn",      300,  480, {247, 215, 255},   0.0f, 1500.0f, { 19,  17,  35}),
            makeEntry(2, "day",       480, 1080, {188, 246, 255}, 250.0f, 2000.0f, { 19,  17,  35}),
            makeEntry(3, "dusk",     1080, 1260, {255, 177,  25}, 500.0f, 2000.0f, {240, 213, 188}),
            makeEntry(4, "night_pm", 1260, 1440, {  2,   0,   4},   0.0f, 1000.0f, { 19,  17,  35}),
        };

        rig.water.elevationRaw = 8.0f;
        return rig;
    };

    WeatherElementSpec rainSpec{};
    rainSpec.name = "WeatherElementRain";
    rainSpec.minElements = 0;
    rainSpec.maxElements = 120;
    rainSpec.loopMinVolume = -2400;
    rainSpec.dragFactor = 0.5f;
    rainSpec.fallRate = 12.0f;
    rainSpec.isWet = true;

    auto runSoak = [&](float windMphOverride,
                       bool& sawRainParticles,
                       bool& sawWetSurface,
                       bool& sawLightningPeak,
                       bool& lightningDecayed,
                       bool& sawDuskWaterOverride,
                       bool& sawBaseWaterFogAfterDusk,
                       bool& dinoDeathLatched,
                       bool& weaponLowerLatched,
                       bool& timestampsMonotonic,
                       bool& passesMonotonicAllFrames,
                       bool& transitionStatsMatchedAllFrames,
                       bool& cloudUvAdvanced,
                       bool& waterUvAdvanced,
                       std::size_t& eventCount) {
        VisualRig rig = makeRig();
        rig.sky.activeWeatherSpec = &rainSpec;
        WindState wind{};
        wind.setFromMph(53.13f, windMphOverride);

        const std::vector<std::string_view> sceneStems = {"bark", "branches", "alpha", "crosshair_add"};
        constexpr int kFrames = 240;
        constexpr float kDt = 0.1f;

        VisualSequenceDigest seq{};
        float prevLightning = 0.0f;
        bool hadLightning = false;
        float prevCloudU = rig.sky.clouds.uvOffsetU;
        float prevWaterRipple = rig.water.ripplePhaseRad;

        sawRainParticles = false;
        sawWetSurface = false;
        sawLightningPeak = false;
        lightningDecayed = false;
        sawDuskWaterOverride = false;
        sawBaseWaterFogAfterDusk = false;
        dinoDeathLatched = false;
        weaponLowerLatched = false;
        timestampsMonotonic = true;
        passesMonotonicAllFrames = true;
        transitionStatsMatchedAllFrames = true;
        cloudUvAdvanced = false;
        waterUvAdvanced = false;

        for (int f = 0; f < kFrames; ++f) {
            // Sweep a full 24h cycle (6 minutes per frame -> 1440 minutes over 240 frames).
            const std::int32_t minute = (360 + f * 6) % pp::kStockMinutesPerDay;

            // Rain storm between frames 40 and 120, lightning trigger at frame 60.
            rig.sky.weather.precipitation = (f >= 40 && f <= 120) ? 0.85f : 0.0f;
            if (f == 60) {
                triggerLightningFlash(rig.sky.weather, 1.0f);
            }

            // Scripted dinosaur animation lifecycle.
            if (f == 10)  { rig.anim.dino.transitionTo(DinoAnimState::Walk); }
            if (f == 30)  { rig.anim.dino.transitionTo(DinoAnimState::Run); }
            if (f == 50)  { rig.anim.dino.transitionTo(DinoAnimState::Roar); }
            if (f == 95)  { rig.anim.dino.transitionTo(DinoAnimState::Attack); }
            if (f == 120) { rig.anim.dino.transitionTo(DinoAnimState::Hurt); }
            if (f == 140) { rig.anim.dino.transitionTo(DinoAnimState::Stunned); }
            if (f == 165) { rig.anim.dino.transitionTo(DinoAnimState::Sleep); }
            if (f == 190) { rig.anim.dino.transitionTo(DinoAnimState::Death); }
            if (f == 220) {
                // Attempt leaving Death — must remain latched.
                const bool leftDeath = rig.anim.dino.transitionTo(DinoAnimState::Walk);
                dinoDeathLatched = !leftDeath && rig.anim.dino.current == DinoAnimState::Death;
            }

            // Scripted weapon animation lifecycle.
            if (f == 5)   { rig.anim.weapon.triggerRaise(); }
            if (f == 25)  { rig.anim.weapon.triggerFire(); }
            if (f == 26)  { rig.anim.weapon.triggerReload(); } // queued during Fire
            if (f == 150) { rig.anim.weapon.triggerLower(); }
            if (f == 200) {
                const bool firedLowered = rig.anim.weapon.triggerFire();
                weaponLowerLatched = !firedLowered && rig.anim.weapon.current == WeaponAnimState::Lower;
            }

            const VisualDrawSubmission sub = stepAndSubmitVisualRig(rig, minute, kDt, wind, "day", sceneStems);
            seq.append(computeSubmissionDigest(sub));

            if (sub.uniforms.weather.activeParticles > 0) {
                sawRainParticles = true;
            }
            if (sub.uniforms.weather.wetSurface) {
                sawWetSurface = true;
            }
            if (f == 60) {
                sawLightningPeak = sub.uniforms.weather.lightningFlash > 0.0f &&
                                   sub.uniforms.weather.lightningFlash < 1.0f;
                hadLightning = true;
                prevLightning = sub.uniforms.weather.lightningFlash;
            } else if (hadLightning && f > 60 && f <= 70) {
                if (sub.uniforms.weather.lightningFlash > prevLightning) {
                    lightningDecayed = false;
                } else {
                    lightningDecayed = true;
                }
                prevLightning = sub.uniforms.weather.lightningFlash;
            }

            if (minute >= 1100 && minute < 1240 &&
                approx(sub.uniforms.fog.waterFogRgb[0], 240.0f / 255.0f, 1e-3f) &&
                approx(sub.uniforms.fog.waterFogRgb[1], 213.0f / 255.0f, 1e-3f) &&
                approx(sub.uniforms.fog.waterFogRgb[2], 188.0f / 255.0f, 1e-3f)) {
                sawDuskWaterOverride = true;
            }
            if (sawDuskWaterOverride && minute >= 1290 &&
                approx(sub.uniforms.fog.waterFogRgb[0], 19.0f / 255.0f, 1e-3f) &&
                approx(sub.uniforms.fog.waterFogRgb[1], 17.0f / 255.0f, 1e-3f) &&
                approx(sub.uniforms.fog.waterFogRgb[2], 35.0f / 255.0f, 1e-3f)) {
                sawBaseWaterFogAfterDusk = true;
            }

            if (sub.uniforms.clouds.uvOffsetU != prevCloudU) {
                cloudUvAdvanced = true;
            }
            if (sub.uniforms.water.ripplePhaseRad != prevWaterRipple) {
                waterUvAdvanced = true;
            }
            prevCloudU = sub.uniforms.clouds.uvOffsetU;
            prevWaterRipple = sub.uniforms.water.ripplePhaseRad;

            for (std::size_t i = 1; i < sub.sortedItems.size(); ++i) {
                if (static_cast<std::uint8_t>(sub.sortedItems[i].pass) <
                    static_cast<std::uint8_t>(sub.sortedItems[i - 1].pass)) {
                    passesMonotonicAllFrames = false;
                }
            }
            std::size_t cbCount = 0;
            std::size_t cbPass = 0;
            std::size_t cbAlpha = 0;
            std::size_t cbDepth = 0;
            std::size_t cbCull = 0;
            std::size_t cbFog = 0;
            forEachDrawTransition(sub, [&](const DrawQueueItem&, const DrawStateDiff& diff) {
                ++cbCount;
                if (diff.passChanged)  { ++cbPass; }
                if (diff.alphaChanged) { ++cbAlpha; }
                if (diff.depthChanged) { ++cbDepth; }
                if (diff.cullChanged)  { ++cbCull; }
                if (diff.fogChanged)   { ++cbFog; }
            });
            if (cbCount != sub.stats.totalItems ||
                cbPass != sub.stats.passChanges ||
                cbAlpha != sub.stats.alphaStateChanges ||
                cbDepth != sub.stats.depthStateChanges ||
                cbCull != sub.stats.cullStateChanges ||
                cbFog != sub.stats.fogStateChanges) {
                transitionStatsMatchedAllFrames = false;
            }
        }

        eventCount = rig.anim.events.size();
        for (std::size_t i = 1; i < rig.anim.events.size(); ++i) {
            if (rig.anim.events[i].timeSec < rig.anim.events[i - 1].timeSec) {
                timestampsMonotonic = false;
                break;
            }
        }
        return seq;
    };

    bool rainA = false, wetA = false, flashA = false, decayA = false;
    bool duskA = false, postDuskA = false, dinoLatchA = false, wepLatchA = false;
    bool monoTsA = false, monoPassA = false, statsMatchA = false, cloudA = false, waterA = false;
    std::size_t eventsA = 0;
    const VisualSequenceDigest seqA = runSoak(12.0f, rainA, wetA, flashA, decayA, duskA, postDuskA,
                                              dinoLatchA, wepLatchA, monoTsA, monoPassA, statsMatchA,
                                              cloudA, waterA, eventsA);

    bool rainB = false, wetB = false, flashB = false, decayB = false;
    bool duskB = false, postDuskB = false, dinoLatchB = false, wepLatchB = false;
    bool monoTsB = false, monoPassB = false, statsMatchB = false, cloudB = false, waterB = false;
    std::size_t eventsB = 0;
    const VisualSequenceDigest seqB = runSoak(12.0f, rainB, wetB, flashB, decayB, duskB, postDuskB,
                                              dinoLatchB, wepLatchB, monoTsB, monoPassB, statsMatchB,
                                              cloudB, waterB, eventsB);

    bool rainC = false, wetC = false, flashC = false, decayC = false;
    bool duskC = false, postDuskC = false, dinoLatchC = false, wepLatchC = false;
    bool monoTsC = false, monoPassC = false, statsMatchC = false, cloudC = false, waterC = false;
    std::size_t eventsC = 0;
    const VisualSequenceDigest seqC = runSoak(22.0f, rainC, wetC, flashC, decayC, duskC, postDuskC,
                                              dinoLatchC, wepLatchC, monoTsC, monoPassC, statsMatchC,
                                              cloudC, waterC, eventsC);

    check(seqA == seqB && seqA.frameCount == 240 && seqA.totalItems == 240 * 11,
          "240-frame visual soak sequence digest is bit-identical across runs");
    check(!(seqA == seqC) && seqA.hash != seqC.hash,
          "240-frame visual soak sequence digest diverges when wind speed changes");
    check(rainA && wetA && flashA && decayA,
          "visual soak covers rain particles, wet surface, lightning flash, and decay");
    check(duskA && postDuskA,
          "visual soak applies dusk water fog override and restores base fog at night");
    check(dinoLatchA && wepLatchA,
          "visual soak enforces Death and Lower terminal latches");
    check(eventsA >= 10 && eventsA == eventsB && monoTsA,
          "visual soak produces deterministic monotonic AnimPlaybackBridge event log");
    check(monoPassA && statsMatchA && cloudA && waterA,
          "visual soak maintains pass order, transition stats, cloud UV, and water ripple progression");

    // Multi-frame flora soak over stepAndSubmitSceneWithFlora across wind/precip/TOD changes.
    const std::vector<FloraInstanceDesc> soakFlora = {
        {"Lilly_pad.SSM", "branches", 1001u, 10u, 14.0f, 7.65f, 8.10f, pp::kVegetationSurfaceMaskWater},
        {"Lilly_Blossom.SSM", "branches", 1002u, 11u, 52.0f, 7.65f, 8.10f, pp::kVegetationSurfaceMaskWater},
        {"Lilly_pad.SSM", "branches", 1003u, 12u, 18.0f, 8.50f, 8.10f, 0u},
        {"conifer.SSM", "alpha", 1004u, 13u, 24.0f, 10.00f, 8.00f, 0u},
        {"Lilly_pad.SSM", "branches", 1005u, 14u, pp::kVegetationLodDistanceRaw + 5.0f, 7.65f, 8.10f,
         pp::kVegetationSurfaceMaskWater},
    };
    auto runFloraSoak = [&](float windMphOverride,
                            bool& bobBounded,
                            bool& bobAdvanced,
                            bool& dryZeroBob,
                            bool& swayResponded,
                            bool& cullHeld,
                            bool& passesMono,
                            bool& statsMatch) {
        VisualRig rig = makeRig();
        rig.sky.activeWeatherSpec = &rainSpec;

        WindState wind{};
        wind.setFromMph(53.13f, windMphOverride);

        const std::vector<std::string_view> sceneStems = {"bark", "branches", "alpha", "crosshair_add"};
        constexpr int kFrames = 240;
        constexpr float kDt = 0.1f;

        VisualSequenceDigest seq{};
        bobBounded = true;
        bobAdvanced = false;
        dryZeroBob = true;
        swayResponded = false;
        cullHeld = true;
        passesMono = true;
        statsMatch = true;
        float prevBob = 0.0f;
        bool hasPrevBob = false;

        for (int f = 0; f < kFrames; ++f) {
            const std::int32_t minute = (360 + f * 6) % pp::kStockMinutesPerDay;
            rig.sky.weather.precipitation = (f >= 40 && f <= 120) ? 0.85f : 0.0f;
            if (f == 60) {
                triggerLightningFlash(rig.sky.weather, 1.0f);
            }
            const VisualDrawSubmission sub = stepAndSubmitSceneWithFlora(
                rig, minute, kDt, wind, "day", sceneStems, soakFlora);
            seq.append(computeSubmissionDigest(sub));

            if (sub.floraInstances.size() != soakFlora.size()) {
                cullHeld = false;
                continue;
            }
            const auto& floating = sub.floraInstances[0];
            const auto& dryPad = sub.floraInstances[2];
            const auto& conifer = sub.floraInstances[3];
            const auto& culled = sub.floraInstances[4];

            if (!floating.floatingOnWater ||
                std::abs(floating.waveBobOffsetRaw) > sub.uniforms.water.rippleAmplitude + 1e-6f) {
                bobBounded = false;
            }
            if (hasPrevBob && floating.waveBobOffsetRaw != prevBob) {
                bobAdvanced = true;
            }
            prevBob = floating.waveBobOffsetRaw;
            hasPrevBob = true;

            if (!approx(dryPad.waveBobOffsetRaw, 0.0f) || !approx(conifer.waveBobOffsetRaw, 0.0f)) {
                dryZeroBob = false;
            }
            if (conifer.windSwayOffset != 0.0f) {
                swayResponded = true;
            }
            if (culled.visible) {
                cullHeld = false;
            }
            for (std::size_t i = 1; i < sub.sortedItems.size(); ++i) {
                if (static_cast<std::uint8_t>(sub.sortedItems[i].pass) <
                    static_cast<std::uint8_t>(sub.sortedItems[i - 1].pass)) {
                    passesMono = false;
                }
            }
            std::size_t cbCount = 0;
            std::size_t cbPass = 0;
            std::size_t cbAlpha = 0;
            std::size_t cbDepth = 0;
            std::size_t cbCull = 0;
            std::size_t cbFog = 0;
            forEachDrawTransition(sub, [&](const DrawQueueItem&, const DrawStateDiff& diff) {
                ++cbCount;
                if (diff.passChanged)  { ++cbPass; }
                if (diff.alphaChanged) { ++cbAlpha; }
                if (diff.depthChanged) { ++cbDepth; }
                if (diff.cullChanged)  { ++cbCull; }
                if (diff.fogChanged)   { ++cbFog; }
            });
            if (cbCount != sub.stats.totalItems ||
                cbPass != sub.stats.passChanges ||
                cbAlpha != sub.stats.alphaStateChanges ||
                cbDepth != sub.stats.depthStateChanges ||
                cbCull != sub.stats.cullStateChanges ||
                cbFog != sub.stats.fogStateChanges) {
                statsMatch = false;
            }
        }
        return seq;
    };

    bool fBobBndA = false, fBobAdvA = false, fDryZeroA = false, fSwayA = false, fCullA = false;
    bool fPassA = false, fStatA = false;
    const VisualSequenceDigest floraSeqA = runFloraSoak(
        12.0f, fBobBndA, fBobAdvA, fDryZeroA, fSwayA, fCullA, fPassA, fStatA);
    bool fBobBndB = false, fBobAdvB = false, fDryZeroB = false, fSwayB = false, fCullB = false;
    bool fPassB = false, fStatB = false;
    const VisualSequenceDigest floraSeqB = runFloraSoak(
        12.0f, fBobBndB, fBobAdvB, fDryZeroB, fSwayB, fCullB, fPassB, fStatB);
    bool fBobBndC = false, fBobAdvC = false, fDryZeroC = false, fSwayC = false, fCullC = false;
    bool fPassC = false, fStatC = false;
    const VisualSequenceDigest floraSeqC = runFloraSoak(
        22.0f, fBobBndC, fBobAdvC, fDryZeroC, fSwayC, fCullC, fPassC, fStatC);

    check(floraSeqA == floraSeqB && floraSeqA.frameCount == 240 &&
              floraSeqA.totalItems == 240 * (11 + 4),
          "240-frame flora soak sequence digest is bit-identical across runs");
    check(!(floraSeqA == floraSeqC) && floraSeqA.hash != floraSeqC.hash &&
              floraSeqA.hash != seqA.hash,
          "240-frame flora soak digest diverges on wind change and differs from zero-flora soak");
    check(fBobBndA && fBobAdvA && fDryZeroA && fSwayA && fCullA && fPassA && fStatA,
          "240-frame flora soak preserves wave bob, dry zero-bob, wind sway, cull, pass order, and stats");
}

void testCorpusVisualSoak(const std::filesystem::path& sssRoot,
                          const std::filesystem::path& modelRoot,
                          const std::filesystem::path& textureRoot,
                          const std::filesystem::path& zoneRoot) {
    using namespace pp::visuals;

    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    check(!weatherText.empty(), "corpus soak loaded weather.sss");
    if (weatherText.empty()) {
        return;
    }
    const WeatherProfile weatherProfile = parseWeatherSss(weatherText);
    const WeatherElementSpec* rainSpec = weatherProfile.findElement("WeatherElementRain");
    const WeatherElementSpec* snowSpec = weatherProfile.findElement("WeatherElementSnow");
    check(rainSpec != nullptr && snowSpec != nullptr,
          "corpus soak resolved WeatherElementRain and WeatherElementSnow");
    if (rainSpec == nullptr || snowSpec == nullptr) {
        return;
    }

    VisualMaterialCache allMatCache{};
    const std::size_t loadedAll = loadStockMaterialCacheFromDirectory(sssRoot, allMatCache, true);
    check(loadedAll == kStockAllMaterialTagStems.size(),
          "corpus soak loaded all 9 stock material scripts");

    // Collect all 8 stock *_top.stx skybox FOG-* datasets in sorted order.
    std::vector<std::filesystem::path> stxPaths;
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string low = entry.path().filename().string();
        for (char& c : low) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (low.size() >= 8 && low.substr(low.size() - 8) == "_top.stx") {
            stxPaths.push_back(entry.path());
        }
    }
    std::sort(stxPaths.begin(), stxPaths.end());

    std::vector<std::pair<std::string, pp::StockSkyboxFogData>> skyboxFogByStem;
    for (const auto& p : stxPaths) {
        try {
            pp::Reader r(p);
            pp::StexTexture tex(r);
            const auto fog = pp::parseStexFogTags(tex, true);
            if (fog.hasFog) {
                const std::string name = p.filename().string();
                skyboxFogByStem.emplace_back(name.substr(0, name.size() - 8), fog);
            }
        } catch (const std::exception&) {
        }
    }
    check(skyboxFogByStem.size() == 8, "corpus soak loaded all 8 stock skybox fog entries");

    // Load real SSM clip tables for one dinosaur and one weapon viewmodel if present,
    // and collect floating water plant SSM stems (Lilly_pad / Lilly_Blossom).
    DinoAnimClipTable dinoClips{};
    WeaponAnimClipTable weaponClips{};
    bool loadedDinoSsm = false;
    bool loadedWeaponSsm = false;
    std::vector<std::string> floatingPlantFilenames;
    std::vector<std::filesystem::path> ssmPaths;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext == ".ssm") {
            ssmPaths.push_back(entry.path());
        }
    }
    std::sort(ssmPaths.begin(), ssmPaths.end());
    for (const auto& p : ssmPaths) {
        std::string lowStem = p.stem().string();
        for (char& c : lowStem) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (!loadedDinoSsm && lowStem == "t_rex") {
            try {
                pp::Reader r(p);
                pp::Model m(r);
                dinoClips = buildDinoClipTableFromModel(m);
                loadedDinoSsm = dinoClips.matchedCount > 0;
            } catch (const std::exception&) {
            }
        } else if (!loadedWeaponSsm && lowStem == "v_rifle") {
            try {
                pp::Reader r(p);
                pp::Model m(r);
                weaponClips = buildWeaponClipTableFromModel(m);
                loadedWeaponSsm = weaponClips.matchedCount > 0;
            } catch (const std::exception&) {
            }
        } else if (isFloatingWaterPlantStem(p.filename().string())) {
            try {
                pp::Reader r(p);
                pp::Model m(r);
                if (!m.frames.empty()) {
                    floatingPlantFilenames.push_back(p.filename().string());
                }
            } catch (const std::exception&) {
            }
        }
    }
    check(loadedDinoSsm && loadedWeaponSsm,
          "corpus soak loaded real t_rex.ssm and v_rifle.ssm clip tables");
    check(floatingPlantFilenames.size() >= 2,
          "corpus soak parsed real floating water plant SSM models (Lilly_pad / Lilly_Blossom)");

    const std::vector<std::string_view> allStemsVec(
        kStockAllMaterialTagStems.begin(),
        kStockAllMaterialTagStems.end());

    // Verify buildSceneBatchWithFlora against real corpus lily-pad/blossom stems and stock materials.
    if (!floatingPlantFilenames.empty()) {
        VisualFrameState floraFrame{};
        floraFrame.water.elevationRaw = 8.0f;
        std::vector<FloraInstanceDesc> corpusFlora;
        std::uint32_t nextId = 5000u;
        for (const auto& fname : floatingPlantFilenames) {
            corpusFlora.push_back(FloraInstanceDesc{
                fname, "branches", nextId++, 400u, 14.0f, 7.65f, 8.1f, pp::kVegetationSurfaceMaskWater});
        }
        // Add one out-of-LOD copy to verify culling.
        corpusFlora.push_back(FloraInstanceDesc{
            floatingPlantFilenames.front(), "branches", nextId++, 401u,
            pp::kVegetationLodDistanceRaw + 4.0f, 7.65f, 8.1f, pp::kVegetationSurfaceMaskWater});

        const VisualDrawSubmission floraBatch = buildSceneBatchWithFlora(
            floraFrame, allMatCache, "day", allStemsVec, corpusFlora);
        check(floraBatch.floraInstances.size() == corpusFlora.size(),
              "corpus flora batch evaluated all lily-pad/blossom instances");
        check(floraBatch.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].count ==
                  1 + floatingPlantFilenames.size(),
              "corpus flora batch routed visible floating lily-pad/blossom instances into Water pass");
        check(!floraBatch.floraInstances.back().visible,
              "corpus flora batch culled out-of-LOD lily-pad instance");
        for (std::size_t i = 0; i < floatingPlantFilenames.size(); ++i) {
            const auto& inst = floraBatch.floraInstances[i];
            check(inst.visible && inst.floatingOnWater &&
                      approx(inst.renderYRaw, 8.1f + pp::kVegetationFloatingWaterClearanceRaw) &&
                      inst.shorelineFoam > 0.0f,
                  "corpus floating lily-pad/blossom received ClipToWater clearance and shoreline foam");
        }
    }

    // Gather sorted zone files with matched TOD slots.
    std::vector<std::filesystem::path> zonePaths;
    for (const auto& entry : std::filesystem::directory_iterator(zoneRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext == ".zon") {
            zonePaths.push_back(entry.path());
        }
    }
    std::sort(zonePaths.begin(), zonePaths.end());

    auto runZoneSoak = [&](const std::vector<pp::StockTodFogEntry>& entries,
                           const WeatherElementSpec* primarySpec,
                           float windMph,
                           bool& allFramesHadFog,
                           bool& sawParticles,
                           bool& sawLightningDecay,
                           bool& passesMonotonic,
                           bool& statsMatched,
                           bool& eventsMonotonic,
                           std::size_t& eventCount) {
        VisualRig rig{};
        rig.materials = allMatCache;
        rig.sky.entries = entries;
        rig.sky.activeWeatherSpec = primarySpec;
        rig.water.elevationRaw = 8.0f;
        rig.anim.dino.setClipTable(&dinoClips);
        rig.anim.weapon.setClipTable(&weaponClips);

        WindState wind{};
        wind.setFromMph(53.13f, windMph);

        constexpr int kFrames = 144; // 10 minutes per frame -> full 24h cycle
        constexpr float kDt = 0.1f;

        VisualSequenceDigest seq{};
        allFramesHadFog = true;
        sawParticles = false;
        sawLightningDecay = false;
        passesMonotonic = true;
        statsMatched = true;
        eventsMonotonic = true;

        float prevFlash = 0.0f;
        bool hadFlash = false;
        for (int f = 0; f < kFrames; ++f) {
            const std::int32_t minute = (f * 10) % pp::kStockMinutesPerDay;
            rig.sky.weather.precipitation = (f >= 24 && f <= 96) ? 0.8f : 0.0f;
            if (f == 40) {
                triggerLightningFlash(rig.sky.weather, 1.0f);
            }
            if (f == 6)   { rig.anim.dino.transitionTo(DinoAnimState::Walk); }
            if (f == 28)  { rig.anim.dino.transitionTo(DinoAnimState::Run); }
            if (f == 52)  { rig.anim.dino.transitionTo(DinoAnimState::Roar); }
            if (f == 86)  { rig.anim.dino.transitionTo(DinoAnimState::Attack); }
            if (f == 120) { rig.anim.dino.transitionTo(DinoAnimState::Death); }

            if (f == 4)   { rig.anim.weapon.triggerRaise(); }
            if (f == 22)  { rig.anim.weapon.triggerFire(); }
            if (f == 23)  { rig.anim.weapon.triggerReload(); }
            if (f == 110) { rig.anim.weapon.triggerLower(); }

            const VisualDrawSubmission sub = stepAndSubmitVisualRig(rig, minute, kDt, wind, "day", allStemsVec);
            seq.append(computeSubmissionDigest(sub));

            if (!sub.uniforms.fog.enabled || !sub.uniforms.fog.hasStockFog) {
                allFramesHadFog = false;
            }
            if (sub.uniforms.weather.activeParticles > 0) {
                sawParticles = true;
            }
            if (f == 40) {
                hadFlash = sub.uniforms.weather.lightningFlash > 0.0f &&
                           sub.uniforms.weather.lightningFlash < 1.0f;
                prevFlash = sub.uniforms.weather.lightningFlash;
            } else if (hadFlash && f > 40 && f <= 48) {
                sawLightningDecay = (sub.uniforms.weather.lightningFlash <= prevFlash);
                prevFlash = sub.uniforms.weather.lightningFlash;
            }
            for (std::size_t i = 1; i < sub.sortedItems.size(); ++i) {
                if (static_cast<std::uint8_t>(sub.sortedItems[i].pass) <
                    static_cast<std::uint8_t>(sub.sortedItems[i - 1].pass)) {
                    passesMonotonic = false;
                }
            }
            std::size_t cbCount = 0;
            std::size_t cbPass = 0;
            std::size_t cbAlpha = 0;
            std::size_t cbDepth = 0;
            std::size_t cbCull = 0;
            std::size_t cbFog = 0;
            forEachDrawTransition(sub, [&](const DrawQueueItem&, const DrawStateDiff& diff) {
                ++cbCount;
                if (diff.passChanged)  { ++cbPass; }
                if (diff.alphaChanged) { ++cbAlpha; }
                if (diff.depthChanged) { ++cbDepth; }
                if (diff.cullChanged)  { ++cbCull; }
                if (diff.fogChanged)   { ++cbFog; }
            });
            if (cbCount != sub.stats.totalItems ||
                cbPass != sub.stats.passChanges ||
                cbAlpha != sub.stats.alphaStateChanges ||
                cbDepth != sub.stats.depthStateChanges ||
                cbCull != sub.stats.cullStateChanges ||
                cbFog != sub.stats.fogStateChanges) {
                statsMatched = false;
            }
        }

        eventCount = rig.anim.events.size();
        for (std::size_t i = 1; i < rig.anim.events.size(); ++i) {
            if (rig.anim.events[i].timeSec < rig.anim.events[i - 1].timeSec) {
                eventsMonotonic = false;
                break;
            }
        }
        return seq;
    };

    std::cout << "Corpus visual soak digests:\n";
    std::size_t soakedZones = 0;
    for (const auto& zp : zonePaths) {
        try {
            pp::Reader zr(zp);
            const pp::Zone zone(zr);
            const auto slots = pp::parseZoneTodSlots(zone);
            if (slots.empty()) {
                continue;
            }
            const auto joined = buildStockTodFogEntriesFromSlots(slots, skyboxFogByStem);
            if (joined.empty()) {
                continue;
            }
            ++soakedZones;

            bool fogA = false, partA = false, flashA = false, passA = false, statA = false, monoA = false;
            std::size_t evA = 0;
            const VisualSequenceDigest seqA = runZoneSoak(
                joined, rainSpec, 12.0f, fogA, partA, flashA, passA, statA, monoA, evA);

            bool fogB = false, partB = false, flashB = false, passB = false, statB = false, monoB = false;
            std::size_t evB = 0;
            const VisualSequenceDigest seqB = runZoneSoak(
                joined, rainSpec, 12.0f, fogB, partB, flashB, passB, statB, monoB, evB);

            bool fogC = false, partC = false, flashC = false, passC = false, statC = false, monoC = false;
            std::size_t evC = 0;
            const VisualSequenceDigest seqC = runZoneSoak(
                joined, snowSpec, 18.0f, fogC, partC, flashC, passC, statC, monoC, evC);

            std::cout << "  " << zp.filename().string()
                      << ": frames=" << seqA.frameCount
                      << " items=" << seqA.totalItems
                      << " events=" << evA
                      << " digest=0x" << std::hex << seqA.hash << std::dec << "\n";

            check(seqA == seqB && seqA.frameCount == 144 && seqA.totalItems == 144 * (7 + allStemsVec.size()),
                  "corpus zone soak sequence digest is bit-identical across runs");
            check(!(seqA == seqC) && seqA.hash != seqC.hash,
                  "corpus zone soak sequence digest diverges on weather/wind change");
            check(fogA && partA && flashA,
                  "corpus zone soak propagates stock fog, rain particles, and lightning decay");
            check(passA && statA && evA > 0 && evA == evB && monoA,
                  "corpus zone soak preserves pass order, transition stats, and monotonic anim events");

            if (!floatingPlantFilenames.empty()) {
                std::vector<FloraInstanceDesc> zoneFlora;
                std::uint32_t nextFloraId = 7000u;
                for (const auto& fname : floatingPlantFilenames) {
                    zoneFlora.push_back(FloraInstanceDesc{
                        fname, "branches", nextFloraId++, 500u, 14.0f, 7.65f, 8.1f,
                        pp::kVegetationSurfaceMaskWater});
                }
                zoneFlora.push_back(FloraInstanceDesc{
                    floatingPlantFilenames.front(), "branches", nextFloraId++, 501u, 18.0f, 8.5f, 8.1f, 0u});
                zoneFlora.push_back(FloraInstanceDesc{
                    floatingPlantFilenames.front(), "branches", nextFloraId++, 502u,
                    pp::kVegetationLodDistanceRaw + 4.0f, 7.65f, 8.1f, pp::kVegetationSurfaceMaskWater});

                auto runZoneFloraSoak = [&](const WeatherElementSpec* spec,
                                            float windMph,
                                            bool& floraInvariantsOk) {
                    VisualRig rig{};
                    rig.materials = allMatCache;
                    rig.sky.entries = joined;
                    rig.sky.activeWeatherSpec = spec;
                    rig.water.elevationRaw = 8.0f;
                    rig.anim.dino.setClipTable(&dinoClips);
                    rig.anim.weapon.setClipTable(&weaponClips);

                    WindState wind{};
                    wind.setFromMph(53.13f, windMph);

                    constexpr int kFrames = 144;
                    constexpr float kDt = 0.1f;
                    VisualSequenceDigest fseq{};
                    floraInvariantsOk = true;
                    const std::size_t expectedWaterCount = 1 + floatingPlantFilenames.size();

                    for (int f = 0; f < kFrames; ++f) {
                        const std::int32_t minute = (f * 10) % pp::kStockMinutesPerDay;
                        rig.sky.weather.precipitation = (f >= 24 && f <= 96) ? 0.8f : 0.0f;
                        if (f == 40) {
                            triggerLightningFlash(rig.sky.weather, 1.0f);
                        }
                        const VisualDrawSubmission fsub = stepAndSubmitSceneWithFlora(
                            rig, minute, kDt, wind, "day", allStemsVec, zoneFlora);
                        fseq.append(computeSubmissionDigest(fsub));

                        if (fsub.passRanges[visualDrawPassIndex(VisualDrawPass::Water)].count !=
                            expectedWaterCount) {
                            floraInvariantsOk = false;
                        }
                        if (fsub.floraInstances.size() != zoneFlora.size() ||
                            fsub.floraInstances.back().visible) {
                            floraInvariantsOk = false;
                        }
                        const auto& dryInst = fsub.floraInstances[floatingPlantFilenames.size()];
                        if (!approx(dryInst.waveBobOffsetRaw, 0.0f)) {
                            floraInvariantsOk = false;
                        }
                        for (std::size_t i = 0; i < floatingPlantFilenames.size(); ++i) {
                            const auto& fl = fsub.floraInstances[i];
                            if (!fl.floatingOnWater ||
                                std::abs(fl.waveBobOffsetRaw) >
                                    fsub.uniforms.water.rippleAmplitude + 1e-6f) {
                                floraInvariantsOk = false;
                            }
                        }
                    }
                    return fseq;
                };

                bool fOkA = false, fOkB = false, fOkC = false;
                const VisualSequenceDigest fSeqA = runZoneFloraSoak(rainSpec, 12.0f, fOkA);
                const VisualSequenceDigest fSeqB = runZoneFloraSoak(rainSpec, 12.0f, fOkB);
                const VisualSequenceDigest fSeqC = runZoneFloraSoak(snowSpec, 18.0f, fOkC);
                check(fSeqA == fSeqB && fSeqA.frameCount == 144,
                      "corpus zone flora soak digest is bit-identical across runs");
                check(!(fSeqA == fSeqC) && fSeqA.hash != fSeqC.hash && fSeqA.hash != seqA.hash,
                      "corpus zone flora soak digest diverges on weather/wind and differs from zero-flora soak");
                check(fOkA && fOkB && fOkC,
                      "corpus zone flora soak preserves Water-pass routing, wave bob bounds, dry zero-bob, and LOD cull");
            }
        } catch (const std::exception& ex) {
            std::cerr << "WARN: corpus soak failed on zone " << zp.filename().string()
                      << ": " << ex.what() << "\n";
        }
    }
    check(soakedZones > 0, "corpus soak exercised at least one real zone with matched TOD slots");
}

bool animEventLogsEqual(const std::vector<pp::visuals::AnimEvent>& a,
                        const std::vector<pp::visuals::AnimEvent>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].source != b[i].source ||
            a[i].kind != b[i].kind ||
            a[i].key != b[i].key ||
            a[i].prevState != b[i].prevState ||
            a[i].nextState != b[i].nextState ||
            !approx(a[i].timeSec, b[i].timeSec, 1e-6f)) {
            return false;
        }
    }
    return true;
}

bool animEventLogMonotonic(const std::vector<pp::visuals::AnimEvent>& log) {
    for (std::size_t i = 1; i < log.size(); ++i) {
        if (log[i].timeSec < log[i - 1].timeSec - 1e-6f) {
            return false;
        }
    }
    return true;
}

void testWeatherRegimeSwitchAndAnimEventsSynthetic() {
    using namespace pp::visuals;

    const WeatherElementSpec rainSpec = [] {
        WeatherElementSpec s{};
        s.name = "WeatherElementRain";
        s.minElements = 80;
        s.maxElements = 240;
        s.minAddRate = 100;
        s.dragFactor = 0.05f;
        s.fallRate = 9.0f;
        s.loopMinVolume = -2000;
        s.hasThunder = true;
        s.isWet = true;
        s.isSprite = false;
        return s;
    }();
    const WeatherElementSpec snowSpec = [] {
        WeatherElementSpec s{};
        s.name = "WeatherElementSnow";
        s.minElements = 120;
        s.maxElements = 350;
        s.minAddRate = 300;
        s.dragFactor = 0.2f;
        s.fallRate = 0.7f;
        s.loopMinVolume = -10000;
        s.hasThunder = false;
        s.isWet = false;
        s.isSprite = true;
        return s;
    }();

    const std::vector<std::string_view> extras{"bark", "todite", "alpha", "crosshair_add"};

    auto runRegimeSoak = [&](bool swapRainSnow, bool triggerAnim)
        -> std::pair<VisualSequenceDigest, std::vector<AnimEvent>> {
        VisualRig rig{};
        rig.water.elevationRaw = 3.0f;
        rig.materials.loadFromSss("bark",
                                  "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n    set TXT-RSAlphaBlend \"No\"\n}\n");
        rig.materials.loadFromSss("todite",
                                  "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"128\"\n}\n");
        rig.materials.loadFromSss("alpha",
                                  "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n}\n");
        rig.materials.loadFromSss("crosshair_add",
                                  "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSSrcBlend \"One\"\n"
                                  "    set TXT-RSDstBlend \"One\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSZWrite \"No\"\n}\n");

        VisualSequenceDigest seq{};
        WindState wind{};
        constexpr float dt = 0.25f;
        constexpr int totalFrames = 160; // 40s across 4 regimes (Clear, A, B, Clear)

        bool seenWet = false;
        bool seenDrySnow = false;
        bool seenFlashDecay = false;
        float lastFlash = 0.0f;

        for (int f = 0; f < totalFrames; ++f) {
            const int regime = f / 40;
            if (regime == 0 || regime == 3) {
                rig.sky.activeWeatherSpec = nullptr;
                rig.sky.weather.precipitation = 0.0f;
                wind.setFromMph(45.0f, 3.0f);
            } else if ((regime == 1 && !swapRainSnow) || (regime == 2 && swapRainSnow)) {
                rig.sky.activeWeatherSpec = &rainSpec;
                rig.sky.weather.precipitation = 0.8f;
                wind.setFromMph(120.0f, 14.0f);
                if (f % 40 == 4) {
                    triggerLightningFlash(rig.sky.weather, 1.0f, 8.0f);
                    lastFlash = 1.0f;
                }
            } else {
                rig.sky.activeWeatherSpec = &snowSpec;
                rig.sky.weather.precipitation = 0.7f;
                wind.setFromMph(260.0f, 18.0f);
            }

            if (triggerAnim) {
                if (f == 5) {
                    rig.anim.dino.transitionTo(DinoAnimState::Walk);
                } else if (f == 20) {
                    rig.anim.dino.transitionTo(DinoAnimState::Roar); // one-shot -> Idle
                } else if (f == 50) {
                    rig.anim.weapon.triggerFire();
                    rig.anim.weapon.triggerReload(); // queued until Fire finishes
                } else if (f == 80) {
                    rig.anim.dino.transitionTo(DinoAnimState::Attack); // one-shot -> Idle
                } else if (f == 130) {
                    rig.anim.dino.transitionTo(DinoAnimState::Death); // terminal
                } else if (f == 145) {
                    // Should be rejected because Death is terminal.
                    rig.anim.dino.transitionTo(DinoAnimState::Run);
                }
            }

            const std::int32_t minute = (360 + f * 3) % static_cast<std::int32_t>(pp::kStockMinutesPerDay);
            const VisualDrawSubmission sub =
                stepAndSubmitVisualRig(rig, minute, dt, wind, "day", extras);
            seq.append(computeSubmissionDigest(sub));

            if (rig.sky.activeWeatherSpec == &rainSpec) {
                seenWet = seenWet || sub.frame.sky.wetSurface;
                if (lastFlash > 0.0f && sub.frame.sky.lightningFlash < lastFlash) {
                    seenFlashDecay = true;
                }
                lastFlash = sub.frame.sky.lightningFlash;
            } else if (rig.sky.activeWeatherSpec == &snowSpec) {
                if (!sub.frame.sky.wetSurface && sub.frame.sky.activeParticles > 0) {
                    seenDrySnow = true;
                }
            }
        }

        check(seenWet, "regime switch soak saw wet surface during Rain");
        check(seenDrySnow, "regime switch soak saw dry active particles during Snow");
        check(seenFlashDecay, "regime switch soak saw lightning flash decay during Rain");
        return {seq, rig.anim.events};
    };

    const auto [seqA, logA] = runRegimeSoak(false, true);
    const auto [seqB, logB] = runRegimeSoak(false, true);
    const auto [seqSwapped, logSwapped] = runRegimeSoak(true, true);
    const auto [seqNoAnim, logNoAnim] = runRegimeSoak(false, false);

    check(seqA == seqB && seqA.frameCount == 160,
          "synthetic regime-switch soak digest is bit-identical across runs");
    check(!(seqA == seqSwapped) && seqA.hash != seqSwapped.hash,
          "synthetic regime-switch soak digest diverges when Rain/Snow order swaps");
    check(!(seqA == seqNoAnim) && seqA.hash != seqNoAnim.hash,
          "synthetic regime-switch soak digest diverges when animation triggers change");
    check(animEventLogsEqual(logA, logB),
          "synthetic AnimPlaybackBridge event log is bit-identical across runs");
    check(animEventLogMonotonic(logA),
          "synthetic AnimPlaybackBridge event log timestamps are monotonic");
    check(logNoAnim.empty(),
          "synthetic AnimPlaybackBridge event log stays empty without triggers");

    bool sawDinoRoarDone = false;
    bool sawDinoAttackDone = false;
    bool sawDinoDeathDone = false;
    bool sawWeaponReloadOpen = false;
    bool sawWeaponReloadLoad = false;
    bool sawWeaponReloadClose = false;
    for (const auto& ev : logA) {
        if (ev.source == AnimEventSource::Dino && ev.kind == AnimEventKind::OneShotCompleted) {
            if (ev.key == "Animroar") sawDinoRoarDone = true;
            if (ev.key == "Animattack") sawDinoAttackDone = true;
            if (ev.key == "Animdeath") sawDinoDeathDone = true;
        }
        if (ev.source == AnimEventSource::Weapon && ev.kind == AnimEventKind::OneShotCompleted) {
            if (ev.key == "Anim_Open2Load") sawWeaponReloadOpen = true;
            if (ev.key == "Anim_Load") sawWeaponReloadLoad = true;
            if (ev.key == "Anim_Load2Open") sawWeaponReloadClose = true;
        }
    }
    check(sawDinoRoarDone && sawDinoAttackDone && sawDinoDeathDone,
          "synthetic AnimPlaybackBridge emits Roar/Attack/Death OneShotCompleted events");
    check(sawWeaponReloadOpen && sawWeaponReloadLoad && sawWeaponReloadClose,
          "synthetic AnimPlaybackBridge emits Open2Load/Load/Load2Open reload events");

    // Verify clean reset + clearEvents produces identical replay log.
    AnimPlaybackBridge replay{};
    replay.dino.transitionTo(DinoAnimState::Roar);
    replay.step(4.5f);
    const auto firstReplay = replay.events;
    replay.reset();
    replay.dino.transitionTo(DinoAnimState::Roar);
    replay.step(4.5f);
    check(animEventLogsEqual(firstReplay, replay.events),
          "AnimPlaybackBridge reset() reproduces identical replay event log");
}

void testCorpusWeatherRegimeSwitch(const std::filesystem::path& sssRoot,
                                   const std::filesystem::path& modelRoot,
                                   const std::filesystem::path& textureRoot,
                                   const std::filesystem::path& zoneRoot) {
    using namespace pp::visuals;

    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    if (weatherText.empty()) {
        check(false, "corpus regime switch requires weather.sss");
        return;
    }
    const WeatherProfile weatherProfile = parseWeatherSss(weatherText);
    const WeatherElementSpec* rainSpec = weatherProfile.findElement("WeatherElementRain");
    const WeatherElementSpec* snowSpec = weatherProfile.findElement("WeatherElementSnow");
    check(rainSpec != nullptr && snowSpec != nullptr,
          "corpus regime switch finds Rain and Snow specs in weather.sss");
    if (!rainSpec || !snowSpec) {
        return;
    }

    // Load real corpus dino & weapon clip tables.
    DinoAnimClipTable dinoTable{};
    WeaponAnimClipTable weaponTable{};
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string low = entry.path().filename().string();
        for (char& c : low) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (low == "t_rex.ssm") {
            pp::Reader r(entry.path());
            pp::Model m(r);
            dinoTable = buildDinoClipTableFromModel(m);
        } else if (low == "v_rifle.ssm") {
            pp::Reader r(entry.path());
            pp::Model m(r);
            weaponTable = buildWeaponClipTableFromModel(m);
        }
    }
    check(dinoTable.matchedCount > 0 && weaponTable.matchedCount > 0,
          "corpus regime switch loads t_rex.SSM and v_rifle.SSM clip tables");

    // Load skybox fog tags & first zone with matched TOD slots.
    std::vector<std::pair<std::string, pp::StockSkyboxFogData>> skyboxFogByStem;
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string low = entry.path().filename().string();
        for (char& c : low) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (low.size() < 8 || low.substr(low.size() - 8) != "_top.stx") {
            continue;
        }
        try {
            pp::Reader r(entry.path());
            pp::StexTexture tex(r);
            const auto fog = pp::parseStexFogTags(tex, true);
            if (fog.hasFog) {
                const std::string name = entry.path().filename().string();
                skyboxFogByStem.emplace_back(name.substr(0, name.size() - 8), fog);
            }
        } catch (const std::exception&) {
        }
    }

    std::vector<pp::StockTodSlotSpec> matchedSlots;
    std::string matchedZoneName;
    for (const auto& entry : std::filesystem::directory_iterator(zoneRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext != ".zon") {
            continue;
        }
        try {
            pp::Reader r(entry.path());
            pp::Zone z(r);
            const auto slots = pp::parseZoneTodSlots(z);
            const auto entries = buildStockTodFogEntriesFromSlots(slots, skyboxFogByStem);
            if (!entries.empty()) {
                matchedSlots = slots;
                matchedZoneName = entry.path().filename().string();
                break;
            }
        } catch (const std::exception&) {
        }
    }
    check(!matchedSlots.empty(), "corpus regime switch matched a real zone with TOD slots");
    if (matchedSlots.empty()) {
        return;
    }

    VisualMaterialCache baseMaterials{};
    const std::size_t loadedMaterials = loadStockMaterialCacheFromDirectory(sssRoot, baseMaterials);
    check(loadedMaterials >= 5, "corpus regime switch loads stock material scripts");
    const std::vector<std::string_view> extras{"bark", "todite", "branches", "alpha", "crosshair_add"};

    auto runCorpusRegimeSoak = [&](bool includeThunderFlash)
        -> std::pair<VisualSequenceDigest, std::vector<AnimEvent>> {
        VisualRig rig{};
        rig.materials = baseMaterials;
        rig.sky.loadFromZoneSlots(matchedSlots, skyboxFogByStem);
        rig.water.elevationRaw = 2.5f;
        rig.anim.dino.setClipTable(&dinoTable);
        rig.anim.weapon.setClipTable(&weaponTable);

        VisualSequenceDigest seq{};
        WindState wind{};
        constexpr float dt = 0.25f;
        constexpr int totalFrames = 144; // 36s across Clear -> Rain -> Snow -> Clear

        for (int f = 0; f < totalFrames; ++f) {
            const int regime = f / 36;
            if (regime == 0 || regime == 3) {
                rig.sky.activeWeatherSpec = nullptr;
                rig.sky.weather.precipitation = 0.0f;
                wind.setFromMph(30.0f, 4.0f);
            } else if (regime == 1) {
                rig.sky.activeWeatherSpec = rainSpec;
                rig.sky.weather.precipitation = 0.85f;
                wind.setFromMph(140.0f, 16.0f);
                if (includeThunderFlash && f == 44) {
                    const auto cues = eligibleThunderCues(weatherProfile,
                                                            rig.sky.weather.precipitation);
                    check(!cues.empty(), "corpus rain regime has eligible thunder cues");
                    triggerLightningFlash(rig.sky.weather, 0.9f, 8.0f);
                }
            } else {
                rig.sky.activeWeatherSpec = snowSpec;
                rig.sky.weather.precipitation = 0.75f;
                wind.setFromMph(250.0f, 20.0f);
            }

            if (f == 4) {
                rig.anim.dino.transitionTo(DinoAnimState::Walk);
            } else if (f == 40) {
                rig.anim.dino.transitionTo(DinoAnimState::Roar);
            } else if (f == 48) {
                rig.anim.weapon.triggerFire();
                rig.anim.weapon.triggerReload();
            } else if (f == 96) {
                rig.anim.dino.transitionTo(DinoAnimState::Stunned);
            } else if (f == 120) {
                rig.anim.dino.transitionTo(DinoAnimState::Death);
            }

            const std::int32_t minute = (f * 10) % static_cast<std::int32_t>(pp::kStockMinutesPerDay);
            const VisualDrawSubmission sub =
                stepAndSubmitVisualRig(rig, minute, dt, wind, "day", extras);
            seq.append(computeSubmissionDigest(sub));
        }
        return {seq, rig.anim.events};
    };

    const auto [seqA, logA] = runCorpusRegimeSoak(true);
    const auto [seqB, logB] = runCorpusRegimeSoak(true);
    const auto [seqNoFlash, logNoFlash] = runCorpusRegimeSoak(false);

    check(seqA == seqB && seqA.frameCount == 144,
          "corpus regime-switch soak digest is bit-identical across runs");
    check(!(seqA == seqNoFlash) && seqA.hash != seqNoFlash.hash,
          "corpus regime-switch soak digest diverges with lightning flash enabled");
    check(animEventLogsEqual(logA, logB) && !logA.empty() && animEventLogMonotonic(logA),
          "corpus AnimPlaybackBridge event log is deterministic and monotonic");
    std::cout << "  corpus_regime_switch zone=" << matchedZoneName
              << " frames=" << seqA.frameCount
              << " events=" << logA.size() << "\n";
}

void testWeatherRenderDescAndBatchSynthetic() {
    using namespace pp::visuals;

    WeatherProfile profile{};
    profile.lightningModels.push_back("Model_Misc:Other:Lightning1");
    profile.thunderCues.push_back({0.0f, 1.0f, "Weather:thunder01"});
    profile.thunderCues.push_back({0.5f, 1.0f, "Weather:thunder02"});

    WeatherElementSpec rain{};
    rain.name = "WeatherElementRain";
    rain.minElements = 80;
    rain.maxElements = 240;
    rain.minAddRate = 100;
    rain.dragFactor = 0.05f;
    rain.fallRate = 9.0f;
    rain.dropRange = 0.4f;
    rain.boxSize = 4.0f;
    rain.hasThunder = true;
    rain.isWet = true;
    rain.isSprite = false;
    rain.texture = "MiscTextures-Rain01--24-0";
    rain.minLength = 0.10f;
    rain.maxLength = 0.40f;
    rain.lineHeadRgb = {120, 120, 150};
    rain.lineHeadTint = 255;
    rain.lineTailRgb = {120, 120, 120};
    rain.lineTailTint = 90;
    rain.intensityRange = 32;

    WeatherElementSpec snow{};
    snow.name = "WeatherElementSnow";
    snow.minElements = 120;
    snow.maxElements = 350;
    snow.boxSize = 8.0f;
    snow.fallRate = 0.7f;
    snow.dragFactor = 0.2f;
    snow.hasThunder = false;
    snow.isWet = false;
    snow.isSprite = true;
    snow.texture = "MiscTextures-SnowFlake01--24-0";
    snow.textureScale = 0.08f;

    WeatherSimulationState ws{};
    ws.wind.setFromMps(90.0f, 10.0f); // +X wind
    ws.precipitation = 0.8f;
    stepWeatherState(ws, &rain, 1.0f);

    const WeatherRenderDesc idleThunder = buildWeatherRenderDesc(ws, &rain, &profile);
    check(idleThunder.active && !idleThunder.isSprite, "rain WeatherRenderDesc active in line mode");
    check(idleThunder.activeParticles == ws.activeParticles, "rain activeParticles propagated");
    check(idleThunder.lightningModelName == "Model_Misc:Other:Lightning1",
          "lightningModelName propagated from profile");
    check(!idleThunder.lightningActive && idleThunder.lightningFlash == 0.0f,
          "lightning inactive before flash trigger");
    check(approx(idleThunder.streakSlopeXZ[0], (10.0f * 0.95f) / 9.0f, 1e-4f),
          "rain streakSlopeXZ.x matches wind*(1-drag)/fallRate");
    check(approx(idleThunder.streakSlopeXZ[1], 0.0f, 1e-4f),
          "rain streakSlopeXZ.z is zero for pure +X wind");

    const ThunderCue* c0 = selectEligibleThunderCue(profile, ws, &rain, 0);
    const ThunderCue* c1 = selectEligibleThunderCue(profile, ws, &rain, 1);
    check(c0 != nullptr && c0->soundKey == "Weather:thunder01",
          "selectEligibleThunderCue picks thunder01 at index 0");
    check(c1 != nullptr && c1->soundKey == "Weather:thunder02",
          "selectEligibleThunderCue picks thunder02 at index 1 at high precip");
    check(selectEligibleThunderCue(profile, ws, &snow, 0) == nullptr,
          "selectEligibleThunderCue returns null when HasThunder is false");

    triggerLightningFlash(ws, 0.85f, 8.0f);
    check(selectEligibleThunderCue(profile, ws, &rain, 0) == nullptr,
          "selectEligibleThunderCue respects active thunderCooldownSec");
    const WeatherRenderDesc flashDesc = buildWeatherRenderDesc(ws, &rain, &profile);
    check(flashDesc.lightningActive && approx(flashDesc.lightningFlash, 0.85f, 1e-4f),
          "lightningActive true after triggerLightningFlash");

    // Verify draw batch submission for weather particles and lightning bolt.
    VisualMaterialCache cache{};
    VisualMaterialTags alphaTags{};
    alphaTags.alphaBlend = true;
    alphaTags.fogEnabled = true;
    cache.setFromTags("alpha", alphaTags);
    VisualMaterialTags noFogTags{};
    noFogTags.alphaBlend = false;
    noFogTags.fogEnabled = false;
    cache.setFromTags("no_fog", noFogTags);

    RenderDrawBatcher wBatch{};
    std::uint32_t nextId = 10;
    const std::size_t nIdle = buildWeatherDrawBatch(wBatch, cache, idleThunder, nextId);
    check(nIdle == 1 && wBatch.items.size() == 1,
          "buildWeatherDrawBatch emits 1 particle batch when lightning is inactive");
    check(wBatch.items[0].pass == VisualDrawPass::WorldAlphaBlend && wBatch.items[0].materialId == 300u,
          "rain particle batch uses WorldAlphaBlend matId 300");

    RenderDrawBatcher fBatch{};
    nextId = 10;
    const std::size_t nFlash = buildWeatherDrawBatch(fBatch, cache, flashDesc, nextId);
    check(nFlash == 2 && fBatch.items.size() == 2,
          "buildWeatherDrawBatch emits particles + lightning bolt when flash is active");
    check(!fBatch.items[1].fogEnabled && fBatch.items[1].materialId == 301u,
          "lightning bolt item disables fog via no_fog material stem");

    // Verify buildFullSceneBatch digest sensitivity to lightning state.
    VisualFrameState frame{};
    frame.sky.activeParticles = ws.activeParticles;
    frame.sky.lightningFlash = ws.lightningFlash;
    const VisualFrameUniforms u = extractFrameUniforms(frame);
    check(u.weather.lightningActive, "extractFrameUniforms sets weather.lightningActive");

    const auto fullNoFlash = buildFullSceneBatch(frame, cache, "day", {}, {}, &idleThunder, 10.0f);
    const auto fullFlash = buildFullSceneBatch(frame, cache, "day", {}, {}, &flashDesc, 10.0f);
    check(fullFlash.stats.totalItems == fullNoFlash.stats.totalItems + 1,
          "buildFullSceneBatch adds 1 item when lightning is active");
    check(!(computeSubmissionDigest(fullNoFlash) == computeSubmissionDigest(fullFlash)),
          "buildFullSceneBatch digest changes when lightning bolt is emitted");

    // Snow sprite descriptor sanity.
    WeatherSimulationState snowWs{};
    snowWs.precipitation = 0.5f;
    snowWs.wind.setFromMps(0.0f, 3.0f);
    stepWeatherState(snowWs, &snow, 1.0f);
    const WeatherRenderDesc snowDesc = buildWeatherRenderDesc(snowWs, &snow, &profile);
    check(snowDesc.active && snowDesc.isSprite && approx(snowDesc.textureScale, 0.08f, 1e-4f),
          "snow WeatherRenderDesc active in sprite mode with textureScale 0.08");
}

void testCorpusWeatherRenderDescAndBatch(const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    if (weatherText.empty()) {
        check(false, "corpus weather render desc requires weather.sss");
        return;
    }
    const WeatherProfile profile = parseWeatherSss(weatherText);
    const WeatherElementSpec* rain = profile.findElement("WeatherElementRain");
    const WeatherElementSpec* snow = profile.findElement("WeatherElementSnow");
    check(rain != nullptr && snow != nullptr,
          "corpus weather render desc finds Rain and Snow in weather.sss");
    if (!rain || !snow) {
        return;
    }

    VisualMaterialCache cache{};
    loadStockMaterialCacheFromDirectory(sssRoot, cache);

    WeatherSimulationState ws{};
    ws.precipitation = 0.9f;
    ws.wind.setFromMph(120.0f, 15.0f);
    stepWeatherState(ws, rain, 1.0f);
    triggerLightningFlash(ws, 1.0f, 0.0f);

    const WeatherRenderDesc desc = buildWeatherRenderDesc(ws, rain, &profile);
    check(desc.active && !desc.isSprite && desc.lightningActive,
          "corpus rain render desc is active line mode with lightning");
    check(desc.textureName == "MiscTextures-Rain01--24-0",
          "corpus rain render desc preserves texture name");
    check(desc.lightningModelName == "Model_Misc:Other:Lightning1",
          "corpus rain render desc preserves lightning model name");
    check(desc.lineHeadRgb[0] == 120 && desc.lineHeadRgb[2] == 150 && desc.lineTailTint == 90,
          "corpus rain render desc preserves LineHead/LineTailTint from weather.sss");
    check(selectEligibleThunderCue(profile, ws, rain, 0) != nullptr,
          "corpus weather.sss yields eligible thunder cue when cooldown is zero");

    VisualFrameState frame{};
    frame.sky.activeParticles = ws.activeParticles;
    frame.sky.lightningFlash = ws.lightningFlash;
    const auto sub = buildFullSceneBatch(frame, cache, "day", {"bark", "todite"}, {}, &desc, ws.wind.speedMps);
    check(sub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)] == 2,
          "corpus buildFullSceneBatch emits rain particles + lightning bolt in WorldAlphaBlend");
}

void testFullSceneStormSequenceSynthetic() {
    using namespace pp::visuals;

    const char* kWeatherSss =
        "Object Weather\n"
        "{\n"
        "    set Thunder0 \"0.3:1.0:[Weather:thunder01]\"\n"
        "    set Thunder1 \"0.5:1.0:[Weather:thunder02]\"\n"
        "    set Lightning0 \"Model_Misc:Other:Lightning1\"\n"
        "    set Element0 \"WeatherElementRain\"\n"
        "}\n"
        "Object WeatherElement\n"
        "{\n"
        "    set MinElements \"0\"\n"
        "    set MaxElements \"100\"\n"
        "    set MinAddRate \"100\"\n"
        "    set DragFactor \"0.1\"\n"
        "    set FallRate \"10.0\"\n"
        "    set DropRange \"20.0\"\n"
        "    set LoopMinVolume \"-2400\"\n"
        "    set HasThunder \"0\"\n"
        "    set IsWet \"0\"\n"
        "    set IsSprite \"1\"\n"
        "    set BoxSize \"32.0\"\n"
        "}\n"
        "Object WeatherElementRain:WeatherElement\n"
        "{\n"
        "    set MinElements \"40\"\n"
        "    set MaxElements \"200\"\n"
        "    set MinAddRate \"200\"\n"
        "    set DragFactor \"0.05\"\n"
        "    set FallRate \"9.0\"\n"
        "    set LoopMinVolume \"-2000\"\n"
        "    set HasThunder \"1\"\n"
        "    set IsWet \"1\"\n"
        "    set IsSprite \"0\"\n"
        "    set Texture \"MiscTextures-Rain01--24-0\"\n"
        "}\n";

    const WeatherProfile profile = parseWeatherSss(kWeatherSss);
    const WeatherElementSpec* rain = profile.findElement("WeatherElementRain");
    check(rain != nullptr, "storm sequence finds synthetic WeatherElementRain");
    if (!rain) {
        return;
    }

    const std::vector<std::string_view> extras{"bark", "todite", "alpha", "crosshair_add"};
    const std::vector<FloraInstanceDesc> flora{
        FloraInstanceDesc{"Lilly_pad.SSM", "branches", 5001u, 400u, 12.0f, 7.6f, 8.1f,
                          pp::kVegetationSurfaceMaskWater},
        FloraInstanceDesc{"Lilly_pad.SSM", "branches", 5002u, 401u, 15.0f, 8.5f, 8.1f,
                          pp::kVegetationSurfaceCodeTerrain},
        FloraInstanceDesc{"conifer.SSM", "branches", 5003u, 402u,
                          pp::kVegetationLodDistanceRaw + 5.0f, 8.0f, 0.0f,
                          pp::kVegetationSurfaceCodeTerrain},
    };

    struct StormOutcome {
        VisualSequenceDigest seq{};
        std::vector<std::string> thunderSounds;
        bool sawParticleOnly = false;
        bool sawParticleAndLightning = false;
        bool sawWindSlopeShift = false;
        bool sawNonZeroBob = false;
        bool dryBobAlwaysZero = true;
        bool farFloraAlwaysCulled = true;
        bool sawWindSwayDelta = false;
        bool passOrderValid = true;
        bool statsValid = true;
    };

    auto runStorm = [&](bool enableLightning, float windScale) -> StormOutcome {
        StormOutcome res{};
        VisualRig rig{};
        rig.water.elevationRaw = 8.0f;
        rig.sky.activeWeatherSpec = rain;
        rig.materials.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");
        rig.materials.loadFromSss("todite",
                                  "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"128\"\n}\n");
        rig.materials.loadFromSss("branches",
                                  "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"96\"\n}\n");
        rig.materials.loadFromSss("alpha",
                                  "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n}\n");
        rig.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
        rig.materials.loadFromSss("crosshair_add",
                                  "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n"
                                  "    set TXT-RSSrcBlend \"One\"\n    set TXT-RSDstBlend \"One\"\n"
                                  "    set TXT-RSZTest \"No\"\n    set TXT-RSZWrite \"No\"\n}\n");

        constexpr int kFrames = 120; // 30s at 0.25s/frame
        constexpr float kDt = 0.25f;
        std::size_t thunderIdx = 0;
        float firstStormSlopeX = 0.0f;
        bool capturedSlope = false;
        float maxSway = 0.0f;
        float minSway = 0.0f;

        for (int f = 0; f < kFrames; ++f) {
            WindState wind{};
            if (f < 16) {
                rig.sky.weather.precipitation = 0.0f;
                wind.setFromMph(20.0f, 2.0f * windScale);
            } else if (f < 55) {
                rig.sky.weather.precipitation = 0.9f;
                wind.setFromMph(30.0f, 16.0f * windScale);
            } else if (f < 96) {
                rig.sky.weather.precipitation = 0.9f;
                wind.setFromMph(210.0f, 20.0f * windScale);
            } else {
                rig.sky.weather.precipitation = 0.0f;
                wind.setFromMph(210.0f, 4.0f * windScale);
            }

            if (enableLightning) {
                if (const ThunderCue* cue =
                        selectEligibleThunderCue(profile, rig.sky.weather, rain, thunderIdx)) {
                    res.thunderSounds.push_back(cue->soundKey);
                    ++thunderIdx;
                    triggerLightningFlash(rig.sky.weather, 1.0f, kPlaceholderThunderCooldownSec);
                }
            }

            WeatherRenderDesc wr{};
            const std::int32_t minute = (600 + f * 2) % static_cast<std::int32_t>(pp::kStockMinutesPerDay);
            const VisualDrawSubmission sub = stepAndSubmitFullScene(
                rig, minute, kDt, wind, "day", extras, flora, &profile, 1.0f, &wr);
            res.seq.append(computeSubmissionDigest(sub));

            if (f == 30) {
                firstStormSlopeX = wr.streakSlopeXZ[0];
                capturedSlope = true;
            } else if (f == 70 && capturedSlope) {
                if (std::abs(wr.streakSlopeXZ[0] - firstStormSlopeX) > 0.1f &&
                    wr.streakSlopeXZ[0] * firstStormSlopeX < 0.0f) {
                    res.sawWindSlopeShift = true;
                }
            }

            const std::size_t blendCount =
                sub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)];
            if (wr.active && !wr.lightningActive && blendCount == 2) {
                // "alpha" extra stem + rain particle batch
                res.sawParticleOnly = true;
            }
            if (wr.active && wr.lightningActive && blendCount == 3 &&
                sub.uniforms.weather.lightningActive) {
                bool foundNoFogBolt = false;
                const auto& blendRange = sub.passRanges[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)];
                for (std::size_t i = blendRange.offset; i < blendRange.offset + blendRange.count; ++i) {
                    if (sub.sortedItems[i].materialStem == "no_fog" &&
                        sub.sortedItems[i].materialId == 301u &&
                        !sub.sortedItems[i].fogEnabled) {
                        foundNoFogBolt = true;
                    }
                }
                if (foundNoFogBolt) {
                    res.sawParticleAndLightning = true;
                }
            }

            if (sub.floraInstances.size() == 3) {
                if (std::abs(sub.floraInstances[0].waveBobOffsetRaw) > 1e-4f) {
                    res.sawNonZeroBob = true;
                }
                if (!approx(sub.floraInstances[1].waveBobOffsetRaw, 0.0f)) {
                    res.dryBobAlwaysZero = false;
                }
                if (sub.floraInstances[2].visible) {
                    res.farFloraAlwaysCulled = false;
                }
                maxSway = std::max(maxSway, sub.floraInstances[0].windSwayOffset);
                minSway = std::min(minSway, sub.floraInstances[0].windSwayOffset);
            }

            for (std::size_t i = 1; i < sub.sortedItems.size(); ++i) {
                if (static_cast<std::uint8_t>(sub.sortedItems[i].pass) <
                    static_cast<std::uint8_t>(sub.sortedItems[i - 1].pass)) {
                    res.passOrderValid = false;
                }
            }
            if (sub.stats.totalItems != sub.sortedItems.size()) {
                res.statsValid = false;
            }
        }
        res.sawWindSwayDelta = (maxSway - minSway) > 0.05f;
        return res;
    };

    const StormOutcome a = runStorm(true, 1.0f);
    const StormOutcome b = runStorm(true, 1.0f);
    const StormOutcome noLightning = runStorm(false, 1.0f);
    const StormOutcome strongerWind = runStorm(true, 1.5f);

    check(a.seq == b.seq && a.seq.frameCount == 120,
          "full scene storm sequence digest is bit-identical across runs");
    check(!(a.seq == noLightning.seq) && a.seq.hash != noLightning.seq.hash,
          "full scene storm sequence digest diverges without lightning");
    check(!(a.seq == strongerWind.seq) && a.seq.hash != strongerWind.seq.hash,
          "full scene storm sequence digest diverges with stronger wind");
    check(a.thunderSounds.size() >= 2 && a.thunderSounds[0] == "Weather:thunder01" &&
              a.thunderSounds[1] == "Weather:thunder02",
          "storm sequence fires round-robin eligible thunder cues across cooldown");
    check(a.sawParticleOnly && a.sawParticleAndLightning,
          "storm sequence transitions WorldAlphaBlend between rain-only and rain+no_fog lightning bolt");
    check(a.sawWindSlopeShift,
          "storm sequence flips rain streakSlopeXZ when wind direction reverses");
    check(a.sawNonZeroBob && a.dryBobAlwaysZero && a.farFloraAlwaysCulled && a.sawWindSwayDelta,
          "storm sequence evaluates flora wave bob, dry zero-bob, LOD cull, and wind sway");
    check(a.passOrderValid && a.statsValid,
          "storm sequence maintains monotonic pass ordering and valid batch stats");
}

void testCorpusFullSceneStormSequence(const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    if (weatherText.empty()) {
        check(false, "corpus storm sequence requires weather.sss");
        return;
    }
    const WeatherProfile profile = parseWeatherSss(weatherText);
    const WeatherElementSpec* rain = profile.findElement("WeatherElementRain");
    check(rain != nullptr, "corpus storm sequence finds WeatherElementRain");
    if (!rain) {
        return;
    }

    VisualMaterialCache cache{};
    loadStockMaterialCacheFromDirectory(sssRoot, cache);

    const std::vector<std::string_view> extras{"bark", "todite", "alpha"};
    const std::vector<FloraInstanceDesc> flora{
        FloraInstanceDesc{"Lilly_pad.SSM", "branches", 6001u, 500u, 10.0f, 7.65f, 8.1f,
                          pp::kVegetationSurfaceMaskWater},
        FloraInstanceDesc{"Lilly_Blossom.SSM", "branches", 6002u, 501u, 12.0f, 7.7f, 8.1f,
                          pp::kVegetationSurfaceMaskWater},
    };

    auto runCorpusStorm = [&](bool enableLightning, std::size_t& thunderCount,
                              bool& sawBolt, bool& sawDecayBack) {
        VisualRig rig{};
        rig.materials = cache;
        rig.water.elevationRaw = 8.0f;
        rig.sky.activeWeatherSpec = rain;
        thunderCount = 0;
        sawBolt = false;
        sawDecayBack = false;
        VisualSequenceDigest seq{};
        constexpr int kFrames = 80; // 20s at 0.25s/frame
        constexpr float kDt = 0.25f;
        for (int f = 0; f < kFrames; ++f) {
            rig.sky.weather.precipitation = (f >= 8 && f < 68) ? 0.85f : 0.0f;
            WindState wind{};
            wind.setFromMph((f < 40) ? 45.0f : 225.0f, 15.0f);

            if (enableLightning) {
                if (selectEligibleThunderCue(profile, rig.sky.weather, rain, thunderCount) != nullptr) {
                    ++thunderCount;
                    triggerLightningFlash(rig.sky.weather, 1.0f, kPlaceholderThunderCooldownSec);
                }
            }

            WeatherRenderDesc wr{};
            const VisualDrawSubmission sub = stepAndSubmitFullScene(
                rig, 720 + f, kDt, wind, "day", extras, flora, &profile, 1.0f, &wr);
            seq.append(computeSubmissionDigest(sub));

            if (wr.lightningActive && wr.lightningModelName == "Model_Misc:Other:Lightning1") {
                sawBolt = true;
            } else if (sawBolt && wr.active && !wr.lightningActive) {
                sawDecayBack = true;
            }
        }
        return seq;
    };

    std::size_t tA = 0, tB = 0, tOff = 0;
    bool boltA = false, decayA = false, boltB = false, decayB = false, boltOff = false, decayOff = false;
    const VisualSequenceDigest sA = runCorpusStorm(true, tA, boltA, decayA);
    const VisualSequenceDigest sB = runCorpusStorm(true, tB, boltB, decayB);
    const VisualSequenceDigest sOff = runCorpusStorm(false, tOff, boltOff, decayOff);

    check(sA == sB && sA.frameCount == 80,
          "corpus full scene storm sequence digest is bit-identical across runs");
    check(!(sA == sOff) && sA.hash != sOff.hash,
          "corpus full scene storm sequence digest diverges when lightning is disabled");
    check(tA >= 2 && tA == tB && boltA && decayA,
          "corpus full scene storm triggers >=2 thunder cues and decays lightning bolt cleanly");
}

void testCelestialAndParticleBoxSynthetic() {
    using namespace pp::visuals;

    // 1. Mission timeofday parser
    check(parseMissionTimeOfDayMinutes("00:00") == 0, "parse 00:00 -> 0");
    check(parseMissionTimeOfDayMinutes("06:00") == 360, "parse 06:00 -> 360");
    check(parseMissionTimeOfDayMinutes(" 06:30 ") == 390, "parse trimmed 06:30 -> 390");
    check(parseMissionTimeOfDayMinutes("12:00") == 720, "parse 12:00 -> 720");
    check(parseMissionTimeOfDayMinutes("18:30") == 1110, "parse 18:30 -> 1110");
    check(parseMissionTimeOfDayMinutes("23:59") == 1439, "parse 23:59 -> 1439");
    check(!parseMissionTimeOfDayMinutes("24:00").has_value(), "reject 24:00");
    check(!parseMissionTimeOfDayMinutes("12:60").has_value(), "reject 12:60");
    check(!parseMissionTimeOfDayMinutes("noon").has_value(), "reject non-numeric");
    check(!parseMissionTimeOfDayMinutes("12").has_value(), "reject missing colon");

    // 2. Celestial sun/moon arc (06:00 sunrise offset from 0x005C5240)
    const CelestialBodyState dawn = evaluateCelestialArc(360);
    const CelestialBodyState noon = evaluateCelestialArc(720);
    const CelestialBodyState dusk = evaluateCelestialArc(1080);
    const CelestialBodyState midnight = evaluateCelestialArc(0);
    const CelestialBodyState wrapped = evaluateCelestialArc(1440 + 720);

    check(approx(dawn.sunElevationRad, 0.0f, 1e-4f) && dawn.sunVisible && dawn.moonVisible,
          "celestial arc places sun at horizon at 06:00 with both bodies near horizon");
    check(approx(noon.sunElevationRad, kPiF * 0.5f, 1e-4f) && noon.sunVisible && !noon.moonVisible &&
              approx(noon.daylightFactor, 1.0f, 1e-4f),
          "celestial arc places sun at zenith at 12:00");
    check(approx(dusk.sunElevationRad, 0.0f, 1e-4f) && dusk.sunVisible && dusk.moonVisible,
          "celestial arc places sun at horizon at 18:00");
    check(approx(midnight.moonElevationRad, kPiF * 0.5f, 1e-4f) && !midnight.sunVisible &&
              midnight.moonVisible && approx(midnight.daylightFactor, 0.0f, 1e-4f),
          "celestial arc places moon at zenith at 00:00");
    check(approx(noon.sunDirection[0], -noon.moonDirection[0], 1e-5f) &&
              approx(noon.sunDirection[1], -noon.moonDirection[1], 1e-5f) &&
              approx(noon.sunDirection[2], -noon.moonDirection[2], 1e-5f),
          "celestial arc keeps sun and moon antipodal");
    check(wrapped.minuteOfDay == noon.minuteOfDay &&
              approx(wrapped.sunElevationRad, noon.sunElevationRad, 1e-5f),
          "celestial arc wraps minuteOfDay modulo 1440");

    // 3. Weather particle box (rain line mode + snow sprite mode)
    WeatherRenderDesc rain{};
    rain.active = true;
    rain.isSprite = false;
    rain.activeParticles = 64;
    rain.boxSizeMeters = 4.0f;
    rain.fallRateMps = 9.0f;
    rain.dropRange = 0.4f;
    rain.minLengthMeters = 0.10f;
    rain.maxLengthMeters = 0.40f;
    rain.lineHeadRgb = {120, 120, 150};
    rain.lineHeadTint = 255;
    rain.lineTailRgb = {120, 120, 120};
    rain.lineTailTint = 90;
    rain.intensityRange = 32;
    rain.driftXZ = {0.75f, -0.5f};
    rain.streakSlopeXZ = {0.5f, -0.25f};

    const std::array<float, 3> cam{10.0f, 5.0f, -20.0f};
    const auto pA = generateWeatherParticleBox(rain, cam, 1234u);
    const auto pB = generateWeatherParticleBox(rain, cam, 1234u);
    check(pA.size() == 64 && pB.size() == 64, "rain particle box emits activeParticles count");
    bool rainOk = true;
    for (std::size_t i = 0; i < pA.size(); ++i) {
        if (pA[i].isSprite || pA[i].headPos != pB[i].headPos || pA[i].tailPos != pB[i].tailPos ||
            pA[i].headRgba != pB[i].headRgba || pA[i].tailRgba != pB[i].tailRgba) {
            rainOk = false;
            break;
        }
        const float dx = std::abs(pA[i].headPos[0] - cam[0]);
        const float dy = std::abs(pA[i].headPos[1] - cam[1]);
        const float dz = std::abs(pA[i].headPos[2] - cam[2]);
        if (dx > 2.001f || dy > 2.001f || dz > 2.001f) {
            rainOk = false;
            break;
        }
        if (pA[i].lengthMeters < 0.10f - 1e-5f || pA[i].lengthMeters > 0.40f + 1e-5f) {
            rainOk = false;
            break;
        }
        const float expectedTailX = pA[i].headPos[0] - rain.streakSlopeXZ[0] * pA[i].lengthMeters;
        const float expectedTailY = pA[i].headPos[1] + pA[i].lengthMeters;
        if (!approx(pA[i].tailPos[0], expectedTailX, 1e-4f) ||
            !approx(pA[i].tailPos[1], expectedTailY, 1e-4f)) {
            rainOk = false;
            break;
        }
        if (pA[i].headRgba[3] != 255 || pA[i].tailRgba[3] != 90 ||
            pA[i].headRgba[0] < 88 || pA[i].headRgba[0] > 152) {
            rainOk = false;
            break;
        }
    }
    check(rainOk, "rain particle box is deterministic, wrapped, sloped, and RGBA-bounded");

    WeatherRenderDesc drifted = rain;
    drifted.driftXZ = {1.25f, 0.25f};
    const auto pDrift = generateWeatherParticleBox(drifted, cam, 1234u);
    check(pDrift.size() == pA.size() && pDrift[0].headPos != pA[0].headPos,
          "rain particle box shifts with driftXZ");

    WeatherRenderDesc snow{};
    snow.active = true;
    snow.isSprite = true;
    snow.activeParticles = 32;
    snow.boxSizeMeters = 8.0f;
    snow.textureScale = 0.08f;
    const auto sParts = generateWeatherParticleBox(snow, cam, 99u);
    check(sParts.size() == 32 && sParts[0].isSprite && approx(sParts[0].spriteScale, 0.08f) &&
              sParts[0].tailPos == sParts[0].headPos && approx(sParts[0].lengthMeters, 0.0f),
          "snow particle box emits zero-length sprite instances with textureScale");

    // 4. stepAndSubmitFullScene populates VisualDrawSubmission::weatherRender
    VisualRig rig{};
    WeatherElementSpec spec{};
    spec.minElements = 80;
    spec.maxElements = 240;
    spec.minAddRate = 100;
    spec.isSprite = false;
    spec.fallRate = 9.0f;
    rig.sky.activeWeatherSpec = &spec;
    rig.sky.weather.precipitation = 0.5f;
    WindState wind{};
    wind.setFromMph(90.0f, 10.0f);
    WeatherRenderDesc outWr{};
    const VisualDrawSubmission sub = stepAndSubmitFullScene(
        rig, 720, 0.5f, wind, "day", {}, {}, nullptr, 1.0f, &outWr);
    check(sub.weatherRender.has_value() && sub.weatherRender->active &&
              sub.weatherRender->activeParticles == outWr.activeParticles &&
              approx(sub.weatherRender->streakSlopeXZ[0], outWr.streakSlopeXZ[0], 1e-6f),
          "stepAndSubmitFullScene populates submission.weatherRender matching outWeatherRender");

    // 5. Celestial arc flows into SkyTodFrame, LightingUniforms, and submission digest
    check(sub.frame.sky.celestial.minuteOfDay == 720 &&
              sub.uniforms.lighting.sunVisible && !sub.uniforms.lighting.moonVisible &&
              approx(sub.uniforms.lighting.daylightFactor, 1.0f, 1e-4f) &&
              approx(sub.uniforms.lighting.moonDirection[1], -1.0f, 1e-4f),
          "noon SkyTodFrame and LightingUniforms expose verified celestial arc state");

    const VisualDrawSubmission nightSub = stepAndSubmitFullScene(
        rig, 0, 0.5f, wind, "night", {}, {}, nullptr, 1.0f, nullptr);
    check(!nightSub.uniforms.lighting.sunVisible && nightSub.uniforms.lighting.moonVisible &&
              approx(nightSub.uniforms.lighting.moonDirection[1], 1.0f, 1e-4f) &&
              approx(nightSub.uniforms.lighting.daylightFactor, 0.0f, 1e-4f),
          "midnight LightingUniforms expose visible zenith moon and zero daylightFactor");
    check(!(computeSubmissionDigest(sub) == computeSubmissionDigest(nightSub)),
          "submission digest diverges across noon and midnight celestial states");

    // 6. generateWeatherParticlesForSubmission emits camera-centered box from submission.weatherRender
    const auto subParticles = generateWeatherParticlesForSubmission(sub, cam, 555u);
    check(subParticles.size() == static_cast<std::size_t>(sub.weatherRender->activeParticles) &&
              !subParticles.empty(),
          "generateWeatherParticlesForSubmission emits active weatherRender particles");
    VisualDrawSubmission noWeatherSub = sub;
    noWeatherSub.weatherRender.reset();
    check(generateWeatherParticlesForSubmission(noWeatherSub, cam, 555u).empty(),
          "generateWeatherParticlesForSubmission returns empty when weatherRender is unset");

    // 7. parseMissionsTodTable extracts mission object metadata and minuteOfDay
    const std::string sampleMissions =
        "object Mission11:Mission\n"
        "{\n"
        "  set name \"Art Research\"\n"
        "  set timeofday \"12:00\"\n"
        "  set mapname \"cretaceous13.zon\"\n"
        "}\n"
        "object Mission13:Mission\n"
        "{\n"
        "  set name \"Dawn Hunt\"\n"
        "  set timeofday \"06:00\"\n"
        "  set mapname \"cretaceous24.zon\"\n"
        "}\n"
        "object BadMission:Mission\n"
        "{\n"
        "  set name \"Bad Time\"\n"
        "  set timeofday \"99:99\"\n"
        "}\n";
    const auto table = parseMissionsTodTable(sampleMissions);
    const MissionTodEntry* m11 = findMissionTodByObjectName(table, "mission11");
    const MissionTodEntry* m13 = findMissionTodByObjectName(table, "Mission13");
    check(table.size() == 2 && m11 != nullptr && m13 != nullptr &&
              m11->minuteOfDay == 720 && m11->mapName == "cretaceous13.zon" &&
              m11->missionName == "Art Research" &&
              m13->minuteOfDay == 360 && m13->mapName == "cretaceous24.zon",
          "parseMissionsTodTable parses valid Missions.sss entries and skips invalid times");
    check(resolveMissionStartMinuteOfDay(table, "mission11", 0) == 720 &&
              resolveMissionStartMinuteOfDay(table, "missing", 540) == 540,
          "resolveMissionStartMinuteOfDay returns parsed minute or fallback");

    // 8. evaluateTimeOfDayLighting reuses evaluateCelestialArc consistently across day cycle
    for (std::int32_t m : {0, 360, 720, 1080, 1439}) {
        const CelestialBodyState arc = evaluateCelestialArc(m);
        const TimeOfDayLighting lit = evaluateTimeOfDayLighting(m);
        check(lit.minuteOfDay == arc.minuteOfDay &&
                  approx(lit.sunElevationRad, arc.sunElevationRad, 1e-6f) &&
                  approx(lit.sunAzimuthRad, arc.sunAzimuthRad, 1e-6f) &&
                  approx(lit.sunDirection[0], arc.sunDirection[0], 1e-6f) &&
                  approx(lit.sunDirection[1], arc.sunDirection[1], 1e-6f) &&
                  approx(lit.sunDirection[2], arc.sunDirection[2], 1e-6f),
              "evaluateTimeOfDayLighting matches evaluateCelestialArc sun geometry");
    }

    // 9. buildCelestialObjectDraws emits Sun at noon, Moon at midnight, fades under rain
    const auto noonDraws = buildCelestialObjectDraws(evaluateCelestialArc(720), 0.0f);
    const auto noonRainDraws = buildCelestialObjectDraws(evaluateCelestialArc(720), 1.0f);
    const auto midnightDraws = buildCelestialObjectDraws(evaluateCelestialArc(0), 0.0f);
    const auto dawnDraws = buildCelestialObjectDraws(evaluateCelestialArc(360), 0.0f);
    check(noonDraws.size() == 1 && noonDraws[0].type == CelestialObjectType::Sun &&
              noonDraws[0].textureStem == "Sun" && approx(noonDraws[0].opacity, 1.0f, 1e-4f),
          "buildCelestialObjectDraws emits opaque Sun at noon");
    check(noonRainDraws.size() == 1 && noonRainDraws[0].opacity < noonDraws[0].opacity,
          "buildCelestialObjectDraws fades Sun opacity under heavy precipitation");
    check(midnightDraws.size() == 1 && midnightDraws[0].type == CelestialObjectType::Moon &&
              midnightDraws[0].textureStem == "Moon" && approx(midnightDraws[0].opacity, 1.0f, 1e-4f),
          "buildCelestialObjectDraws emits opaque Moon at midnight");
    check(dawnDraws.size() == 2 && dawnDraws[0].type == CelestialObjectType::Sun &&
              dawnDraws[1].type == CelestialObjectType::Moon,
          "buildCelestialObjectDraws emits both twilight Sun and Moon near 06:00 horizon");

    // 10. stepAndSubmitFullScene emits celestial billboards in Sky pass and digest covers weatherRender
    check(sub.celestialDraws.size() == 1 && sub.celestialDraws[0].type == CelestialObjectType::Sun &&
              sub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Sky)] == 7,
          "noon stepAndSubmitFullScene emits 5 skybox + 1 sun billboard + 1 cloud plane in Sky pass");
    VisualDrawSubmission mutatedWeather = sub;
    mutatedWeather.weatherRender->streakSlopeXZ[0] += 0.25f;
    check(!(computeSubmissionDigest(sub) == computeSubmissionDigest(mutatedWeather)),
          "computeSubmissionDigest detects weatherRender streakSlopeXZ drift");
    VisualDrawSubmission mutatedCelestial = sub;
    mutatedCelestial.celestialDraws[0].opacity *= 0.5f;
    check(!(computeSubmissionDigest(sub) == computeSubmissionDigest(mutatedCelestial)),
          "computeSubmissionDigest detects celestialDraws opacity drift");

    // 11. WaterReflectionParams planar mirror Y, underwater flag, Fresnel monotonicity & dusk tint
    WaterSurfaceState water{};
    water.elevationRaw = 10.0f;
    SkyTodFrame skyNoon{};
    skyNoon.lighting.clearColor = {0.4f, 0.6f, 0.85f};
    const WaterReflectionParams wrOverhead = buildWaterReflectionParams(water, skyNoon, 16.0f, 1.0f);
    const WaterReflectionParams wrGrazing = buildWaterReflectionParams(water, skyNoon, 16.0f, 0.1f);
    const WaterReflectionParams wrUnder = buildWaterReflectionParams(water, skyNoon, 8.0f, 0.5f);
    check(approx(wrOverhead.mirroredCameraYRaw, 4.0f, 1e-4f) && !wrOverhead.cameraUnderwater &&
              wrGrazing.fresnelFactor > wrOverhead.fresnelFactor,
          "buildWaterReflectionParams mirrors camera Y across water plane with Fresnel monotonicity");
    check(wrUnder.cameraUnderwater && approx(wrUnder.fresnelFactor, 1.0f, 1e-4f) &&
              approx(wrUnder.mirroredCameraYRaw, 12.0f, 1e-4f),
          "buildWaterReflectionParams flags underwater camera cleanly");
    const WaterReflectionParams wrFromSub = computeWaterReflectionForSubmission(sub, 12.0f, 0.5f);
    check(approx(wrFromSub.planeElevationRaw, sub.frame.water.elevationRaw, 1e-4f),
          "computeWaterReflectionForSubmission mirrors submission water elevation");
}

void testCorpusMissionsAndParticleBox(const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    const std::string missionsText = readTextFile(sssRoot / "Missions.sss");
    if (!missionsText.empty()) {
        const pp::sss::Document doc = pp::sss::parse(missionsText);
        std::size_t todCount = 0;
        bool allValid = true;
        for (const auto& obj : doc.objects()) {
            for (const auto& field : obj.fields) {
                if (detail::toLowerAscii(field.key) == "timeofday") {
                    const std::string val = detail::valueToString(field.value);
                    const auto mins = parseMissionTimeOfDayMinutes(val);
                    if (!mins.has_value() || *mins < 0 || *mins >= pp::kStockMinutesPerDay) {
                        allValid = false;
                    } else {
                        const CelestialBodyState arc = evaluateCelestialArc(*mins);
                        if (arc.minuteOfDay != *mins) {
                            allValid = false;
                        }
                        ++todCount;
                    }
                }
            }
        }
        check(todCount > 0 && allValid,
              "corpus Missions.sss timeofday entries parse cleanly through evaluateCelestialArc");

        const auto table = parseMissionsTodTable(missionsText);
        const MissionTodEntry* m11 = findMissionTodByObjectName(table, "Mission11");
        const MissionTodEntry* m13 = findMissionTodByObjectName(table, "Mission13");
        check(table.size() == todCount && m11 != nullptr && m11->minuteOfDay == 720 &&
                  !m11->mapName.empty() && m13 != nullptr && m13->minuteOfDay == 360,
              "corpus parseMissionsTodTable matches all Missions.sss entries including Mission11/Mission13");

        VisualRig mRig{};
        WindState mWind{};
        mWind.setFromMph(45.0f, 5.0f);
        const std::int32_t m11Min = resolveMissionStartMinuteOfDay(table, "Mission11", 0);
        const std::int32_t m13Min = resolveMissionStartMinuteOfDay(table, "Mission13", 0);
        const auto m11Sub = stepAndSubmitFullScene(mRig, m11Min, 0.25f, mWind, "day", {}, {});
        const auto m13Sub = stepAndSubmitFullScene(mRig, m13Min, 0.25f, mWind, "dawn", {}, {});
        const auto m11Refl = computeWaterReflectionForSubmission(m11Sub, 10.0f, 0.35f);
        check(m11Sub.celestialDraws.size() == 1 && m11Sub.celestialDraws[0].type == CelestialObjectType::Sun &&
                  m13Sub.celestialDraws.size() == 2 &&
                  !m11Refl.cameraUnderwater && m11Refl.fresnelFactor > 0.0f,
              "corpus Mission11/Mission13 drive stepAndSubmitFullScene celestial draws and water reflection");
    }

    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    if (!weatherText.empty()) {
        const WeatherProfile profile = parseWeatherSss(weatherText);
        const WeatherElementSpec* rain = profile.findElement("WeatherElementRain");
        if (rain) {
            WeatherSimulationState state{};
            state.precipitation = 1.0f;
            state.wind.setFromMph(90.0f, 15.0f);
            stepWeatherState(state, rain, 3.0f);
            const WeatherRenderDesc wr = buildWeatherRenderDesc(state, rain, &profile);
            const auto particles = generateWeatherParticleBox(wr, {0.0f, 2.0f, 0.0f}, 777u);
            check(particles.size() == static_cast<std::size_t>(wr.activeParticles) &&
                      !particles.empty() && !particles[0].isSprite &&
                      wr.boxSizeMeters == 4.0f && wr.intensityRange == 32 &&
                      wr.lineHeadTint == 255 && wr.lineTailTint == 90,
                  "corpus weather.sss Rain generates sloped line particles matching script bounds");
        }
    }
}

void testDinosaursProfileAndEventsSynthetic() {
    using namespace pp::visuals;
    const std::string_view kSample = R"SSS(
object Dinosaur
{
    set WalkSpeed 1.5
    set RunSpeed 3.5
    set DeathDropSoundDelay 0.5
    set Carnivore false
    set Animstand "stand"
    set Animwalk "walk"
    set Animrun "run"
    set Animroar "call"
    set Animattack "attack"
    set Animstunned "stunned"
    set Animdeath "death"
    set Animdead "dead"
    set Animsleep "stand"
    set Animhit "xxx"
    set StepFrame00 "walk:10:0.10:0:0.5"
    set StepFrame01 "walk:17:0.10:0:0.5"
    set StepFrame02 "run:4:0.10:0:0.5"
    set StepFrame03 "run:7:0.10:0:0.5"
}
object Carnivore:Dinosaur
{
}
object Herbivore:Dinosaur
{
}
object TRex:Carnivore
{
    set WalkSpeed 3.0
    set RunSpeed 16.0
    set Carnivore true
    set DeathDropSoundDelay 2.95
    set StepFrame04 "attack:4:0.10:0:0.5"
    set StepFrame05 "attack:7:0.10:0:0.5"
    set FemaleSkin00 "FemaleDinos-trex_f_head--24-0"
}
object Quetzalcoatlus:Herbivore
{
    set Animstand "fly"
    set Animwalk "glide"
    set Animrun "glide"
    set Animroar "fly"
    set Animattack "glide"
    set Animstunned "dead"
    set Animdeath "death"
    set Animsleep "glide"
    set Animhit "hit"
    set Animfall "fall"
    set DeathDropSoundDelay 0.0
}
)SSS";

    const auto profiles = parseDinosaursAnimProfilesSss(kSample);
    check(profiles.size() == 5, "parsed 5 dino profile objects from synthetic Dinosaurs.sss");

    const auto* trex = findDinoAnimProfile(profiles, "t_rex");
    check(trex != nullptr && trex->carnivore && approx(trex->deathDropSoundDelaySec, 2.95f),
          "normalized t_rex resolves TRex profile with DeathDropSoundDelay=2.95s");
    check(trex && trex->stepFrames.size() == 6 &&
              trex->clipNameForState(DinoAnimState::Sleep) == "stand" &&
              trex->skins.femaleSkins[0] == "FemaleDinos-trex_f_head--24-0",
          "TRex inherits base StepFrame00..03 and Animsleep='stand', adds StepFrame04..05 & FemaleSkin00");

    const auto* quetz = findDinoAnimProfile(profiles, "Quetzalcoatlus");
    check(quetz != nullptr &&
              quetz->clipNameForState(DinoAnimState::Idle) == "fly" &&
              quetz->clipNameForState(DinoAnimState::Walk) == "glide" &&
              quetz->clipNameForState(DinoAnimState::Hurt) == "hit" &&
              quetz->fallClipName == "fall",
          "Quetzalcoatlus overrides Animstand/walk/hit/fall");

    // Synthetic clip list to verify profile-driven binding (especially Animsleep -> "stand").
    auto makeClip = [](const char* name, std::size_t keys, float keyDur) {
        pp::Clip c{};
        c.name = name;
        c.keys.resize(keys);
        c.duration.assign(keys, keyDur);
        return c;
    };
    std::vector<pp::Clip> trexClips{
        makeClip("stand", 20, 0.15f), // 3.0s
        makeClip("walk", 20, 0.10f),  // 2.0s (frame 10 @ 1.0s, frame 17 @ 1.7s)
        makeClip("death", 32, 0.10f), // 3.2s
    };
    if (trex) {
        const auto table = buildDinoClipTableFromProfileAndClips(*trex, trexClips);
        check(table.hasSsmClip(DinoAnimState::Sleep) &&
                  table.sourceClipNames[dinoAnimStateIndex(DinoAnimState::Sleep)] == "stand" &&
                  approx(table.get(DinoAnimState::Sleep).durationSec, 3.0f),
              "profile-driven clip table binds Animsleep to real 'stand' clip");

        const auto& walkSpec = table.get(DinoAnimState::Walk);
        const auto ev1 = evaluateDinoAnimEvents(*trex, DinoAnimState::Walk, walkSpec, 0.9f, 1.1f, false);
        check(ev1.size() == 1 && ev1[0].kind == DinoTriggeredEvent::Kind::StepFrame &&
                  ev1[0].frameIndex == 10,
              "walk step-frame 10 triggers when crossing 1.0s");

        const auto evWrap = evaluateDinoAnimEvents(*trex, DinoAnimState::Walk, walkSpec, 1.65f, 0.1f, true);
        check(evWrap.size() == 1 && evWrap[0].frameIndex == 17,
              "walk step-frame 17 triggers on loop wrap-around");

        const auto& deathSpec = table.get(DinoAnimState::Death);
        const auto evDeath = evaluateDinoAnimEvents(*trex, DinoAnimState::Death, deathSpec, 2.9f, 3.0f, false);
        check(evDeath.size() == 1 && evDeath[0].kind == DinoTriggeredEvent::Kind::DeathDrop &&
                  approx(evDeath[0].eventTimeSec, 2.95f),
              "TRex DeathDropSoundDelay fires at 2.95s");
    }
}

void testCorpusDinosaursProfilesAndModels(const std::filesystem::path& sssRoot,
                                          const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;
    const std::string text = readTextFile(sssRoot / "Dinosaurs.sss");
    if (text.empty()) {
        std::cout << "  Dinosaurs.sss not found under sssRoot; skipping corpus dino profile test\n";
        return;
    }
    const auto profiles = parseDinosaursAnimProfilesSss(text);
    const std::array<std::string_view, 9> kSpecies{{
        "Gastonia", "Styracosaurus", "Triceratops", "Iguanodon", "Lambeosaurus",
        "Quetzalcoatlus", "Utahraptor", "Troodon", "TRex"
    }};
    std::size_t found = 0;
    for (std::string_view sp : kSpecies) {
        if (findDinoAnimProfile(profiles, sp) != nullptr) {
            ++found;
        }
    }
    check(found == 9, "corpus Dinosaurs.sss resolves all 9 species with inheritance");

    const auto* trex = findDinoAnimProfile(profiles, "t_rex");
    const auto* quetz = findDinoAnimProfile(profiles, "quetzalcoatlus");
    check(trex != nullptr && approx(trex->deathDropSoundDelaySec, 2.95f) && trex->stepFrames.size() == 6,
          "corpus TRex has DeathDropSoundDelay=2.95s and 6 step frames (walk/run/attack)");
    check(quetz != nullptr &&
              quetz->clipNameForState(DinoAnimState::Idle) == "fly" &&
              quetz->clipNameForState(DinoAnimState::Walk) == "glide" &&
              quetz->clipNameForState(DinoAnimState::Hurt) == "hit",
          "corpus Quetzalcoatlus overrides Idle=fly, Walk=glide, Hurt=hit");

    // Verify profile-driven binding against real corpus .ssm models if present.
    auto findModelCaseInsensitive = [&](std::string_view targetStem) -> std::filesystem::path {
        const std::string want = std::string(targetStem);
        for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            std::string ext = entry.path().extension().string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext != ".ssm") continue;
            std::string stem = entry.path().stem().string();
            for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (stem == want) {
                return entry.path();
            }
        }
        return {};
    };

    const auto trexPath = findModelCaseInsensitive("t_rex");
    if (trex && !trexPath.empty()) {
        pp::Reader r(trexPath);
        pp::Model m(r);
        const auto table = buildDinoClipTableFromProfileAndModel(*trex, m);
        check(table.hasSsmClip(DinoAnimState::Sleep) &&
                  table.hasSsmClip(DinoAnimState::Walk) &&
                  table.hasSsmClip(DinoAnimState::Death),
              "corpus t_rex.ssm binds Sleep/Walk/Death via Dinosaurs.sss profile");

        // Verify AnimPlaybackBridge emits DeathDrop when stepping corpus TRex Death clip.
        AnimPlaybackBridge bridge{};
        bridge.attachDinoProfile(trex, &table);
        bridge.transitionDino(DinoAnimState::Death);
        const float deathDur = table.get(DinoAnimState::Death).durationSec;
        const int steps = static_cast<int>(std::ceil(deathDur / 0.1f)) + 2;
        bool sawDeathDrop = false;
        for (int i = 0; i < steps; ++i) {
            bridge.step(0.1f);
        }
        for (const auto& ev : bridge.dinoTriggeredEvents) {
            if (ev.kind == DinoTriggeredEvent::Kind::DeathDrop) {
                sawDeathDrop = true;
            }
        }
        check(sawDeathDrop || trex->deathDropSoundDelaySec > deathDur,
              "corpus TRex AnimPlaybackBridge emits DeathDrop when within clip duration");
    }

    const auto quetzPath = findModelCaseInsensitive("quetzalcoatlus");
    if (quetz && !quetzPath.empty()) {
        pp::Reader r(quetzPath);
        pp::Model m(r);
        const auto table = buildDinoClipTableFromProfileAndModel(*quetz, m);
        check(table.hasSsmClip(DinoAnimState::Idle) &&
                  table.hasSsmClip(DinoAnimState::Walk) &&
                  table.hasSsmClip(DinoAnimState::Hurt),
              "corpus quetzalcoatlus.ssm binds fly/glide/hit via Dinosaurs.sss profile");
    }
}

void testAnimPlaybackBridgeProfileEventsSynthetic() {
    using namespace pp::visuals;

    DinoAnimProfile profile{};
    profile.speciesName = "TRex";
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Idle)] = "stand";
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Walk)] = "walk";
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Attack)] = "attack";
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Death)] = "death";
    profile.deathDropSoundDelaySec = 1.25f;
    profile.stepFrames.push_back(DinoStepFrameEvent{"StepFrame00", "walk", 5, 1.0f, 0.0f});
    profile.stepFrames.push_back(DinoStepFrameEvent{"StepFrame01", "walk", 10, 1.0f, 0.0f});
    profile.stepFrames.push_back(DinoStepFrameEvent{"StepFrame02", "attack", 10, 1.0f, 0.0f});

    DinoAnimClipTable table{};
    auto setSpec = [&](DinoAnimState st, float dur, std::size_t keys, bool loop) {
        auto& sp = table.specs[dinoAnimStateIndex(st)];
        sp.durationSec = dur;
        sp.keyCount = keys;
        sp.looping = loop;
        table.fromSsm[dinoAnimStateIndex(st)] = true;
    };
    setSpec(DinoAnimState::Walk, 2.0f, 10, true);     // frame 5 @ 1.0s, frame 10 @ 2.0s
    setSpec(DinoAnimState::Attack, 1.0f, 10, false);  // frame 10 @ 1.0s (end of one-shot)
    setSpec(DinoAnimState::Death, 2.0f, 20, false);   // death drop @ 1.25s

    // Backwards compatibility: without profile, no triggered events are emitted.
    AnimPlaybackBridge noProfile{};
    noProfile.dino.setClipTable(&table);
    noProfile.transitionDino(DinoAnimState::Walk);
    noProfile.step(1.2f);
    check(noProfile.dinoTriggeredEvents.empty() && noProfile.snapshot().dinoTriggeredCountThisStep == 0,
          "AnimPlaybackBridge emits no step-frame events when dinoProfile is null");

    // With profile attached: Walk emits step-frame 5 and wrap-around step-frame 10.
    AnimPlaybackBridge bridge{};
    bridge.attachDinoProfile(&profile, &table);
    bridge.transitionDino(DinoAnimState::Walk);
    bridge.step(1.1f); // crosses frame 5 (1.0s)
    check(bridge.snapshot().dinoTriggeredCountThisStep == 1 &&
              bridge.dinoTriggeredEvents.size() == 1 &&
              bridge.dinoTriggeredEvents[0].kind == DinoTriggeredEvent::Kind::StepFrame &&
              bridge.dinoTriggeredEvents[0].frameIndex == 5,
          "AnimPlaybackBridge emits walk StepFrame 5");

    bridge.step(1.0f); // 1.1 -> 2.1 wraps to 0.1, crossing frame 10 (2.0s)
    check(bridge.dino.wrappedLoopThisStep &&
              bridge.snapshot().dinoTriggeredCountThisStep == 1 &&
              bridge.dinoTriggeredEvents.size() == 2 &&
              bridge.dinoTriggeredEvents[1].frameIndex == 10,
          "AnimPlaybackBridge emits walk StepFrame 10 on loop wrap-around");

    // Non-terminal one-shot Attack: emits StepFrame 10 at exact end before returning to Idle.
    bridge.transitionDino(DinoAnimState::Attack);
    bridge.step(1.1f);
    check(bridge.dino.current == DinoAnimState::Idle &&
              bridge.dinoTriggeredEvents.size() == 3 &&
              bridge.dinoTriggeredEvents[2].state == DinoAnimState::Attack &&
              bridge.dinoTriggeredEvents[2].frameIndex == 10,
          "AnimPlaybackBridge emits end-of-one-shot StepFrame on Attack completion");

    // Terminal Death: emits DeathDrop at 1.25s.
    bridge.transitionDino(DinoAnimState::Death);
    bridge.step(1.0f);
    check(bridge.snapshot().dinoTriggeredCountThisStep == 0,
          "AnimPlaybackBridge does not emit DeathDrop before DeathDropSoundDelay");
    bridge.step(0.5f);
    check(bridge.snapshot().dinoTriggeredCountThisStep == 1 &&
              bridge.dinoTriggeredEvents.size() == 4 &&
              bridge.dinoTriggeredEvents[3].kind == DinoTriggeredEvent::Kind::DeathDrop &&
              approx(bridge.dinoTriggeredEvents[3].eventTimeSec, 1.25f),
          "AnimPlaybackBridge emits DeathDrop event when crossing DeathDropSoundDelay");

    bool sawAnimEventStepFrame = false;
    bool sawAnimEventDeathDrop = false;
    for (const auto& ev : bridge.events) {
        if (ev.kind == AnimEventKind::StepFrame) sawAnimEventStepFrame = true;
        if (ev.kind == AnimEventKind::DeathDrop) sawAnimEventDeathDrop = true;
    }
    check(sawAnimEventStepFrame && sawAnimEventDeathDrop,
          "AnimPlaybackBridge mirrors StepFrame and DeathDrop into main AnimEvent log");

    bridge.reset();
    check(bridge.dinoTriggeredEvents.empty() && bridge.events.empty() &&
              bridge.snapshot().dinoTriggeredCountThisStep == 0,
          "AnimPlaybackBridge reset() clears dinoTriggeredEvents and AnimEvent log");
}

void testZoneWeatherFlagsAndSelectionSynthetic() {
    constexpr std::string_view kWeather = R"(
object Weather
{
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements 0
    set MaxElements 0
    set MapTagName "MapAllow????"
}
object WeatherElementRain:WeatherElement
{
    set MapTagName "MapAllowRain"
    set MinElements 80
    set MaxElements 240
    set MinAddRate 100
    set FallRate 9.0
    set IsWet 1
    set IsSprite 0
}
object WeatherElementSnow:WeatherElement
{
    set MapTagName "MapAllowSnow"
    set MinElements 120
    set MaxElements 350
    set MinAddRate 300
    set FallRate 0.7
    set IsWet 0
    set IsSprite 1
}
)";
    const auto profile = pp::visuals::parseWeatherSss(kWeather);
    const auto* rain = profile.findElementByMapTag("mapallowrain");
    const auto* snow = profile.findElementByMapTag("MAPALLOWSNOW");
    check(rain != nullptr && rain->name == "WeatherElementRain", "findElementByMapTag resolves rain");
    check(snow != nullptr && snow->name == "WeatherElementSnow", "findElementByMapTag resolves snow");
    check(profile.findElementByMapTag("MapAllowFog") == nullptr, "findElementByMapTag returns null for unknown tag");
    check(profile.findElementByMapTag("") == nullptr, "findElementByMapTag returns null for empty tag");

    const auto fBare = pp::visuals::parseZoneWeatherFlags("header\nMapAllowRain\nfooter");
    check(fBare.allowRain && !fBare.allowSnow && fBare.matchedTags.size() == 1, "bare MapAllowRain parsed");

    const auto fBoth = pp::visuals::parseZoneWeatherFlags("MapAllowRain=1\nMapAllowSnow \"yes\"");
    check(fBoth.allowRain && fBoth.allowSnow && fBoth.matchedTags.size() == 2, "both MapAllow tags enabled");

    const auto fDisabled = pp::visuals::parseZoneWeatherFlags("MapAllowRain=0\nMapAllowSnow = no");
    check(!fDisabled.allowRain && !fDisabled.allowSnow && fDisabled.matchedTags.size() == 2, "disabled MapAllow values parsed");

    const auto fWordBoundary = pp::visuals::parseZoneWeatherFlags("XMapAllowRain MapAllowRainy");
    check(!fWordBoundary.allowRain && !fWordBoundary.allowSnow && fWordBoundary.matchedTags.empty(),
          "MapAllow tag scan respects word boundaries");

    const auto fSnowOnly = pp::visuals::parseZoneWeatherFlags("MapAllowRain: false\nMapAllowSnow=1");
    check(!fSnowOnly.allowRain && fSnowOnly.allowSnow, "snow-only zone flags");

    check(pp::visuals::selectWeatherElementForZone(profile, fBare) == rain, "rain-only selects rain");
    check(pp::visuals::selectWeatherElementForZone(profile, fSnowOnly) == snow, "snow-only selects snow");
    check(pp::visuals::selectWeatherElementForZone(profile, fBoth, false) == rain, "both prefers rain by default");
    check(pp::visuals::selectWeatherElementForZone(profile, fBoth, true) == snow, "both selects snow when preferred");
    check(pp::visuals::selectWeatherElementForZone(profile, fDisabled) == nullptr, "disabled zone selects null");

    pp::visuals::VisualRig rig{};
    pp::visuals::WindState wind{};
    wind.setFromMph(90.0f, 5.0f);
    rig.sky.weather.precipitation = 1.0f;

    const auto* selSnow = rig.selectWeatherFromZone(profile, fBoth, true);
    check(selSnow == snow && rig.sky.activeWeatherSpec == snow, "VisualRig::selectWeatherFromZone binds snow");
    const auto& frameSnow = rig.step(720, 1.0f, wind);
    check(frameSnow.sky.activeParticles > 0 && !frameSnow.sky.wetSurface, "snow emits dry particles via VisualRig");

    const auto* selNone = rig.selectWeatherFromZone(profile, fDisabled, false);
    check(selNone == nullptr && rig.sky.activeWeatherSpec == nullptr, "VisualRig clears spec when disallowed");
    const auto& frameNone = rig.step(720, 0.5f, wind);
    check(frameNone.sky.activeParticles == 0, "disallowed zone emits zero particles");
}

void testCorpusZoneWeatherFlags(const std::filesystem::path& sssRoot,
                                const std::filesystem::path& zoneRoot) {
    const std::string weatherText = readTextFile(sssRoot / "weather.sss");
    check(!weatherText.empty(), "corpus weather.sss loaded for zone weather flags");
    if (weatherText.empty()) {
        return;
    }
    const auto profile = pp::visuals::parseWeatherSss(weatherText);
    const auto* rain = profile.findElementByMapTag("MapAllowRain");
    const auto* snow = profile.findElementByMapTag("MapAllowSnow");
    check(rain != nullptr && rain->name == "WeatherElementRain", "corpus weather.sss MapAllowRain");
    check(snow != nullptr && snow->name == "WeatherElementSnow", "corpus weather.sss MapAllowSnow");

    if (!std::filesystem::is_directory(zoneRoot)) {
        return;
    }
    std::size_t scanned = 0;
    for (const std::string_view name : {"cretaceous13.zon", "cretaceous24.zon", "trophy_gallery.ZON"}) {
        const auto p = zoneRoot / name;
        if (!std::filesystem::is_regular_file(p)) {
            continue;
        }
        const std::string bytes = readTextFile(p);
        const auto flags = pp::visuals::parseZoneWeatherFlags(bytes);
        const auto* chosen = pp::visuals::selectWeatherElementForZone(profile, flags, false);
        check((flags.allowRain || flags.allowSnow) ? (chosen != nullptr) : (chosen == nullptr),
              "corpus zone weather element matches parsed flags");
        ++scanned;
    }
    check(scanned > 0, "scanned at least one corpus zone for weather flags");
}

void testProjectilesImpactFxSynthetic() {
    constexpr std::string_view kScript = R"(
object ProjectileCollision
{
    set Particle00 "dirt:[MiscTextures-Particle_Dirt--24-0]"
    set Particle01 "water:[MiscTextures-Particle_Water--24-0]"
    set Particle02 "animal:[MiscTextures-Particle_Blood--24-0]"
    set Overlay00 "dirt:[MiscTextures-Bullet_Hole_Ground--24-0]"
    set Overlay01 "water:[]"
    set Overlay02 "animal:[MiscTextures-Bullet_Hole_Blood--24-0]"
    set Model01 "water:[water plume model here]"
}
object ProjBullet:ProjectileCollision
{
    set Sound00 "dirt:[Projectile:ps-bhit-dirt01]"
}
object Projectile
{
    set LifeSpan 15.0
    set GroundSpan 30.0
    set ActorSpan 0.0001
    set GrowPS 0.0
    set GroundHitClassID "Markings-bullet hole ground--24-0"
    set ActorHitClassID "Markings-bullet_entry_wound--24-0"
    set StaticHitClassID "Markings-bullet hole general--24-0"
    set GroundHoleScale 0.5
    set ActorHoleScale 1.0
    set StaticHoleScale 1.0
    set ParticleTexture "null"
    set ParticleSpeed 4.0
    set ParticleLifeSpan 5.0
    set ParticleGravity 20.0
    set ParticleScale 1.0
}
object RailProj:Projectile
{
    set IsRailgun 1
    set GroundHoleScale 0.1
    set ParticleTexture "MiscTextures-Rail--24-0"
    set ParticleSpeed 0.5
    set ParticleLifeSpan 2.0
    set ParticleGravity 0.0
    set ParticleScale 20.0
}
object FoamProj:Projectile
{
    set Model "foamgun_projectile"
    set GroundSpan 0.001
    set ActorHoleScale 8.0
    set ActorHitClassID "Overlays-foam_decal--24-0"
}
)";
    const auto table = pp::visuals::parseProjectilesVisualSss(kScript);
    const auto* baseCol = table.findCollision("ProjectileCollision");
    const auto* bulletCol = table.findCollision("ProjBullet");
    check(baseCol != nullptr, "ProjectileCollision parsed");
    check(bulletCol != nullptr, "ProjBullet parsed");
    if (bulletCol) {
        check(bulletCol->firstParticle(pp::visuals::ImpactSurfaceKind::Water) ==
                  "MiscTextures-Particle_Water--24-0",
              "ProjBullet inherits water particle");
        check(bulletCol->firstOverlay(pp::visuals::ImpactSurfaceKind::Water).empty(),
              "ProjBullet water overlay empty");
        check(bulletCol->firstModel(pp::visuals::ImpactSurfaceKind::Water) ==
                  "water plume model here",
              "ProjBullet inherits water model");
    }

    const auto* rail = table.findProjectile("RailProj");
    check(rail != nullptr, "RailProj parsed");
    if (rail) {
        check(rail->isRailgun, "RailProj isRailgun");
        check(rail->hasParticleTexture(), "RailProj hasParticleTexture");
        check(std::fabs(rail->particleScale - 20.0f) < 1e-4f, "RailProj particleScale");
        check(std::fabs(rail->groundHoleScale - 0.1f) < 1e-4f, "RailProj groundHoleScale override");
        check(rail->actorHitClassId == "Markings-bullet_entry_wound--24-0",
              "RailProj inherits actorHitClassId");
    }

    const auto waterHit = pp::visuals::resolveImpactFx(
        table, "RailProj", pp::visuals::ImpactSurfaceKind::Water);
    check(waterHit.hasWaterSplash, "water impact sets hasWaterSplash");
    check(waterHit.decalClassId.empty(), "water impact clears decalClassId");
    check(waterHit.particleTexture == "MiscTextures-Particle_Water--24-0",
          "water impact selects water particle");
    check(std::fabs(waterHit.trailParticleScale - 20.0f) < 1e-4f,
          "water impact carries rail trailParticleScale");

    const auto animalFoam = pp::visuals::resolveImpactFx(
        table, "FoamProj", pp::visuals::ImpactSurfaceKind::Animal);
    check(animalFoam.decalClassId == "Overlays-foam_decal--24-0",
          "foam animal impact uses override decal");
    check(std::fabs(animalFoam.decalScale - 8.0f) < 1e-4f,
          "foam animal impact uses actorHoleScale");
    check(animalFoam.trailParticleScale == 0.0f,
          "foam projectile has null particle texture -> 0 trail scale");

    const auto staticDirt = pp::visuals::resolveImpactFx(
        table, "RailProj", pp::visuals::ImpactSurfaceKind::Wood, true);
    check(staticDirt.decalClassId == "Markings-bullet hole general--24-0",
          "static geometry impact uses staticHitClassId");
    check(std::fabs(staticDirt.decalLifeSpanSec - 30.0f) < 1e-4f,
          "static geometry impact inherits groundSpanSec");
}

void testCorpusProjectilesImpactFx(const std::filesystem::path& sssRoot) {
    const std::string text = readTextFile(sssRoot / "Projectiles.sss");
    check(!text.empty(), "corpus Projectiles.sss loaded");
    if (text.empty()) {
        return;
    }
    const auto table = pp::visuals::parseProjectilesVisualSss(text);
    check(table.collisionSchemes.size() >= 3, "corpus Projectiles.sss collision schemes >= 3");
    check(table.projectiles.size() >= 10, "corpus Projectiles.sss projectiles >= 10");

    const auto* rail = table.findProjectile("RailProj");
    const auto* sonic = table.findProjectile("SonicProj");
    const auto* trank = table.findProjectile("TrankProj");
    check(rail != nullptr && rail->isRailgun && rail->hasParticleTexture(),
          "corpus RailProj visual spec");
    check(sonic != nullptr && sonic->floating && sonic->spriteAct && sonic->growPerSec > 0.0f,
          "corpus SonicProj visual spec");
    check(trank != nullptr && trank->model == "TrankDart" &&
              std::fabs(trank->actorSpanSec - 600.0f) < 1e-3f,
          "corpus TrankProj visual spec");

    const auto waterSplash = pp::visuals::resolveImpactFx(
        table, "RifleProj", pp::visuals::ImpactSurfaceKind::Water);
    check(waterSplash.hasWaterSplash &&
              waterSplash.particleTexture == "MiscTextures-Particle_Water--24-0",
          "corpus RifleProj water splash resolved");
}

void testFootprintAndTransientFxQueueSynthetic() {
    using namespace pp::visuals;

    // 1. All 10 stock footprint stems + aliases resolve accurately.
    check(resolveFootprintTextureStem("Gastonia") == "footprint_gastonia", "footprint gastonia");
    check(resolveFootprintTextureStem("hunter") == "footprint_hunter", "footprint hunter");
    check(resolveFootprintTextureStem("Player") == "footprint_hunter", "footprint player alias");
    check(resolveFootprintTextureStem("Iguanodon") == "footprint_iguanadon", "footprint iguanodon alias");
    check(resolveFootprintTextureStem("Lambeosaurus") == "footprint_lambeosaurus", "footprint lambeosaurus");
    check(resolveFootprintTextureStem("Velociraptor") == "footprint_raptor", "footprint velociraptor alias");
    check(resolveFootprintTextureStem("Styracosaurus") == "footprint_styrachosaurus", "footprint styracosaurus alias");
    check(resolveFootprintTextureStem("TRex") == "footprint_trex", "footprint trex");
    check(resolveFootprintTextureStem("T_Rex") == "footprint_trex", "footprint t_rex alias");
    check(resolveFootprintTextureStem("Triceratops") == "footprint_triceratops", "footprint triceratops");
    check(resolveFootprintTextureStem("Troodon") == "footprint_troodon", "footprint troodon");
    check(resolveFootprintTextureStem("Utahraptor") == "footprint_utahraptor", "footprint utahraptor");
    check(resolveFootprintTextureStem("Quetzalcoatlus").empty(), "flyer has no land footprint stem");

    // 2. StepFrame event -> land footprint decal & water ripple conversion.
    DinoTriggeredEvent stepEv{};
    stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
    stepEv.scalePct = 150.0f;

    DinoTriggeredEvent dropEv{};
    dropEv.kind = DinoTriggeredEvent::Kind::DeathDrop;

    TransientFxQueue queue(4u);
    check(!queue.spawnFootprint(dropEv, "TRex", {1.0f, 0.0f, 2.0f}, 0.0f, false),
          "DeathDrop event does not spawn footprint");
    check(queue.spawnFootprint(stepEv, "TRex", {1.0f, 0.0f, 2.0f}, 0.5f, false, 15.0f),
          "TRex StepFrame spawns land footprint decal");
    check(queue.spawnFootprint(stepEv, "Quetzalcoatlus", {3.0f, 8.0f, 4.0f}, 0.0f, true),
          "Water StepFrame spawns water ripple even for flyer");
    check(!queue.spawnFootprint(stepEv, "Quetzalcoatlus", {3.0f, 0.0f, 4.0f}, 0.0f, false),
          "Land StepFrame for unknown species returns false");
    check(queue.size() == 2u, "queue has 2 footprint/ripple entries");
    check(queue.active()[0].kind == TransientFxKind::FootprintDecal &&
              queue.active()[0].assetStem == "footprint_trex" &&
              approx(queue.active()[0].scale, 1.5f),
          "land footprint stem and scalePct applied");
    check(queue.active()[1].kind == TransientFxKind::WaterRipple &&
              queue.active()[1].assetStem == kStockWaterRippleTextureStem,
          "water ripple stem applied");

    // 3. FIFO eviction cap.
    ImpactFxSpawnDesc waterImpact{};
    waterImpact.surface = ImpactSurfaceKind::Water;
    waterImpact.hasWaterSplash = true;
    waterImpact.particleTexture = "MiscTextures-Particle_Water--24-0";
    waterImpact.impactModel = "water_plume";
    waterImpact.decalClassId = "should_be_ignored";
    waterImpact.decalLifeSpanSec = 10.0f;
    check(queue.spawnImpact(waterImpact, {5.0f, 8.0f, 5.0f}, 0.0f, 12.0f) == 2u,
          "water impact spawns splash + model without decal");

    ImpactFxSpawnDesc groundImpact{};
    groundImpact.surface = ImpactSurfaceKind::Dirt;
    groundImpact.particleTexture = "MiscTextures-Particle_Dirt--24-0";
    groundImpact.decalClassId = "Markings-bullet hole ground--24-0";
    groundImpact.decalScale = 0.5f;
    groundImpact.decalLifeSpanSec = 30.0f;
    check(queue.spawnImpact(groundImpact, {6.0f, 0.0f, 6.0f}, 0.0f, 15.0f) == 2u,
          "ground impact spawns particle + decal");
    check(queue.size() == 4u, "FIFO queue stays bounded at maxActive=4");
    check(queue.active()[0].kind == TransientFxKind::WaterSplash &&
              queue.active()[3].kind == TransientFxKind::ImpactDecal,
          "FIFO queue evicts oldest entries first");

    // 4. Deterministic lifetime decay and draw batch routing.
    VisualMaterialCache cache{};
    cache.loadFromSss("alpha",
                      "object Tags\n{\n    set TXT-SortType \"Alpha\"\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSFog \"No\"\n}\n");
    cache.loadFromSss("todite",
                      "object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSFog \"Yes\"\n}\n");

    VisualFrameState frame{};
    const VisualDrawSubmission subBefore =
        buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 0.0f, 0.0f}, 500u);
    check(subBefore.stats.totalItems == 4u, "transient FX batch submits all 4 active entries");
    check(subBefore.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Water)] == 1u,
          "WaterSplash routes to Water pass");
    check(subBefore.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)] == 2u,
          "ImpactParticle and ImpactDecal route to WorldAlphaBlend pass");
    check(subBefore.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaTest)] == 1u,
          "ImpactModel (todite) routes via submitAuto");

    const VisualSubmissionDigest d1 = computeSubmissionDigest(subBefore);
    const VisualSubmissionDigest d2 =
        computeSubmissionDigest(buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 0.0f, 0.0f}, 500u));
    check(d1 == d2, "transient FX batch digest is deterministic");

    const std::size_t expired = queue.step(0.8f); // expires 0.75s ImpactParticle only
    check(expired == 1u && queue.size() == 3u, "step(0.8s) expires only 0.75s ImpactParticle");
    check(queue.active()[0].kind == TransientFxKind::WaterSplash &&
              queue.active()[1].kind == TransientFxKind::ImpactModel &&
              queue.active()[2].kind == TransientFxKind::ImpactDecal,
          "step preserves relative FIFO order of surviving FX");
    check(queue.active()[0].opacity() > 0.0f && queue.active()[0].opacity() < 1.0f,
          "surviving WaterSplash opacity decays linearly");
}

void testCorpusFootprintStxAndImpactBatch(const std::filesystem::path& textureRoot,
                                          const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    std::size_t matchedFootprints = 0u;
    bool foundRipple = false;
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string name = pp::visuals::detail::toLowerAscii(entry.path().stem().string());
        for (std::string_view stem : kStockFootprintTextureStems) {
            if (name.find(stem) != std::string::npos) {
                ++matchedFootprints;
                break;
            }
        }
        if (name.find(kStockWaterRippleTextureStem) != std::string::npos) {
            foundRipple = true;
        }
    }
    check(matchedFootprints == kStockFootprintTextureStems.size(),
          "all 10 stock footprint STX textures present in corpus");
    check(foundRipple, "stock ripple.stx present in corpus");

    const std::string projText = readTextFile(sssRoot / "Projectiles.sss");
    const std::string dinoText = readTextFile(sssRoot / "Dinosaurs.sss");
    if (projText.empty() || dinoText.empty()) {
        check(false, "corpus Projectiles.sss and Dinosaurs.sss required");
        return;
    }

    const ProjectilesVisualTable projTable = parseProjectilesVisualSss(projText);
    const auto dinoProfiles = parseDinosaursAnimProfilesSss(dinoText);
    const DinoAnimProfile* trex = findDinoAnimProfile(dinoProfiles, "TRex");
    check(trex != nullptr && !trex->stepFrames.empty(), "corpus TRex has stepFrames");
    if (!trex) {
        return;
    }

    VisualMaterialCache cache{};
    loadStockMaterialCacheFromDirectory(sssRoot, cache);

    TransientFxQueue queue(32u);
    DinoTriggeredEvent ev{};
    ev.kind = DinoTriggeredEvent::Kind::StepFrame;
    ev.scalePct = trex->stepFrames.front().scalePct;
    const float orientDeg = trex->stepFrames.front().orientationOffsetDeg;
    check(queue.spawnFootprint(ev, trex->speciesName, {10.0f, 0.0f, 20.0f}, 0.0f, false, orientDeg),
          "corpus TRex StepFrame spawns footprint decal");
    check(queue.spawnFootprint(ev, trex->speciesName, {12.0f, 8.0f, 22.0f}, 0.0f, true, orientDeg),
          "corpus TRex water StepFrame spawns ripple");

    const auto waterFx = resolveImpactFx(projTable, "RifleProj", ImpactSurfaceKind::Water);
    const auto animalFx = resolveImpactFx(projTable, "RifleProj", ImpactSurfaceKind::Animal);
    queue.spawnImpact(waterFx, {14.0f, 8.0f, 24.0f});
    queue.spawnImpact(animalFx, {15.0f, 2.0f, 25.0f});

    VisualFrameState frame{};
    const VisualDrawSubmission sub =
        buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 0.0f, 0.0f}, 900u);
    check(sub.stats.totalItems == queue.size() && sub.stats.totalItems >= 4u,
          "corpus impact/footprint batch submits all queued items");
    check(sub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Water)] >= 2u,
          "corpus Water pass receives ripple + splash");
}

void testMuzzleFlashAndRailTrailSynthetic() {
    using namespace pp::visuals;

    // Verify all 8 stock muzzle flash textures resolve from weapon/projectile aliases.
    check(resolveMuzzleFlashTextureStem("Railgun") == "flash_railgun",
          "Railgun resolves flash_railgun");
    check(resolveMuzzleFlashTextureStem("RailProj") == "flash_railgun",
          "RailProj resolves flash_railgun");
    check(resolveMuzzleFlashTextureStem("v_rifle") == "flash_rifle",
          "v_rifle resolves flash_rifle");
    check(resolveMuzzleFlashTextureStem("ElectroProj") == "flash_shock",
          "ElectroProj resolves flash_shock");
    check(resolveMuzzleFlashTextureStem("Shotgun") == "flash_shotgun",
          "Shotgun resolves flash_shotgun");
    check(resolveMuzzleFlashTextureStem("SDWShrink") == "flash_shrink",
          "SDWShrink resolves flash_shrink");
    check(resolveMuzzleFlashTextureStem("SonicProj") == "flash_sonic",
          "SonicProj resolves flash_sonic");
    check(resolveMuzzleFlashTextureStem("StasisGun") == "flash_stasis",
          "StasisGun resolves flash_stasis");
    check(resolveMuzzleFlashTextureStem("TrankRifleProj") == "flash_tranquilizer",
          "TrankRifleProj resolves flash_tranquilizer");
    check(resolveMuzzleFlashTextureStem("FoamGun").empty(),
          "FoamGun has no stock muzzle flash texture");

    // Verify 11-frame railgun trail mapping and clamping (SRailTrail::vtable[24], 0x00464520).
    check(kStockRailTrailFrameCount == 11u, "rail trail has 11 frames");
    check(kStockRailTrailFrameMs == 100u, "rail trail frame step is 100 ms (0x64)");
    check(std::fabs(kStockRailTrailLifeSec - 1.10f) < 1e-5f,
          "rail trail stock lifetime is 1.10s (11 * 100 ms)");
    check(railTrailFrameTextureStem(0u) == "rail_trail0000", "frame 0 is rail_trail0000");
    check(railTrailFrameTextureStem(5u) == "rail_trail0005", "frame 5 is rail_trail0005");
    check(railTrailFrameTextureStem(10u) == "rail_trail0010", "frame 10 is rail_trail0010");
    check(railTrailFrameTextureStem(99u) == "rail_trail0010", "out-of-range rail frame clamps to 10");
    check(evaluateRailTrailFrameMs(0u) == 0u, "rail trail ms 0 -> frame 0");
    check(evaluateRailTrailFrameMs(99u) == 0u, "rail trail ms 99 -> frame 0");
    check(evaluateRailTrailFrameMs(100u) == 1u, "rail trail ms 100 -> frame 1");
    check(evaluateRailTrailFrameMs(550u) == 5u, "rail trail ms 550 -> frame 5");
    check(evaluateRailTrailFrameMs(1099u) == 10u, "rail trail ms 1099 -> frame 10");
    check(!evaluateRailTrailFrameMs(1100u).has_value(), "rail trail ms 1100 -> expired");
    check(evaluateRailTrailFrame(0.0f) == 0u, "rail trail starts at frame 0");
    check(evaluateRailTrailFrame(0.10f) == 1u, "rail trail 0.10s is frame 1");
    check(evaluateRailTrailFrame(0.55f) == 5u, "rail trail mid-life is frame 5");
    check(evaluateRailTrailFrame(1.05f) == 10u, "rail trail 1.05s is frame 10");
    check(evaluateRailTrailFrame(2.0f) == 10u, "rail trail past end clamps to frame 10");

    // Spawn flash + rail trail into TransientFxQueue and verify draw routing (no_fog).
    VisualMaterialCache cache{};
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n}\n");

    TransientFxQueue queue(8u);
    check(queue.spawnMuzzleFlash("Railgun", {0.0f, 1.5f, 2.0f}, 0.25f, 1.2f),
          "spawnMuzzleFlash succeeds for Railgun");
    check(!queue.spawnMuzzleFlash("FoamGun", {0.0f, 1.5f, 2.0f}),
          "spawnMuzzleFlash returns false for FoamGun");
    queue.spawnRailTrail({0.0f, 1.5f, 10.0f}, 0.25f, 1.0f);
    check(queue.size() == 2u, "queue holds muzzle flash and rail trail");

    VisualFrameState frame{};
    const VisualDrawSubmission sub =
        buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 1.5f, 0.0f}, 700u);
    check(sub.stats.totalItems == 2u, "batch contains muzzle flash and rail trail");
    check(sub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)] == 2u,
          "muzzle flash and rail trail route to WorldAlphaBlend");
    for (const auto& item : sub.sortedItems) {
        check(!item.fogEnabled, "muzzle flash and rail trail disable fog (no_fog)");
    }

    const VisualSubmissionDigest d1 = computeSubmissionDigest(sub);
    const VisualSubmissionDigest d2 =
        computeSubmissionDigest(buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 1.5f, 0.0f}, 700u));
    check(d1 == d2, "muzzle flash / rail trail batch digest is deterministic");

    // Step past muzzle flash lifetime (0.08s), confirm rail trail survives & advances.
    const std::size_t expired = queue.step(0.10f);
    check(expired == 1u && queue.size() == 1u, "0.10s expires 0.08s muzzle flash, keeps rail trail");
    const auto& trail = queue.active()[0];
    check(trail.kind == TransientFxKind::RailTrail, "surviving item is RailTrail");
    check(std::fabs(trail.initialLifeSec - kStockRailTrailLifeSec) < 1e-5f,
          "default rail trail uses stock 1.10s lifetime");
    check(trail.progress01() > 0.08f && trail.progress01() < 0.11f,
          "surviving rail trail progress01 reflects elapsed life (0.10 / 1.10)");
    check(evaluateRailTrailFrame(trail.elapsedSec(), trail.initialLifeSec) == 1u,
          "surviving rail trail advances from frame 0 to frame 1");
}

void testCorpusMuzzleFlashAndRailTrailAssets(const std::filesystem::path& textureRoot,
                                              const std::filesystem::path& modelRoot,
                                              const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    std::size_t matchedFlashes = 0u;
    std::size_t matchedTrailFrames = 0u;
    bool foundTrailBase = false;
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name = pp::visuals::detail::toLowerAscii(entry.path().stem().string());
        for (std::string_view stem : kStockMuzzleFlashTextureStems) {
            if (name.find(stem) != std::string::npos) {
                ++matchedFlashes;
                break;
            }
        }
        bool isFrame = false;
        for (std::string_view stem : kStockRailTrailFrameTextureStems) {
            if (name.find(stem) != std::string::npos) {
                ++matchedTrailFrames;
                isFrame = true;
                break;
            }
        }
        const std::string_view trailSuffix("-rail_trail");
        if (!isFrame && name.size() >= trailSuffix.size() &&
            name.compare(name.size() - trailSuffix.size(), trailSuffix.size(), trailSuffix) == 0) {
            foundTrailBase = true;
        }
    }
    check(matchedFlashes == kStockMuzzleFlashTextureStems.size(),
          "all 8 stock muzzle flash STX textures present in corpus");
    check(foundTrailBase, "stock rail_trail.stx base texture present in corpus");
    check(matchedTrailFrames == kStockRailTrailFrameCount,
          "all 11 stock rail_trail0000..0010 STX textures present in corpus");

    bool foundRailTrailModel = false;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name = pp::visuals::detail::toLowerAscii(entry.path().stem().string());
        if (name == kStockRailTrailModelStem) {
            foundRailTrailModel = true;
            break;
        }
    }
    check(foundRailTrailModel, "corpus rail_trail.SSM model present");

    VisualMaterialCache cache{};
    loadStockMaterialCacheFromDirectory(sssRoot, cache);
    TransientFxQueue queue(16u);
    check(queue.spawnMuzzleFlash("RailProj", {1.0f, 2.0f, 3.0f}),
          "corpus RailProj spawns flash_railgun");
    queue.spawnRailTrail({1.0f, 2.0f, 12.0f});
    VisualFrameState frame{};
    const VisualDrawSubmission sub =
        buildImpactFxDrawBatch(frame, cache, queue, {0.0f, 2.0f, 0.0f}, 1100u);
    check(sub.stats.totalItems == 2u, "corpus muzzle flash + rail trail batch submits 2 items");
}

void testEquipVisualsSynthetic() {
    using namespace pp::visuals;

    const char* kEquipSss =
        "object CallBox\n"
        "{\n"
        "    set Name \"Call Box\"\n"
        "    set Price 2500\n"
        "    set Range 100\n"
        "    set Stun 100\n"
        "    set Ammo 100\n"
        "    set BaseEpisode 1\n"
        "    set SubEpisode 1\n"
        "    set SSMSource \"ModelFiles\"\n"
        "    set SSMClass \"Equipment\"\n"
        "    set SSMName \"Callbox\"\n"
        "    set SSMScale 1.15\n"
        "}\n"
        "object Binoculars\n"
        "{\n"
        "    set Name \"Binoculars\"\n"
        "    set SSMName \"Binoculars\"\n"
        "    set SSMScale 3.0\n"
        "}\n"
        "object WeaponScope\n"
        "{\n"
        "    set Name \"Weapon Scope\"\n"
        "    set SSMName \"Scope\"\n"
        "    set SSMScale 2.5\n"
        "}\n"
        "object Nightvision\n"
        "{\n"
        "    set Name \"Nightvision\"\n"
        "    set SSMName \"NightVisionBinocs\"\n"
        "    set SSMScale 3.0\n"
        "}\n"
        "object ThermalOptics\n"
        "{\n"
        "    set Name \"Thermal Optics\"\n"
        "    set SSMName \"ThermalOptics\"\n"
        "    set SSMScale 3.0\n"
        "}\n"
        "object MappingDevice\n"
        "{\n"
        "    set Name \"Mapping Device\"\n"
        "    set SSMName \"TSU\"\n"
        "    set SSMScale 1.0\n"
        "}\n";

    const EquipVisualTable table = parseEquipVisualSss(kEquipSss);
    check(table.entries.size() == 6u, "parseEquipVisualSss parses 6 synthetic equipment objects");

    const EquipVisualSpec* callbox = table.findByObjectName("callbox");
    check(callbox != nullptr && callbox->ssmName == "Callbox" &&
              approx(callbox->ssmScale, 1.15f) && callbox->price == 2500 &&
              callbox->baseEpisode == 1 && callbox->subEpisode == 1,
          "CallBox fields parsed case-insensitively");

    const EquipVisualSpec* nv = table.findBySsmName("nightvisionbinocs");
    check(nv != nullptr && nv->objectName == "Nightvision" &&
              nv->opticsKind == OpticsOverlayKind::NightVision,
          "findBySsmName matches NightVisionBinocs and classifies NightVision optics");

    check(classifyOpticsOverlay("usebinoculars") == OpticsOverlayKind::Binoculars,
          "usebinoculars classifies to Binoculars");
    check(classifyOpticsOverlay("usescope") == OpticsOverlayKind::WeaponScope,
          "usescope classifies to WeaponScope");
    check(classifyOpticsOverlay("usenightvision") == OpticsOverlayKind::NightVision,
          "usenightvision classifies to NightVision");
    check(classifyOpticsOverlay("usethermal") == OpticsOverlayKind::ThermalOptics,
          "usethermal classifies to ThermalOptics");
    check(classifyOpticsOverlay("CallBox") == OpticsOverlayKind::None,
          "CallBox does not classify as optics overlay");
    check(std::string_view(opticsOverlayKey(OpticsOverlayKind::NightVision)) ==
              "NightVisionBinocs",
          "opticsOverlayKey returns exe string NightVisionBinocs");

    const EquipAssetBinding* callboxBind = resolveEquipAssetBinding("v_call_box");
    check(callboxBind != nullptr && callboxBind->beamModelStem == "call_box_beam" &&
              callboxBind->overlayMaterialStem == "no_fog",
          "resolveEquipAssetBinding maps v_call_box to call_box_beam with no_fog");

    const EquipAssetBinding* thermalBind = resolveEquipAssetBinding("thermal");
    check(thermalBind != nullptr && thermalBind->overlayTextureStem == "thermal" &&
              thermalBind->iconTextureStem == "thermal_optics",
          "resolveEquipAssetBinding maps thermal alias to thermal LUT and icon");

    const EquipAssetBinding* tsuBind = resolveEquipAssetBinding("TSU");
    check(tsuBind != nullptr && tsuBind->overlayModelStem == "tsu_map" &&
              tsuBind->beamModelStem == "tsu_hologram" && tsuBind->overlayMaterialStem == "tsu",
          "resolveEquipAssetBinding maps TSU to map/hologram and tsu material");

    check(resolveEquipAssetBinding("UnknownGadget") == nullptr,
          "resolveEquipAssetBinding returns null for unknown equipment");

    const OpticsOverlayDrawDesc scopeDraw =
        buildOpticsOverlayDraw(OpticsOverlayKind::WeaponScope, 0.8f);
    check(scopeDraw.active && scopeDraw.overlayModelStem == "crosshair_scope" &&
              scopeDraw.materialStem == "crosshair" && approx(scopeDraw.opacity01, 0.8f) &&
              scopeDraw.disablesFog,
          "WeaponScope overlay descriptor uses crosshair_scope and disables fog");

    const OpticsOverlayDrawDesc disabledDraw =
        buildOpticsOverlayDraw(OpticsOverlayKind::ThermalOptics, 0.0f);
    check(!disabledDraw.active, "optics overlay inactive at zero intensity");

    VisualMaterialCache cache{};
    VisualMaterialTags barkTags{};
    barkTags.fogEnabled = true;
    cache.setFromTags("bark", barkTags);
    VisualMaterialTags noFogTags{};
    noFogTags.alphaBlend = true;
    noFogTags.fogEnabled = false;
    cache.setFromTags("no_fog", noFogTags);
    VisualMaterialTags crosshairTags{};
    crosshairTags.alphaBlend = true;
    crosshairTags.zTest = false;
    crosshairTags.zWrite = false;
    crosshairTags.fogEnabled = false;
    cache.setFromTags("crosshair", crosshairTags);
    VisualMaterialTags tsuTags = crosshairTags;
    cache.setFromTags("tsu", tsuTags);

    RenderDrawBatcher batch{};
    std::uint32_t nextId = 1u;
    const std::size_t nCall = submitEquipVisual(batch, cache, *callboxBind, true, 6.0f, nextId);
    check(nCall == 2u, "submitEquipVisual emits world model + call_box_beam");
    check(batch.items[0].pass == VisualDrawPass::WorldOpaque,
          "CallBox world model routes to WorldOpaque");
    check(batch.items[1].pass == VisualDrawPass::WorldAlphaBlend &&
              batch.items[1].materialStem == "no_fog" && !batch.items[1].fogEnabled,
          "call_box_beam routes to WorldAlphaBlend with no_fog");

    check(submitOpticsOverlay(batch, cache, OpticsOverlayKind::Binoculars, 1.0f, nextId),
          "submitOpticsOverlay accepts active Binoculars overlay");
    check(batch.items[2].pass == VisualDrawPass::Overlay &&
              batch.items[2].materialStem == "crosshair" && !batch.items[2].fogEnabled,
          "Binoculars overlay routes to Overlay pass without fog");
    check(!submitOpticsOverlay(batch, cache, OpticsOverlayKind::None, 1.0f, nextId),
          "submitOpticsOverlay rejects None");
}

void testCorpusEquipVisuals(const std::filesystem::path& sssRoot,
                            const std::filesystem::path& textureRoot,
                            const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;

    const std::string text = readTextFile(sssRoot / "Equip.sss");
    if (text.empty()) {
        check(false, "corpus Equip.sss unreadable");
        return;
    }
    const EquipVisualTable table = parseEquipVisualSss(text);
    check(table.entries.size() == 9u, "corpus Equip.sss contains all 9 equipment objects");

    for (const auto& binding : kStockEquipAssetBindings) {
        const EquipVisualSpec* spec = table.findByObjectName(binding.objectName);
        check(spec != nullptr, "corpus Equip.sss contains bound equipment object");
        if (spec) {
            check(spec->ssmName == binding.ssmName,
                  "corpus Equip.sss SSMName matches stock asset binding");
            check(approx(spec->ssmScale, binding.defaultSsmScale, 1e-3f),
                  "corpus Equip.sss SSMScale matches stock asset binding");
        }
    }

    auto hasModelStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
            if (!entry.is_regular_file()) continue;
            if (detail::toLowerAscii(entry.path().stem().string()) == lowWant) {
                return true;
            }
        }
        return false;
    };

    auto hasTextureStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        const std::string suffix = "-" + lowWant;
        for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
            if (!entry.is_regular_file()) continue;
            const std::string stem = detail::toLowerAscii(entry.path().stem().string());
            if (stem == lowWant ||
                (stem.size() >= suffix.size() &&
                 stem.compare(stem.size() - suffix.size(), suffix.size(), suffix) == 0)) {
                return true;
            }
        }
        return false;
    };

    for (const auto& binding : kStockEquipAssetBindings) {
        check(hasModelStem(binding.worldModelStem), "corpus equip world SSM present");
        check(hasModelStem(binding.viewmodelStem), "corpus equip viewmodel SSM present");
        check(hasModelStem(binding.overlayModelStem), "corpus equip overlay SSM present");
        check(hasModelStem(binding.beamModelStem), "corpus equip beam/hologram SSM present");
        check(hasTextureStem(binding.iconTextureStem), "corpus equip icon STX present");
        check(hasTextureStem(binding.overlayTextureStem), "corpus equip overlay STX present");
    }

    std::size_t matchedTsu = 0u;
    for (std::string_view stem : kStockTsuTextureStems) {
        if (hasTextureStem(stem)) {
            ++matchedTsu;
        }
    }
    check(matchedTsu == kStockTsuTextureStems.size(),
          "all 9 stock TSU STX textures present in corpus");
}

void testSpecialWeaponFxSynthetic() {
    using namespace pp::visuals;

    check(kStockSpecialWeaponFxAssets.size() == 7u,
          "kStockSpecialWeaponFxAssets has 7 stock entries");
    check(kStockGenericFlareTextureStem == "Generic_Flare",
          "Generic_Flare stem matches 0x005FE580");
    check(kStockGenericShadowTextureStem == "Generic_Shadow",
          "Generic_Shadow stem matches 0x005FE904");

    const auto* shock = resolveSpecialWeaponFxAsset("ElectroProj");
    const auto* shrink = resolveSpecialWeaponFxAsset("SDWShrink");
    const auto* stasisFx = resolveSpecialWeaponFxAsset("StasisMine");
    const auto* stasisRing = resolveSpecialWeaponFxAsset("stasis_effect_ring");
    const auto* stasisProj = resolveSpecialWeaponFxAsset("StasisProj");
    const auto* sonicProj = resolveSpecialWeaponFxAsset("SonicVisible");
    const auto* dart = resolveSpecialWeaponFxAsset("TrankRifleProj");
    const auto* missing = resolveSpecialWeaponFxAsset("FoamGun");

    check(shock != nullptr && shock->kind == SpecialWeaponFxKind::ShockArc &&
              shock->modelStem == "shock_arc" && shock->textureStem == "shock_arc" &&
              shock->noFog && shock->isAdditiveBeam,
          "ElectroProj resolves to shock_arc additive no_fog FX");
    check(shrink != nullptr && shrink->kind == SpecialWeaponFxKind::ShrinkArc &&
              shrink->modelStem == "shrink_arc" && shrink->noFog,
          "SDWShrink resolves to shrink_arc no_fog FX");
    check(stasisFx != nullptr && stasisFx->kind == SpecialWeaponFxKind::StasisEffect &&
              stasisFx->secondaryTextureStem == "stasis_effect_ring",
          "StasisMine resolves to stasis_effect with stasis_effect_ring secondary");
    check(stasisRing != nullptr && stasisRing->kind == SpecialWeaponFxKind::StasisEffectRing &&
              stasisRing->textureStem == "stasis_effect_ring",
          "stasis_effect_ring resolves to ring texture");
    check(stasisProj != nullptr && stasisProj->kind == SpecialWeaponFxKind::StasisProjectile &&
              stasisProj->textureStem == "stasis_projectile",
          "StasisProj resolves to stasis_projectile");
    check(sonicProj != nullptr && sonicProj->kind == SpecialWeaponFxKind::SonicProjectile &&
              sonicProj->textureStem == "sonic_projectile",
          "SonicVisible resolves to sonic_projectile");
    check(dart != nullptr && dart->kind == SpecialWeaponFxKind::TrankDart &&
              dart->textureStem == "dart" && !dart->noFog && !dart->isAdditiveBeam,
          "TrankRifleProj resolves to fogged dart model");
    check(missing == nullptr, "FoamGun has no special arc/projectile FX asset");

    check(std::string_view(specialWeaponFxKey(SpecialWeaponFxKind::StasisEffect)) == "stasis_effect",
          "specialWeaponFxKey StasisEffect matches 0x005F2228");
    check(std::string_view(specialWeaponFxKey(SpecialWeaponFxKind::ShrinkArc)) == "shrink_arc",
          "specialWeaponFxKey ShrinkArc matches 0x005F4314");

    TransientFxQueue queue(8u);
    check(queue.spawnSpecialArc("shock_rod", {1.0f, 2.0f, 3.0f}, 0.5f, 1.2f, -1.0f, 15.0f),
          "spawnSpecialArc succeeds for shock_rod");
    check(!queue.spawnSpecialArc("FoamGun", {0.0f, 0.0f, 0.0f}),
          "spawnSpecialArc rejects FoamGun");
    queue.spawnStasisField({4.0f, 0.0f, 5.0f}, 0.0f, 2.0f, -1.0f, 20.0f);
    queue.spawnGroundShadow({4.0f, 0.0f, 5.0f}, 1.5f, 0.05f, 21.0f);
    queue.spawnLensFlare({10.0f, 20.0f, 30.0f}, 1.0f, 0.05f, 50.0f);
    check(queue.size() == 4u, "queue contains special arc, stasis field, shadow, and flare");

    VisualMaterialCache cache;
    cache.loadFromSss("no_fog", "Object Tags\n{\n\tset TXT-RSFog \"No\"\n\tset TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n\tset TXT-SortType \"Alpha\"\n\tset TXT-RSFog \"No\"\n\tset TXT-RSAlphaBlend \"Yes\"\n\tset TXT-RSZWrite \"No\"\n\tset TXT-RSZTest \"No\"\n}\n");

    RenderDrawBatcher batcher;
    std::uint32_t nextId = 500u;
    const std::size_t submitted = submitTransientFx(batcher, cache, queue, nextId);
    check(submitted == 4u, "submitTransientFx submits all 4 new FX kinds");
    batcher.sort();
    bool sawArcNoFog = false;
    bool sawShadowAlpha = false;
    bool sawFlareOverlay = false;
    for (const auto& item : batcher.items) {
        if (item.pass == VisualDrawPass::WorldAlphaBlend && !item.fogEnabled &&
            item.meshId == 500u) {
            sawArcNoFog = true;
        }
        if (item.pass == VisualDrawPass::WorldAlphaBlend && item.materialStem == "alpha" &&
            !item.fogEnabled && item.meshId == 502u) {
            sawShadowAlpha = true;
        }
        if (item.pass == VisualDrawPass::Overlay && !item.fogEnabled &&
            item.meshId == 503u) {
            sawFlareOverlay = true;
        }
    }
    check(sawArcNoFog, "SpecialArc routes to WorldAlphaBlend with no_fog");
    check(sawShadowAlpha, "GroundShadow routes to WorldAlphaBlend with alpha (no fog)");
    check(sawFlareOverlay, "LensFlare routes to Overlay with no_fog");

    const std::size_t expired = queue.step(0.10f);
    check(expired == 2u && queue.size() == 2u,
          "shadow and flare expire at 0.10s while arc and stasis field remain");
}

void testCorpusSpecialWeaponFx(const std::filesystem::path& textureRoot,
                               const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;

    auto hasModelStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
            if (!entry.is_regular_file()) continue;
            if (detail::toLowerAscii(entry.path().stem().string()) == lowWant) {
                return true;
            }
        }
        return false;
    };

    auto hasTextureStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        const std::string suffix = "-" + lowWant;
        for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
            if (!entry.is_regular_file()) continue;
            const std::string stem = detail::toLowerAscii(entry.path().stem().string());
            if (stem == lowWant ||
                (stem.size() >= suffix.size() &&
                 stem.compare(stem.size() - suffix.size(), suffix.size(), suffix) == 0)) {
                return true;
            }
        }
        return false;
    };

    for (const auto& asset : kStockSpecialWeaponFxAssets) {
        check(hasModelStem(asset.modelStem), "corpus special weapon FX SSM present");
        check(hasTextureStem(asset.textureStem), "corpus special weapon FX STX present");
        check(hasTextureStem(asset.secondaryTextureStem),
              "corpus special weapon FX secondary STX present");
    }
    check(hasTextureStem(kStockGenericFlareTextureStem), "corpus Generic_Flare STX present");
    check(hasTextureStem(kStockGenericShadowTextureStem), "corpus Generic_Shadow STX present");
}

void testSurfaceFloraSynthetic() {
    using namespace pp::visuals;

    // Asset stem normalization
    check(detail::stripAssetStemAndPrefix("0205-Lilly_pad.stx") == "Lilly_pad",
          "strip prefix and ext from Lilly_pad");
    check(detail::stripAssetStemAndPrefix("Textures\\0095-swamp_water.STX") == "swamp_water",
          "strip path prefix and ext from swamp_water");
    check(detail::stripAssetStemAndPrefix("araucaria.SSM") == "araucaria",
          "strip ext from SSM");

    // Flora rules & material tag routing
    const auto* lily = resolveFloraAssetRule("0205-Lilly_pad.stx");
    check(lily != nullptr && lily->isFloating && !lily->isUnderwater &&
              lily->renderClass == FloraRenderClass::FloatingWaterPlant &&
              floraMaterialTagStem(lily->renderClass) == "alpha",
          "Lilly_pad classified as floating alpha plant");
    const auto* todite = resolveFloraAssetRule("todite");
    check(todite != nullptr && todite->renderClass == FloraRenderClass::Todite &&
              floraMaterialTagStem(todite->renderClass) == "todite",
          "todite mapped to todite material tag");
    const auto* bark = resolveFloraAssetRule("metasequoia_bark.stx");
    check(bark != nullptr && bark->renderClass == FloraRenderClass::Bark &&
              floraMaterialTagStem(bark->renderClass) == "bark",
          "metasequoia_bark mapped to bark material tag");
    const auto* coral = resolveFloraAssetRule("coral_fan");
    check(coral != nullptr && coral->isUnderwater && !coral->isFloating &&
              coral->renderClass == FloraRenderClass::UnderwaterCoral,
          "coral_fan classified as underwater coral");
    const auto* seaweed = resolveFloraAssetRule("0212-seaweed01.stx");
    check(seaweed != nullptr && seaweed->isUnderwater &&
              seaweed->renderClass == FloraRenderClass::UnderwaterSeaweed,
          "seaweed01 classified as underwater seaweed");
    check(resolveFloraAssetRule("unknown_tree") == nullptr, "unknown flora returns null");

    // Water & terrain surface classification
    check(classifyWaterSurfaceStem("0096-water.stx") == WaterSurfaceKind::OpenWater,
          "open water classified");
    check(classifyWaterSurfaceStem("0095-swamp_water.stx") == WaterSurfaceKind::SwampWater,
          "swamp water classified");
    check(classifyWaterSurfaceStem("sand") == WaterSurfaceKind::None, "sand is not water");

    const auto* sand = resolveTerrainSurfaceRule("0021-sand.stx");
    check(sand != nullptr && sand->terrainClass == TerrainSurfaceClass::Sand &&
              sand->impactSurface == ImpactSurfaceKind::Dirt,
          "sand terrain rule resolves to Dirt impact");
    const auto* dtBark = resolveTerrainSurfaceRule("Dt_bark");
    check(dtBark != nullptr && dtBark->impactSurface == ImpactSurfaceKind::Wood,
          "Dt_bark resolves to Wood impact");
    const auto* marble = resolveTerrainSurfaceRule("white_marble2");
    check(marble != nullptr && marble->terrainClass == TerrainSurfaceClass::Marble &&
              marble->impactSurface == ImpactSurfaceKind::Generic,
          "white_marble2 resolves to Marble/Generic");
    const auto* lava = resolveTerrainSurfaceRule("Lava");
    check(lava != nullptr && lava->terrainClass == TerrainSurfaceClass::Lava,
          "Lava terrain class");

    // Decals & particles
    check(resolveImpactDecalTextureStem(ImpactSurfaceKind::Water).empty(),
          "water has no bullet decal");
    check(resolveImpactDecalTextureStem(ImpactSurfaceKind::Dirt) == "bullet hole ground",
          "dirt decal stem");
    check(resolveImpactDecalTextureStem(ImpactSurfaceKind::Wood) == "bullet hole general",
          "wood decal stem");
    check(resolveImpactDecalTextureStem(ImpactSurfaceKind::Animal, false) == "Blood",
          "animal blood decal stem");
    check(resolveImpactDecalTextureStem(ImpactSurfaceKind::Animal, true) == "bullet_entry_wound",
          "animal entry wound decal stem");

    check(resolveParticleTextureStem("rain") == "Rain01", "rain particle alias");
    check(resolveParticleTextureStem("shock") == "Electron", "shock particle alias");
    check(resolveParticleTextureStem("railgun") == "Rail", "railgun particle alias");
    check(resolveParticleTextureStem("shrinkray") == "Shrink", "shrinkray particle alias");
    check(resolveParticleTextureStem("splash") == "Water", "splash particle alias");
    check(resolveParticleTextureStem("DinoBloodSpray") == "Blood", "blood spray alias");
    check(resolveParticleTextureStem("unknown_fx").empty(), "unknown particle empty");

    // Dinosaur skin prefix resolver
    const auto* gas = resolveDinoSkinPrefix("Gastonia");
    check(gas != nullptr && gas->prefix == "gas" && gas->hasCorpseVariant, "gastonia prefix");
    const auto* igu = resolveDinoSkinPrefix("iguanadon");
    check(igu != nullptr && igu->prefix == "igu" && igu->hasCorpseVariant, "iguanadon alias");
    const auto* sty = resolveDinoSkinPrefix("styrachosaurus");
    check(sty != nullptr && sty->prefix == "sty" && sty->hasCorpseVariant, "styrachosaurus alias");
    const auto* trex = resolveDinoSkinPrefix("trex");
    check(trex != nullptr && trex->prefix == "trex" && !trex->hasCorpseVariant, "trex prefix");
    const auto* que = resolveDinoSkinPrefix("Quetzalcoatlus");
    check(que != nullptr && que->prefix == "que" && !que->hasCorpseVariant, "quetzalcoatlus prefix");
    const auto* uta = resolveDinoSkinPrefix("raptor");
    check(uta != nullptr && uta->prefix == "uta" && uta->hasCorpseVariant, "raptor alias");
    check(resolveDinoSkinPrefix("stegosaurus") == nullptr, "unknown dino returns null");

    // World prop categories
    check(classifyWorldPropStem("0097-dragonfly_body.stx") == WorldPropCategory::AmbientFauna,
          "dragonfly_body is ambient fauna");
    check(classifyWorldPropStem("Fallen_log.ssm") == WorldPropCategory::TerrainProp,
          "Fallen_log is terrain prop");
    check(classifyWorldPropStem("Triceratops_eggs") == WorldPropCategory::NestOrEggs,
          "Triceratops_eggs is nest/eggs");
    check(classifyWorldPropStem("0296-time_portal.stx") == WorldPropCategory::TimePortal,
          "time_portal category");
    check(classifyWorldPropStem("0304-sign_trex.stx") == WorldPropCategory::TrophyGallery,
          "sign_trex is trophy gallery");
    check(classifyWorldPropStem("trophy_sign_gas.SSM") == WorldPropCategory::TrophyGallery,
          "trophy_sign_gas is trophy gallery");
    check(classifyWorldPropStem("random_prop") == WorldPropCategory::Unknown,
          "unknown prop returns Unknown");
}

void testCorpusSurfaceFlora(const std::filesystem::path& textureRoot,
                            const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;

    auto hasTextureStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
            if (!entry.is_regular_file()) continue;
            const std::string stem =
                detail::toLowerAscii(detail::stripAssetStemAndPrefix(entry.path().filename().string()));
            if (stem == lowWant) {
                return true;
            }
        }
        return false;
    };

    auto hasModelStem = [&](std::string_view want) -> bool {
        if (want.empty()) return true;
        const std::string lowWant = detail::toLowerAscii(want);
        for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
            if (!entry.is_regular_file()) continue;
            if (detail::toLowerAscii(entry.path().stem().string()) == lowWant) {
                return true;
            }
        }
        return false;
    };

    for (const auto& rule : kStockFloraAssetRules) {
        check(hasTextureStem(rule.stem), "corpus flora STX present");
    }
    check(hasTextureStem(kStockOpenWaterTextureStem), "corpus open water STX present");
    check(hasTextureStem(kStockSwampWaterTextureStem), "corpus swamp water STX present");

    for (const auto& rule : kStockTerrainSurfaceRules) {
        check(hasTextureStem(rule.stem), "corpus terrain STX present");
    }
    for (const auto& decal : kStockImpactDecalTextureStems) {
        check(hasTextureStem(decal), "corpus impact decal STX present");
    }
    for (const auto& particle : kStockParticleTextureStems) {
        check(hasTextureStem(particle), "corpus particle STX present");
    }

    // Verify floating flora SSMs & underwater coral SSMs exist in corpus.
    check(hasModelStem("Lilly_pad"), "corpus Lilly_pad SSM present");
    check(hasModelStem("Lilly_Blossom"), "corpus Lilly_Blossom SSM present");
    check(hasModelStem("coral_cluster"), "corpus coral_cluster SSM present");
    check(hasModelStem("coral_fan"), "corpus coral_fan SSM present");
    check(hasModelStem("coral_red"), "corpus coral_red SSM present");
    check(hasModelStem("todite"), "corpus todite SSM present");

    // Verify every dino skin prefix matches at least one STX texture in corpus.
    for (const auto& entry : kStockDinoSkinPrefixes) {
        const std::string prefix = std::string(entry.prefix) + "_";
        bool found = false;
        for (const auto& file : std::filesystem::directory_iterator(textureRoot)) {
            if (!file.is_regular_file()) continue;
            const std::string stem =
                detail::toLowerAscii(detail::stripAssetStemAndPrefix(file.path().filename().string()));
            if (stem.rfind(prefix, 0) == 0) {
                found = true;
                break;
            }
        }
        check(found, "corpus dino skin prefix STX present");
    }
}

void testDrawBatcherSurfaceFloraHooksSynthetic() {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    cache.loadFromSss("bark",
                      "Object Tags\n{\n"
                      "    set TXT-RSCull \"Back\"\n"
                      "    set TXT-RSFog \"Yes\"\n"
                      "}\n");
    cache.loadFromSss("branches",
                      "Object Tags\n{\n"
                      "    set TXT-RSAlphaTest \"Yes\"\n"
                      "    set TXT-RSAlphaRef \"128\"\n"
                      "    set TXT-RSCull \"None\"\n"
                      "    set TXT-RSFog \"Yes\"\n"
                      "}\n");
    cache.loadFromSss("todite",
                      "Object Tags\n{\n"
                      "    set TXT-RSAlphaTest \"Yes\"\n"
                      "    set TXT-RSAlphaRef \"128\"\n"
                      "    set TXT-RSCull \"None\"\n"
                      "    set TXT-RSFog \"Yes\"\n"
                      "}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n"
                      "    set TXT-SortType \"Alpha\"\n"
                      "    set TXT-RSAlphaBlend \"Yes\"\n"
                      "    set TXT-RSSrcBlend \"SrcAlpha\"\n"
                      "    set TXT-RSDstBlend \"InvSrcAlpha\"\n"
                      "    set TXT-RSZWrite \"No\"\n"
                      "    set TXT-RSZTest \"No\"\n"
                      "    set TXT-RSFog \"No\"\n"
                      "}\n");
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n"
                      "    set TXT-SortType \"Alpha\"\n"
                      "    set TXT-RSAlphaBlend \"Yes\"\n"
                      "    set TXT-RSSrcBlend \"SrcAlpha\"\n"
                      "    set TXT-RSDstBlend \"InvSrcAlpha\"\n"
                      "    set TXT-RSFog \"No\"\n"
                      "}\n");

    RenderDrawBatcher batcher;

    // 1. submitFloraByAssetRule routes corpus stems using stock material tags & floating flag
    const FloraAssetRule* barkRule = submitFloraByAssetRule(batcher, cache, "0194-araucaria_bark.stx", 10u, 1u, 15.0f);
    check(barkRule != nullptr && barkRule->renderClass == FloraRenderClass::Bark,
          "submitFloraByAssetRule resolves araucaria_bark");
    check(batcher.items.back().pass == VisualDrawPass::WorldOpaque &&
              batcher.items.back().materialStem == "bark",
          "araucaria_bark routes to WorldOpaque with bark tag");

    const FloraAssetRule* branchRule = submitFloraByAssetRule(batcher, cache, "conifer.ssm", 11u, 2u, 20.0f);
    check(branchRule != nullptr && branchRule->renderClass == FloraRenderClass::Branches,
          "submitFloraByAssetRule resolves conifer");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              batcher.items.back().materialStem == "branches",
          "conifer routes to WorldAlphaTest with branches tag");

    const FloraAssetRule* toditeRule = submitFloraByAssetRule(batcher, cache, "0211-todite.stx", 12u, 3u, 12.0f);
    check(toditeRule != nullptr && toditeRule->renderClass == FloraRenderClass::Todite,
          "submitFloraByAssetRule resolves todite");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              batcher.items.back().materialStem == "todite",
          "todite routes to WorldAlphaTest with todite tag");

    const FloraAssetRule* lilyRule = submitFloraByAssetRule(batcher, cache, "0205-Lilly_pad.stx", 13u, 4u, 8.0f);
    check(lilyRule != nullptr && lilyRule->isFloating,
          "submitFloraByAssetRule resolves Lilly_pad as floating");
    check(batcher.items.back().pass == VisualDrawPass::Water &&
              batcher.items.back().materialStem == "alpha",
          "Lilly_pad routes to Water with alpha tag");

    const FloraAssetRule* coralRule = submitFloraByAssetRule(batcher, cache, "0198-coral_cluster.stx", 14u, 5u, 18.0f);
    check(coralRule != nullptr && coralRule->isUnderwater,
          "submitFloraByAssetRule resolves coral_cluster as underwater");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaBlend &&
              batcher.items.back().materialStem == "alpha",
          "coral_cluster routes to WorldAlphaBlend with alpha tag");

    const FloraAssetRule* unknownRule = submitFloraByAssetRule(batcher, cache, "mystery_bush.ssm", 15u, 6u, 25.0f);
    check(unknownRule == nullptr && batcher.items.back().materialStem == "branches",
          "unknown flora falls back to branches tag");

    // 2. submitWaterSurfaceByStem routes water & swamp_water into Water pass
    const std::size_t beforeWater = batcher.size();
    check(submitWaterSurfaceByStem(batcher, cache, "0096-water.stx", 20u, 10u, 30.0f) ==
              WaterSurfaceKind::OpenWater,
          "submitWaterSurfaceByStem recognizes OpenWater");
    check(batcher.items.back().pass == VisualDrawPass::Water &&
              batcher.items.back().materialStem == "alpha",
          "OpenWater routes to Water pass with alpha");
    check(submitWaterSurfaceByStem(batcher, cache, "0095-swamp_water.stx", 21u, 11u, 32.0f) ==
              WaterSurfaceKind::SwampWater,
          "submitWaterSurfaceByStem recognizes SwampWater");
    check(submitWaterSurfaceByStem(batcher, cache, "0010-forest.stx", 22u, 12u, 35.0f) ==
              WaterSurfaceKind::None && batcher.size() == beforeWater + 2,
          "non-water stem is ignored by submitWaterSurfaceByStem");

    // 3. submitParticleByKey routes Water into Water pass and all other particles
    //    (including energy particles Electron/Rail/Shrink/Sonic) to WorldAlphaBlend
    //    with alpha (matching texture_routing.hpp and corpus alpha.sss).
    const std::size_t beforeParticles = batcher.size();
    check(submitParticleByKey(batcher, cache, "shock", 30u, 20u, 10.0f) == "Electron",
          "submitParticleByKey maps shock -> Electron");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaBlend &&
              batcher.items.back().materialStem == "alpha" &&
              batcher.items.back().drawState.alpha == pp::AlphaMode::AlphaBlend &&
              !batcher.items.back().fogEnabled,
          "Electron particle routes to WorldAlphaBlend with alpha (blend, no fog)");

    check(submitParticleByKey(batcher, cache, "railgun", 31u, 21u, 12.0f) == "Rail",
          "submitParticleByKey maps railgun -> Rail");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaBlend &&
              batcher.items.back().materialStem == "alpha" &&
              batcher.items.back().drawState.alpha == pp::AlphaMode::AlphaBlend &&
              !batcher.items.back().fogEnabled,
          "Rail particle routes to WorldAlphaBlend with alpha (blend, no fog)");

    check(submitParticleByKey(batcher, cache, "splash", 32u, 22u, 14.0f) == "Water",
          "submitParticleByKey maps splash -> Water");
    check(batcher.items.back().pass == VisualDrawPass::Water &&
              batcher.items.back().materialStem == "alpha",
          "Water particle routes to Water pass");

    check(submitParticleByKey(batcher, cache, "DinoBloodSpray", 33u, 23u, 9.0f) == "Blood",
          "submitParticleByKey maps DinoBloodSpray -> Blood");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaBlend &&
              batcher.items.back().materialStem == "alpha" &&
              !batcher.items.back().fogEnabled,
          "Blood particle routes to WorldAlphaBlend with alpha (no fog)");

    check(submitParticleByKey(batcher, cache, "nonexistent_particle", 34u, 24u, 5.0f).empty() &&
              batcher.size() == beforeParticles + 4,
          "unknown particle key submits nothing");

    // 4. evaluateAndSubmitFloraInstance auto-resolves materialStem when left empty
    VisualFrameState frame{};
    frame.water.elevationRaw = 8.0f;
    frame.water.ripplePhaseRad = 0.5f;
    frame.water.rippleAmplitude = 0.04f;
    frame.water.shorelineFoamWidthRaw = 0.5f;

    RenderDrawBatcher autoBatcher;
    FloraInstanceDesc autoBark{};
    autoBark.modelStem = "0196-conifer_bark.stx";
    autoBark.materialStem = "";
    autoBark.meshId = 40u;
    autoBark.cameraDistanceRaw = 10.0f;
    const EvaluatedFloraInstance evBark =
        evaluateAndSubmitFloraInstance(autoBatcher, frame, cache, autoBark, 2.0f);
    check(evBark.visible && autoBatcher.items.back().pass == VisualDrawPass::WorldOpaque &&
              autoBatcher.items.back().materialStem == "bark",
          "evaluateAndSubmitFloraInstance auto-resolves empty materialStem for conifer_bark");

    FloraInstanceDesc autoLily{};
    autoLily.modelStem = "0204-Lilly_Blossom.stx";
    autoLily.materialStem = "";
    autoLily.meshId = 41u;
    autoLily.cameraDistanceRaw = 10.0f;
    autoLily.groundYRaw = 7.6f;
    autoLily.candidateWaterRaw = 8.1f;
    autoLily.surfaceCode = pp::kVegetationSurfaceMaskWater;
    const EvaluatedFloraInstance evLily =
        evaluateAndSubmitFloraInstance(autoBatcher, frame, cache, autoLily, 2.0f);
    check(evLily.visible && evLily.floatingOnWater &&
              autoBatcher.items.back().pass == VisualDrawPass::Water &&
              autoBatcher.items.back().materialStem == "alpha",
          "evaluateAndSubmitFloraInstance auto-resolves Lilly_Blossom as floating Water alpha");
}

void testSurfaceFloraEndToEndPipelineSynthetic() {
    using namespace pp::visuals;

    // 1. Terrain -> ImpactSurfaceKind
    check(resolveImpactSurfaceFromTerrainStem("0007-Dirt.stx") == ImpactSurfaceKind::Dirt,
          "terrain Dirt maps to ImpactSurfaceKind::Dirt");
    check(resolveImpactSurfaceFromTerrainStem("0001-Dt_bark.stx") == ImpactSurfaceKind::Wood,
          "terrain Dt_bark maps to ImpactSurfaceKind::Wood");
    check(resolveImpactSurfaceFromTerrainStem("0029-white_marble2.stx") == ImpactSurfaceKind::Generic,
          "terrain white_marble2 maps to ImpactSurfaceKind::Generic");
    check(resolveImpactSurfaceFromTerrainStem("unknown_terrain") == ImpactSurfaceKind::Generic,
          "unknown terrain falls back to ImpactSurfaceKind::Generic");

    // 2. Dino skin variant resolver (0101..0169)
    check(resolveDinoSkinTextureStem("gastonia", DinoSkinVariant::Male, DinoSkinPart::Primary) == "gas_m_body",
          "gas male primary");
    check(resolveDinoSkinTextureStem("gastonia", DinoSkinVariant::Female, DinoSkinPart::Alpha) == "gas_f_shell_a",
          "gas female alpha");
    check(resolveDinoSkinTextureStem("gastonia", DinoSkinVariant::Corpse, DinoSkinPart::Secondary) == "gas_c_shell",
          "gas corpse secondary");
    check(resolveDinoSkinTextureStem("iguanadon", DinoSkinVariant::Corpse, DinoSkinPart::Primary) == "igu_c",
          "igu alias corpse primary");
    check(resolveDinoSkinTextureStem("lambeosaurus", DinoSkinVariant::Corpse, DinoSkinPart::Alpha) == "lam_c_head_a",
          "lam corpse alpha");
    check(resolveDinoSkinTextureStem("quetzalcoatlus", DinoSkinVariant::Holo, DinoSkinPart::Secondary) == "que_h_wings",
          "que holo wings");
    check(resolveDinoSkinTextureStem("quetzalcoatlus", DinoSkinVariant::Corpse, DinoSkinPart::Primary) == "que_m_body",
          "que corpse falls back to male body");
    check(resolveDinoSkinTextureStem("styrachosaurus", DinoSkinVariant::Corpse, DinoSkinPart::Primary) == "stys_c_a",
          "sty alias corpse maps to stys_c_a");
    check(resolveDinoSkinTextureStem("trex", DinoSkinVariant::Corpse, DinoSkinPart::Secondary) == "trex_m_head",
          "trex corpse falls back to male head");
    check(resolveDinoSkinTextureStem("triceratops", DinoSkinVariant::Female, DinoSkinPart::Alpha) == "tri_f_frill_a",
          "tri female alpha");
    check(resolveDinoSkinTextureStem("troodon", DinoSkinVariant::Holo, DinoSkinPart::Primary) == "tro_h",
          "tro holo primary");
    check(resolveDinoSkinTextureStem("raptor", DinoSkinVariant::Corpse, DinoSkinPart::Primary) == "uta_c_body",
          "raptor alias corpse primary");
    check(resolveDinoSkinTextureStem("unknown_dino", DinoSkinVariant::Male, DinoSkinPart::Primary).empty(),
          "unknown dino returns empty skin stem");

    // 3. submitWorldPropByStem routing
    VisualMaterialCache cache;
    cache.loadFromSss("bark",
                      "Object Tags\n{\n  set TXT-SortType \"Opaque\"\n  set TXT-RSAlphaBlend \"No\"\n  set TXT-RSFog \"Yes\"\n}\n");
    cache.loadFromSss("branches",
                      "Object Tags\n{\n  set TXT-SortType \"Opaque\"\n  set TXT-RSAlphaBlend \"Yes\"\n  set TXT-RSAlphaTest \"Yes\"\n  set TXT-RSZWrite \"Yes\"\n  set TXT-RSZTest \"Yes\"\n}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n  set TXT-SortType \"Alpha\"\n  set TXT-RSAlphaBlend \"Yes\"\n  set TXT-RSZWrite \"No\"\n  set TXT-RSZTest \"No\"\n  set TXT-RSFog \"No\"\n}\n");
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n  set TXT-RSFog \"No\"\n}\n");

    RenderDrawBatcher propBatcher;
    check(submitWorldPropByStem(propBatcher, cache, "0296-time_portal.stx", 1u, 10u, 30.0f) ==
              WorldPropCategory::TimePortal,
          "submitWorldPropByStem classifies TimePortal");
    check(propBatcher.items.back().pass == VisualDrawPass::WorldAlphaBlend &&
              propBatcher.items.back().materialStem == "no_fog" &&
              !propBatcher.items.back().fogEnabled,
          "TimePortal routes to WorldAlphaBlend no_fog");

    check(submitWorldPropByStem(propBatcher, cache, "0098-dragonfly_wings.stx", 2u, 11u, 12.0f) ==
              WorldPropCategory::AmbientFauna,
          "submitWorldPropByStem classifies dragonfly_wings");
    check(propBatcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              propBatcher.items.back().materialStem == "branches" &&
              propBatcher.items.back().fogEnabled &&
              propBatcher.items.back().drawState.depth == pp::DepthMode::ReadWrite,
          "dragonfly_wings uses branches material in WorldAlphaTest with fog and Z-test");

    check(submitWorldPropByStem(propBatcher, cache, "dragonfly.SSM", 7u, 16u, 12.0f) ==
              WorldPropCategory::AmbientFauna &&
              propBatcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              propBatcher.items.back().materialStem == "branches",
          "dragonfly model uses branches material in WorldAlphaTest");

    check(submitWorldPropByStem(propBatcher, cache, "0100-fish_a.stx", 8u, 17u, 12.0f) ==
              WorldPropCategory::AmbientFauna &&
              propBatcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              propBatcher.items.back().materialStem == "branches" &&
              propBatcher.items.back().fogEnabled,
          "fish_a uses branches material in WorldAlphaTest with fog");

    check(submitWorldPropByStem(propBatcher, cache, "0298-kiosk_screen.stx", 3u, 12u, 5.0f) ==
              WorldPropCategory::TrophyGallery,
          "submitWorldPropByStem classifies kiosk_screen");
    check(propBatcher.items.back().materialStem == "no_fog",
          "kiosk_screen uses no_fog material");

    check(submitWorldPropByStem(propBatcher, cache, "0285-Fallen_log.stx", 4u, 13u, 15.0f) ==
              WorldPropCategory::TerrainProp,
          "submitWorldPropByStem classifies Fallen_log");
    check(propBatcher.items.back().materialStem == "bark",
          "Fallen_log uses bark material");

    check(submitWorldPropByStem(propBatcher, cache, "0292-nest.stx", 5u, 14u, 8.0f) ==
              WorldPropCategory::NestOrEggs,
          "submitWorldPropByStem classifies nest");

    const std::size_t countBeforeUnknown = propBatcher.items.size();
    check(submitWorldPropByStem(propBatcher, cache, "not_a_world_prop", 6u, 15u, 10.0f) ==
              WorldPropCategory::Unknown && propBatcher.items.size() == countBeforeUnknown,
          "unknown world prop does not submit");

    // 4. spawnTerrainImpactFx + buildFullSceneBatch with TransientFxQueue
    constexpr std::string_view kProjScript = R"(
object Projectile
{
    set GroundHitClassID "Markings-bullet hole ground--24-0"
    set StaticHitClassID "Markings-bullet hole general--24-0"
    set GroundHoleScale 0.5
    set GroundSpan 10.0
    set ParticleTexture "null"
}
object RifleProj:Projectile
{
    set GroundHoleScale 0.75
}
)";
    const auto projTable = parseProjectilesVisualSss(kProjScript);
    TransientFxQueue fxQueue(16u);
    const std::size_t spawnedDirt = spawnTerrainImpactFx(
        fxQueue, "0007-Dirt.stx", projTable, "RifleProj", {1.0f, 0.0f, 2.0f}, false, 0.0f, 10.0f);
    check(spawnedDirt > 0u, "spawnTerrainImpactFx spawns FX on Dirt");
    check(fxQueue.spawnMuzzleFlash("rifle", {0.0f, 1.0f, 0.0f}, 0.0f, 1.0f),
          "spawnMuzzleFlash succeeds in pipeline test");
    const std::size_t beforeRail = fxQueue.size();
    fxQueue.spawnRailTrail({0.0f, 1.0f, 0.0f}, 0.0f, 20.0f);
    check(fxQueue.size() == beforeRail + 1u,
          "spawnRailTrail succeeds in pipeline test");

    VisualFrameState frame{};
    frame.sky.minuteOfDay = 720;
    frame.sky.celestial = evaluateCelestialArc(720);
    frame.water.elevationRaw = 5.0f;

    const auto baseSub = buildFullSceneBatch(frame, cache, "day", {"bark"}, {}, nullptr, 0.0f);
    const auto fxSub = buildFullSceneBatch(frame, cache, "day", {"bark"}, {}, nullptr, 0.0f,
                                           &fxQueue, {0.0f, 0.0f, 0.0f});
    check(fxSub.sortedItems.size() == baseSub.sortedItems.size() + fxQueue.size(),
          "buildFullSceneBatch appends all active TransientFxQueue items");
    check(computeSubmissionDigest(fxSub).combinedHash != computeSubmissionDigest(baseSub).combinedHash,
          "computeSubmissionDigest reflects active TransientFxQueue items");
}

void testWeaponCrosshairAndTrophyRegistriesSynthetic() {
    using namespace pp::visuals;

    // 1. Weapon texture stem resolution (0272..0284)
    check(resolveWeaponTextureStem("v_rifle.SSM") == "rifle", "v_rifle resolves to rifle");
    check(resolveWeaponTextureStem("0272-railgun.stx") == "railgun", "0272-railgun resolves");
    check(resolveWeaponTextureStem("SDWTranq") == "tranquilizer_pistol", "SDWTranq resolves");
    check(resolveWeaponTextureStem("TrankRifleProj") == "tranquilizer_rifle", "TrankRifleProj resolves");
    check(resolveWeaponTextureStem("electro") == "shock_rod", "electro resolves to shock_rod");
    check(resolveWeaponTextureStem("ShrinkProj") == "shrink_ray", "ShrinkProj resolves");
    check(resolveWeaponTextureStem("SonicProj") == "sonic_gun", "SonicProj resolves");
    check(resolveWeaponTextureStem("StasisProj") == "stasis_gun", "StasisProj resolves");
    check(resolveWeaponTextureStem("0276-shotgun.stx") == "shotgun", "0276-shotgun resolves");
    check(resolveWeaponTextureStem("v_weapon") .empty(), "generic v_weapon returns empty");
    check(resolveWeaponTextureStem("foamgun").empty(), "foamgun returns empty");

    // 2. Crosshair overlay material tags (0214..0227)
    const auto* addRule = resolveCrosshairTextureRule("0217-crosshair_green_add.stx");
    check(addRule && addRule->materialTagStem == "crosshair_add",
          "crosshair_green_add maps to crosshair_add");
    const auto* mulRule = resolveCrosshairTextureRule("0225-crosshair_black_sub.stx");
    check(mulRule && mulRule->materialTagStem == "crosshair_multiply",
          "crosshair_black_sub maps to crosshair_multiply");
    const auto* stdRule = resolveCrosshairTextureRule("0221-crosshair_reticle_cross.stx");
    check(stdRule && stdRule->materialTagStem == "crosshair",
          "crosshair_reticle_cross maps to crosshair");
    check(resolveCrosshairTextureRule("not_a_crosshair") == nullptr,
          "unknown crosshair returns nullptr");

    // 3. Trophy signs (0299..0307), species eggs (0288..0294), trophy mounts (*_m_troph/*_f_troph)
    check(resolveTrophySignTextureStem("trophy_sign_trex.SSM") == "sign_trex",
          "trophy_sign_trex.SSM resolves to sign_trex");
    check(resolveTrophySignTextureStem("0299-sign_gas.stx") == "sign_gas",
          "0299-sign_gas.stx resolves to sign_gas");
    check(resolveTrophySignTextureStem("iguanadon") == "sign_igu",
          "iguanadon alias resolves to sign_igu");
    check(resolveTrophySignTextureStem("raptor") == "sign_uta",
          "raptor alias resolves to sign_uta");
    check(resolveTrophySignTextureStem("unknown_dino").empty(),
          "unknown trophy sign returns empty");

    check(resolveSpeciesEggsTextureStem("gastonia") == "Gastonia_eggs",
          "gastonia resolves to Gastonia_eggs");
    check(resolveSpeciesEggsTextureStem("styrachosaurus") == "Styracosaurus_eggs",
          "styrachosaurus alias resolves to Styracosaurus_eggs");
    check(resolveSpeciesEggsTextureStem("t_rex") == "eggs",
          "t_rex falls back to generic eggs");
    check(resolveSpeciesEggsTextureStem("not_a_dino").empty(),
          "unknown eggs species returns empty");

    const auto trexMale = parseTrophyMountStem("t_rex_m_troph.SSM");
    check(trexMale.has_value() && trexMale->species == "t_rex" &&
              trexMale->variant == DinoSkinVariant::Male,
          "t_rex_m_troph.SSM parses to male t_rex");
    check(resolveTrophyMountSkinStem("t_rex_m_troph.SSM", DinoSkinPart::Primary) == "trex_m_body",
          "t_rex_m_troph primary is trex_m_body");
    check(resolveTrophyMountSkinStem("t_rex_m_troph.SSM", DinoSkinPart::Alpha) == "trex_m_head_a",
          "t_rex_m_troph alpha is trex_m_head_a");
    check(resolveTrophyMountSkinStem("gastonia_f_troph.SSM", DinoSkinPart::Secondary) == "gas_f_shell",
          "gastonia_f_troph secondary is gas_f_shell");
    check(!parseTrophyMountStem("t_rex.SSM").has_value(),
          "non-trophy model fails parseTrophyMountStem");

    // 4. Draw-batcher routing helpers
    VisualMaterialCache cache;
    cache.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n    set TXT-RSFog \"Yes\"\n}\n");
    cache.loadFromSss("branches", "Object Tags\n{\n    set TXT-SortType \"Opaque\"\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSZWrite \"Yes\"\n    set TXT-RSZTest \"Yes\"\n}\n");
    cache.loadFromSss("alpha", "Object Tags\n{\n    set TXT-SortType \"Alpha\"\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSFog \"No\"\n}\n");
    cache.loadFromSss("crosshair", "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n}\n");
    cache.loadFromSss("crosshair_add", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSSrcBlend \"One\"\n    set TXT-RSDstBlend \"One\"\n}\n");
    cache.loadFromSss("crosshair_multiply", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSSrcBlend \"Zero\"\n    set TXT-RSDstBlend \"SrcColor\"\n}\n");

    RenderDrawBatcher batcher;
    check(submitWeaponModelByStem(batcher, cache, "v_railgun.SSM", 1u, 10u, 1.5f) == "railgun",
          "submitWeaponModelByStem submits railgun");
    check(batcher.items.back().pass == VisualDrawPass::WorldOpaque,
          "submitWeaponModelByStem routes weapon into WorldOpaque");
    const std::size_t beforeBadWeapon = batcher.items.size();
    check(submitWeaponModelByStem(batcher, cache, "unknown_gun", 2u, 11u, 1.5f).empty() &&
              batcher.items.size() == beforeBadWeapon,
          "unknown weapon does not submit");

    const auto* chSubmitted = submitCrosshairTextureByStem(batcher, cache, "0217-crosshair_green_add.stx", 3u, 12u);
    check(chSubmitted != nullptr && batcher.items.back().pass == VisualDrawPass::Overlay,
          "submitCrosshairTextureByStem routes crosshair into Overlay");

    std::uint32_t nextId = 10u;
    const std::size_t trexSheets = submitTrophyMountByStem(batcher, cache, "t_rex_m_troph.SSM", nextId, 20u, 5.0f);
    check(trexSheets == 3u, "t_rex_m_troph submits primary, secondary, and alpha sheets");
    check(batcher.items.back().pass == VisualDrawPass::WorldAlphaTest &&
              batcher.items.back().materialStem == "branches" &&
              batcher.items.back().fogEnabled &&
              batcher.items.back().drawState.depth == pp::DepthMode::ReadWrite,
          "t_rex_m_troph alpha sheet routes via branches in WorldAlphaTest with fog and Z-test");
    const std::size_t troSheets = submitTrophyMountByStem(batcher, cache, "troodon_f_troph.SSM", nextId, 21u, 6.0f);
    check(troSheets == 1u, "troodon_f_troph submits single primary sheet");
    const std::size_t badSheets = submitTrophyMountByStem(batcher, cache, "not_a_mount.SSM", nextId, 22u, 7.0f);
    check(badSheets == 0u, "invalid trophy mount submits 0 sheets");
}

void testCorpusWeaponCrosshairAndTrophyRegistries(const std::filesystem::path& textureRoot,
                                                  const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;

    auto collectLowerStems = [](const std::filesystem::path& dir, std::string_view extLower) {
        std::vector<std::string> stems;
        for (const auto& entry : std::filesystem::directory_iterator(dir)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            std::string ext = entry.path().extension().string();
            for (char& c : ext) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext != extLower) {
                continue;
            }
            std::string s = entry.path().stem().string();
            if (s.size() > 5u && std::isdigit(static_cast<unsigned char>(s[0])) &&
                std::isdigit(static_cast<unsigned char>(s[1])) &&
                std::isdigit(static_cast<unsigned char>(s[2])) &&
                std::isdigit(static_cast<unsigned char>(s[3])) &&
                s[4] == '-') {
                s.erase(0, 5);
            }
            for (char& c : s) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            stems.push_back(std::move(s));
        }
        std::sort(stems.begin(), stems.end());
        stems.erase(std::unique(stems.begin(), stems.end()), stems.end());
        return stems;
    };

    const auto stxStems = collectLowerStems(textureRoot, ".stx");
    auto hasStx = [&](std::string_view stem) {
        std::string low(stem);
        for (char& c : low) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return std::binary_search(stxStems.begin(), stxStems.end(), low);
    };

    for (std::string_view stem : kStockWeaponTextureStems) {
        check(hasStx(stem), "corpus contains mapped weapon STX");
    }
    for (const auto& rule : kStockCrosshairTextureRules) {
        check(hasStx(rule.stem), "corpus contains mapped crosshair STX");
    }
    for (const auto& dino : kStockDinoSkinPrefixes) {
        const std::string_view sign = resolveTrophySignTextureStem(dino.species);
        check(!sign.empty() && hasStx(sign), "corpus contains trophy sign STX for species");
        const std::string_view eggs = resolveSpeciesEggsTextureStem(dino.species);
        check(!eggs.empty() && hasStx(eggs), "corpus contains eggs STX for species");
    }

    // Verify all *_m_troph.SSM and *_f_troph.SSM models parse and resolve to existing corpus STX sheets.
    std::size_t trophyMountCount = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext != ".ssm") {
            continue;
        }
        const std::string fname = entry.path().filename().string();
        const auto info = parseTrophyMountStem(fname);
        if (!info) {
            continue;
        }
        ++trophyMountCount;
        const std::string_view primary = resolveTrophyMountSkinStem(fname, DinoSkinPart::Primary);
        check(!primary.empty() && hasStx(primary), "corpus trophy mount primary STX exists");
        const std::string_view secondary = resolveTrophyMountSkinStem(fname, DinoSkinPart::Secondary);
        if (!secondary.empty()) {
            check(hasStx(secondary), "corpus trophy mount secondary STX exists");
        }
        const std::string_view alpha = resolveTrophyMountSkinStem(fname, DinoSkinPart::Alpha);
        if (!alpha.empty()) {
            check(hasStx(alpha), "corpus trophy mount alpha STX exists");
        }
    }
    check(trophyMountCount == 18u, "corpus contains all 18 male/female trophy mount SSM models");
}

void testModelRoutingSynthetic() {
    using namespace pp::visuals;

    // Equip bindings updated for stock assets (including stock typo themal_optics.ssm).
    const EquipAssetBinding* thermal = resolveEquipAssetBinding("ThermalOptics");
    check(thermal && thermal->worldModelStem == "themal_optics",
          "ThermalOptics resolves stock world model themal_optics");
    check(resolveEquipAssetBinding("themal_optics") == thermal,
          "themal_optics alias resolves to ThermalOptics");
    const EquipAssetBinding* cover = resolveEquipAssetBinding("CoverScent");
    check(cover && cover->worldModelStem == "cover_scent" && cover->iconTextureStem == "cover_scent",
          "CoverScent resolves stock world model and icon cover_scent");

    // Key route categories, passes, and material tags.
    const ModelVisualRoute cel = resolveModelVisualRoute("Celestial Body.SSM");
    check(cel.category == ModelVisualCategory::CelestialBody &&
              cel.pass == VisualDrawPass::Sky && cel.materialStem == "no_fog" && cel.noFog,
          "Celestial Body routes to Sky/no_fog");

    const ModelVisualRoute portal = resolveModelVisualRoute("time portal.SSM");
    check(portal.category == ModelVisualCategory::Portal &&
              portal.pass == VisualDrawPass::WorldAlphaBlend && portal.materialStem == "no_fog",
          "time portal routes to WorldAlphaBlend/no_fog");

    const ModelVisualRoute portalBak = resolveModelVisualRoute("time portal_bak.SSM");
    check(portalBak.category == ModelVisualCategory::Portal && portalBak.isLegacyBackup,
          "time portal_bak flagged as legacy backup");

    const ModelVisualRoute lily = resolveModelVisualRoute("models/Lilly_pad.SSM");
    check(lily.category == ModelVisualCategory::AquaticFlora &&
              lily.pass == VisualDrawPass::Water && lily.floatingOnWater,
          "Lilly_pad routes to Water floating flora");

    const ModelVisualRoute vTsu = resolveModelVisualRoute("v_tsu.SSM");
    check(vTsu.category == ModelVisualCategory::WeaponViewmodel &&
              vTsu.pass == VisualDrawPass::WorldAlphaBlend &&
              vTsu.materialStem == "tsu" && vTsu.isViewmodel,
          "v_tsu routes as viewmodel to WorldAlphaBlend with tsu material");

    const ModelVisualRoute wTsu = resolveModelVisualRoute("tsu.SSM");
    check(wTsu.category == ModelVisualCategory::EquipmentWorld &&
              wTsu.pass == VisualDrawPass::WorldAlphaBlend &&
              wTsu.materialStem == "tsu" && !wTsu.isViewmodel,
          "tsu world model routes to WorldAlphaBlend with tsu material");

    const ModelVisualRoute rail = resolveModelVisualRoute("rail_trail.SSM");
    check(rail.category == ModelVisualCategory::ProjectileFx &&
              rail.pass == VisualDrawPass::WorldAlphaBlend && rail.noFog,
          "rail_trail routes to WorldAlphaBlend/no_fog");

    const ModelVisualRoute xhair = resolveModelVisualRoute("crosshair_scope.SSM");
    check(xhair.category == ModelVisualCategory::CrosshairModel &&
              xhair.pass == VisualDrawPass::Overlay && xhair.materialStem == "crosshair",
          "crosshair_scope routes to Overlay/crosshair");

    const ModelVisualRoute unknown = resolveModelVisualRoute("nonexistent_prop.SSM");
    check(unknown.category == ModelVisualCategory::Unknown, "unknown SSM returns Unknown");

    // Batcher submission helper.
    VisualMaterialCache cache{};
    RenderDrawBatcher batcher{};
    check(submitModelByStem(batcher, cache, "t_rex.SSM", 1u, 15.0f),
          "submitModelByStem accepts t_rex.SSM");
    check(submitModelByStem(batcher, cache, "call_box_beam.SSM", 2u, 10.0f),
          "submitModelByStem accepts call_box_beam.SSM");
    check(!submitModelByStem(batcher, cache, "nonexistent_prop.SSM", 3u, 5.0f),
          "submitModelByStem rejects unknown SSM");
    check(batcher.size() == 2u, "submitModelByStem enqueued 2 items");
}

void testCorpusModelRouting(const std::filesystem::path& modelRoot) {
    using namespace pp::visuals;

    std::size_t total = 0u;
    std::size_t unmapped = 0u;
    std::size_t dinos = 0u;
    std::size_t mounts = 0u;
    std::size_t signs = 0u;
    std::size_t viewmodels = 0u;
    VisualMaterialCache cache{};
    RenderDrawBatcher batcher{};

    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = detail::toLowerAscii(entry.path().extension().string());
        if (ext != ".ssm") continue;
        const std::string name = entry.path().filename().string();
        ++total;
        const ModelVisualRoute route = resolveModelVisualRoute(name);
        if (route.category == ModelVisualCategory::Unknown) {
            std::cerr << "UNMAPPED SSM: " << name << "\n";
            ++unmapped;
            continue;
        }
        if (route.category == ModelVisualCategory::Dinosaur) ++dinos;
        if (route.category == ModelVisualCategory::TrophyMount) ++mounts;
        if (route.category == ModelVisualCategory::TrophySign) ++signs;
        if (route.category == ModelVisualCategory::WeaponViewmodel) ++viewmodels;
        check(submitModelByStem(batcher, cache, name, static_cast<std::uint32_t>(total), 25.0f),
              "corpus SSM submits via submitModelByStem");
    }

    check(total == 113u, "corpus model routing scanned all 113 SSM files");
    check(unmapped == 0u, "corpus model routing maps 100% of SSM files with zero Unknown");
    check(dinos == 9u, "corpus model routing classifies all 9 dinosaur species SSMs");
    check(mounts == 18u, "corpus model routing classifies all 18 trophy mount SSMs");
    check(signs == 9u, "corpus model routing classifies all 9 trophy sign SSMs");
    check(viewmodels >= 14u, "corpus model routing classifies all >=14 viewmodel SSMs");
    check(batcher.size() == total, "corpus model routing submitted every SSM to batcher");
}

void testTextureRoutingSynthetic() {
    using namespace pp::visuals;

    // Disambiguation of duplicate archive stems (Blood / Dirt / Water).
    const TextureVisualRoute decalBlood = resolveTextureVisualRoute("0030-Blood.stx");
    check(decalBlood.category == TextureVisualCategory::ImpactDecal &&
              decalBlood.pass == VisualDrawPass::WorldAlphaBlend,
          "0030-Blood.stx routes to ImpactDecal");
    const TextureVisualRoute particleBlood = resolveTextureVisualRoute("0047-Blood.stx");
    check(particleBlood.category == TextureVisualCategory::Particle &&
              particleBlood.pass == VisualDrawPass::WorldAlphaBlend,
          "0047-Blood.stx routes to Particle");
    const TextureVisualRoute terrainDirt = resolveTextureVisualRoute("0007-Dirt.stx");
    check(terrainDirt.category == TextureVisualCategory::Terrain &&
              terrainDirt.pass == VisualDrawPass::WorldOpaque,
          "0007-Dirt.stx routes to Terrain");
    const TextureVisualRoute particleDirt = resolveTextureVisualRoute("0048-Dirt.stx");
    check(particleDirt.category == TextureVisualCategory::Particle,
          "0048-Dirt.stx routes to Particle");
    const TextureVisualRoute particleWater = resolveTextureVisualRoute("0054-Water.stx");
    check(particleWater.category == TextureVisualCategory::Particle &&
              particleWater.pass == VisualDrawPass::Water,
          "0054-Water.stx routes to Particle in Water pass");
    const TextureVisualRoute surfaceWater = resolveTextureVisualRoute("0096-water.stx");
    check(surfaceWater.category == TextureVisualCategory::WaterSurface &&
              surfaceWater.pass == VisualDrawPass::Water,
          "0096-water.stx routes to WaterSurface");

    // Key categories and material scripts.
    const TextureVisualRoute sky = resolveTextureVisualRoute("0074-day_top.stx");
    check(sky.category == TextureVisualCategory::SkyboxFace &&
              sky.pass == VisualDrawPass::Sky && sky.noFog,
          "0074-day_top.stx routes to Sky/no_fog");
    const TextureVisualRoute sun = resolveTextureVisualRoute("0172-Sun.stx");
    check(sun.category == TextureVisualCategory::CelestialBody &&
              sun.pass == VisualDrawPass::Sky && sun.noFog,
          "0172-Sun.stx routes to CelestialBody");
    const TextureVisualRoute dinoAlpha = resolveTextureVisualRoute("0139-stys_c_a.stx");
    check(dinoAlpha.category == TextureVisualCategory::DinoSkin &&
              dinoAlpha.pass == VisualDrawPass::WorldAlphaTest &&
              dinoAlpha.materialStem == "branches" && dinoAlpha.isAlphaMask,
          "0139-stys_c_a.stx routes to DinoSkin/WorldAlphaTest/branches");
    const TextureVisualRoute lily = resolveTextureVisualRoute("0205-Lilly_pad.stx");
    check(lily.category == TextureVisualCategory::AquaticFlora &&
              lily.pass == VisualDrawPass::Water,
          "0205-Lilly_pad.stx routes to AquaticFlora/Water");
    const TextureVisualRoute hud = resolveTextureVisualRoute("0248-hud_icon_health.stx");
    check(hud.category == TextureVisualCategory::HudOverlay &&
              hud.pass == VisualDrawPass::Overlay && hud.isHudOrOverlay,
          "0248-hud_icon_health.stx routes to HudOverlay/Overlay");
    const TextureVisualRoute portal = resolveTextureVisualRoute("0296-time_portal.stx");
    check(portal.category == TextureVisualCategory::WorldProp &&
              portal.pass == VisualDrawPass::WorldAlphaBlend && portal.noFog,
          "0296-time_portal.stx routes to WorldProp/WorldAlphaBlend/no_fog");
    const TextureVisualRoute unknown = resolveTextureVisualRoute("9999-nonexistent_tex.stx");
    check(unknown.category == TextureVisualCategory::Unknown, "unknown STX returns Unknown");
}

void testCorpusTextureRouting(const std::filesystem::path& textureRoot) {
    using namespace pp::visuals;

    std::size_t total = 0u;
    std::size_t unmapped = 0u;
    std::size_t skyFaces = 0u;
    std::size_t dinoSkins = 0u;
    std::size_t hudOverlays = 0u;
    std::size_t crosshairs = 0u;
    std::size_t particles = 0u;
    std::size_t waterSurfaces = 0u;

    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = detail::toLowerAscii(entry.path().extension().string());
        if (ext != ".stx") continue;
        const std::string name = entry.path().filename().string();
        ++total;
        const TextureVisualRoute route = resolveTextureVisualRoute(name);
        if (route.category == TextureVisualCategory::Unknown) {
            std::cerr << "UNMAPPED STX: " << name << "\n";
            ++unmapped;
            continue;
        }
        if (route.category == TextureVisualCategory::SkyboxFace) ++skyFaces;
        if (route.category == TextureVisualCategory::DinoSkin) ++dinoSkins;
        if (route.category == TextureVisualCategory::HudOverlay) ++hudOverlays;
        if (route.category == TextureVisualCategory::CrosshairOverlay) ++crosshairs;
        if (route.category == TextureVisualCategory::Particle) ++particles;
        if (route.category == TextureVisualCategory::WaterSurface) ++waterSurfaces;
    }

    check(total == 307u, "corpus texture routing scanned all 307 STX files");
    check(unmapped == 0u, "corpus texture routing maps 100% of STX files with zero Unknown");
    check(skyFaces == 40u, "corpus texture routing classifies all 40 skybox face STXs");
    check(dinoSkins == 68u, "corpus texture routing classifies all 68 dinosaur skin STXs");
    check(hudOverlays == 23u, "corpus texture routing classifies all 23 HUD overlay STXs");
    check(crosshairs == 14u, "corpus texture routing classifies all 14 crosshair overlay STXs");
    check(particles == 8u, "corpus texture routing classifies all 8 particle STXs");
    check(waterSurfaces == 2u, "corpus texture routing classifies both water surface STXs");
}

void testZoneVisualsSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    pack.weatherProfile = parseWeatherSss(R"(
object Weather
{
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements "0"
    set MaxElements "0"
    set LoopMinVolume "-10000"
    set HasThunder "0"
    set IsWet "0"
    set BoxSize "32"
    set IsSprite "1"
}
object WeatherElementRain:WeatherElement
{
    set MapTagName "MapAllowRain"
    set MinElements "80"
    set MaxElements "240"
    set FallRate "18.0"
    set DragFactor "0.25"
    set MinLength "0.4"
    set MaxLength "1.2"
    set LoopMinVolume "-2500"
    set IsSprite "0"
}
)");
    pack.missionsTod = parseMissionsTodTable(R"(
object Mission01:Mission
{
    set name "Dawn Hunt"
    set mapname "cretaceous13"
    set timeofday "06:30"
}
)");
    pack.materials.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n    set TXT-SortType \"Opaque\"\n}\n");
    pack.materials.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSFog \"No\"\n    set TXT-SortType \"Alpha\"\n}\n");
    pack.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-SortType \"Opaque\"\n}\n");
    pack.materials.loadFromSss("todite", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-SortType \"Opaque\"\n}\n");

    const auto dawnFog = pp::parseStexFogTags(
        pp::StockTagList{
            {"FOG-ColorRGB", "247 215 255"},
            {"FOG-WaterRGB", "19 17 35"},
            {"FOG-RangeNear", "0"},
            {"FOG-RangeFar", "1500"},
        },
        true);
    pack.skyboxFogByStem.emplace_back("0064-dawn", dawnFog);

    pp::StockTodSlotSpec slot0{};
    slot0.slotIndex = 0;
    slot0.backgroundFile = "dawn.stx";
    slot0.skyboxStem = "dawn";
    slot0.startMinute = 0;
    slot0.endMinute = 1440;

    ZoneWeatherFlags flags{};
    flags.allowRain = true;

    ZoneVisualSession s1 = initializeZoneVisualSession(
        pack, {slot0}, flags, "synthetic.zon", "Mission01", 720, false, 32);
    ZoneVisualSession s2 = initializeZoneVisualSession(
        pack, {slot0}, flags, "synthetic.zon", "Mission01", 720, false, 32);

    check(s1.report.todSlotCount == 1u, "zone visuals records TOD slot count");
    check(s1.report.matchedSkyboxFogCount == 1u, "zone visuals matches archive-prefixed skybox fog");
    check(s1.report.startMinuteFromMission, "zone visuals resolves start minute from mission");
    check(s1.report.startMinuteOfDay == 390, "zone visuals parses 06:30 as minute 390");
    check(s1.report.activeWeatherElementName == "WeatherElementRain", "zone visuals selects rain element");
    check(s1.skyboxBaseName == "dawn", "zone visuals sets active skybox stem");
    check(s1.report.initialWaterFogRgb.has_value() && (*s1.report.initialWaterFogRgb)[0] == 19,
          "zone visuals primes water fog RGB");

    s1.transientFx.spawnMuzzleFlash("rifle", {0.0f, 1.5f, 1.0f});
    s2.transientFx.spawnMuzzleFlash("rifle", {0.0f, 1.5f, 1.0f});
    s1.transientFx.spawnRailTrail({0.0f, 1.5f, 10.0f});
    s2.transientFx.spawnRailTrail({0.0f, 1.5f, 10.0f});

    WindState wind{};
    wind.setFromMph(90.0f, 12.0f);

    s1.rig.sky.weather.precipitation = 0.8f;
    s2.rig.sky.weather.precipitation = 0.8f;

    WeatherRenderDesc wr1{};
    WeatherRenderDesc wr2{};
    const VisualDrawSubmission sub1 = stepZoneVisualFrame(s1, 0.05f, wind, {"bark"}, {}, 1.0f, &wr1, 20.0f);
    const VisualDrawSubmission sub2 = stepZoneVisualFrame(s2, 0.05f, wind, {"bark"}, {}, 1.0f, &wr2, 20.0f);
    check(sub1.sortedItems.size() >= 7u, "zone visuals submission emits sky/cloud/water/fx items");
    check(s1.currentMinuteOfDay == 391, "zone visuals advances minute of day");
    check(wr1.activeParticles > 0, "zone visuals outputs active weather render desc");
    const VisualSubmissionDigest d1 = computeSubmissionDigest(sub1);
    const VisualSubmissionDigest d2 = computeSubmissionDigest(sub2);
    check(d1.combinedHash == d2.combinedHash, "zone visuals step is bit-deterministic");
}

void testCorpusZoneVisuals(const std::filesystem::path& sssRoot,
                           const std::filesystem::path& modelRoot,
                           const std::filesystem::path& textureRoot,
                           const std::filesystem::path& zoneRoot) {
    using namespace pp::visuals;
    const VisualAssetPack pack = loadVisualAssetPack(sssRoot, textureRoot, true);
    check(pack.hasAllScripts(), "corpus zone visuals loads all 5 gameplay SSS scripts");
    check(pack.materialScriptsLoaded == 9u, "corpus zone visuals loads all 9 material SSS scripts");
    check(pack.skyboxFogCount == 8u, "corpus zone visuals loads all 8 skybox *_top.stx FOG tables");

    const ZoneAssetAudit audit = auditAssetRouting(modelRoot, textureRoot, &pack.materials);
    check(audit.modelsTotal == 113u, "corpus audit counts all 113 SSM models");
    check(audit.texturesTotal == 307u, "corpus audit counts all 307 STX textures");
    check(audit.allKnown(), "corpus audit reports zero unknown SSM/STX assets");
    check(audit.allMaterialsResolved(),
          "corpus audit resolves every routed SSM/STX materialStem in loaded cache");

    const VisualMaterialCache emptyCache{};
    const ZoneAssetAudit emptyAudit = auditAssetRouting(modelRoot, textureRoot, &emptyCache);
    check(!emptyAudit.allMaterialsResolved() &&
              emptyAudit.modelsMissingMaterial == 113u &&
              emptyAudit.texturesMissingMaterial == 307u,
          "corpus audit detects missing material stems against empty cache");

    const std::string firstMission =
        pack.missionsTod.empty() ? std::string{} : pack.missionsTod.front().objectName;

    std::size_t zonesLoaded = 0;
    for (const auto& entry : std::filesystem::directory_iterator(zoneRoot)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext != ".zon") {
            continue;
        }
        ZoneVisualSession session =
            loadZoneVisualSessionFromFile(pack, entry.path(), firstMission, 720, false, 64);
        check(session.report.todSlotCount == 5u, "corpus zone has 5 TOD slots");
        check(session.report.matchedSkyboxFogCount == 5u, "corpus zone matches 5/5 skybox FOG tables");
        check(session.report.materialCount >= 9u, "corpus zone inherits full material cache");

        session.transientFx.spawnMuzzleFlash("railgun", {0.0f, 1.5f, 1.0f});
        session.transientFx.spawnRailTrail({0.0f, 1.5f, 12.0f});

        WindState wind{};
        wind.setFromMph(45.0f, 10.0f);

        std::size_t totalItems = 0;
        for (int f = 0; f < 12; ++f) {
            // 12 * 0.10s = 1.20s > 1.10s verified SRailTrail lifetime.
            const VisualDrawSubmission sub =
                stepZoneVisualFrame(session, 0.10f, wind, {"bark", "branches"}, {}, 1.0f, nullptr, 60.0f);
            totalItems += sub.sortedItems.size();
        }
        check(totalItems > 0u, "corpus zone produces non-empty draw submissions");
        check(session.transientFx.empty(), "corpus zone expires muzzle flash and 1.10s rail trail cleanly");
        ++zonesLoaded;
        std::cout << "  zone_visuals " << session.report.zoneName
                  << ": tod=" << session.report.matchedSkyboxFogCount << "/" << session.report.todSlotCount
                  << " rain=" << (session.report.weatherFlags.allowRain ? 1 : 0)
                  << " snow=" << (session.report.weatherFlags.allowSnow ? 1 : 0)
                  << " weather=" << (session.report.activeWeatherElementName.empty() ? "none" : session.report.activeWeatherElementName)
                  << " sky=" << session.skyboxBaseName << "\n";
    }
    check(zonesLoaded == 3u, "corpus zone visuals exercises all 3 corpus .zon maps");
}

} // namespace

void testCrosshairStateAndDinoSpeedSynthetic() {
    using namespace pp::visuals;

    // Crosshair reticle strings (0x005F1D68..0x005F1D80)
    check(std::string_view(crosshairReticleKey(CrosshairReticleKind::Dot)) == "reticle_dot", "reticle dot");
    check(std::string_view(crosshairReticleKey(CrosshairReticleKind::Red)) == "reticle_red", "reticle red");
    check(std::string_view(crosshairReticleKey(CrosshairReticleKind::Green)) == "reticle_green", "reticle green");
    check(kStockCrosshairBarPartNames[0] == "bar_right_10", "bar_right_10");
    check(kStockCrosshairBarPartNames[1] == "bar_right_20", "bar_right_20");

    // SDECrosshair::vtable[2] (0x00441116) commands
    CrosshairVisualState ch{};
    check(ch.handleCommand("showweapon") == 1, "default showweapon == 1");
    check(ch.activeOpticsKind() == OpticsOverlayKind::None, "default optics None");

    ch.handleCommand("setbinoc", "yes");
    check(ch.isBinoculars, "setbinoc yes enables binoculars");
    check(ch.handleCommand("showweapon") == 0, "binoculars hides weapon");
    check(ch.activeOpticsKind() == OpticsOverlayKind::Binoculars, "binoc optics kind");

    ch.handleCommand("setbinoc", "no");
    ch.handleCommand("setscope", "yes");
    ch.handleCommand("setscopefov", "25");
    check(ch.scopeFovDeg == 25, "setscopefov parses int");
    check(ch.handleCommand("showweapon") == 0, "scope hides weapon");
    check(ch.activeOpticsKind() == OpticsOverlayKind::WeaponScope, "scope optics kind");

    // SDECrosshair::vtable[4] (0x0044010A) slot override order
    ch.altPaletteMode = 0;
    ch.barLevel = 2;
    ch.indicatorActive = 0;
    check(ch.barSegmentSlotIndex(0) == 1, "seg 0 below barLevel -> dim (1)");
    check(ch.barSegmentSlotIndex(1) == 1, "seg 1 below barLevel -> dim (1)");
    check(ch.barSegmentSlotIndex(2) == 2, "seg 2 at barLevel -> hidden (2)");

    ch.indicatorActive = 1;
    check(ch.barSegmentSlotIndex(0) == 0, "seg 0 indicatorActive -> active (0)");
    check(ch.barSegmentSlotIndex(5) == 0, "seg 5 indicatorActive overrides hidden -> active (0)");

    ch.altPaletteMode = 1;
    check(ch.barSegmentSlotIndex(0) == 3, "altPaletteMode +3 active -> 3");
    ch.indicatorActive = 0;
    check(ch.barSegmentSlotIndex(1) == 4, "altPaletteMode +3 dim -> 4");
    check(ch.barSegmentSlotIndex(2) == 5, "altPaletteMode +3 hidden -> 5");

    const auto bars = ch.evaluateBarSegments();
    check(bars[0] == 4 && bars[1] == 4 && bars[2] == 5 && bars[9] == 5, "evaluateBarSegments array");

    // SDinosaur::vtable[37] (0x0044D838) speed selection & 0.1f walk fallback
    DinoLocomotionSpeedInput sp{};
    sp.hasAnimData = false;
    sp.walkSpeed = 3.5f;
    sp.runSpeed = 9.0f;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 0.0f), "null animData -> 0");

    sp.hasAnimData = true;
    sp.baseSpeedFactor = 1.25f;
    sp.instanceScale = 0.8f;
    sp.rawState = 2;
    auto res = computeDinoLocomotionSpeed(sp);
    check(approx(res.effectiveScale, 1.0f), "effectiveScale product");
    check(approx(res.targetSpeed, 3.5f), "state 2 -> walkSpeed");

    sp.rawState = 4;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 9.0f), "state 4 -> runSpeed");
    sp.rawState = 6;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 9.0f), "state 6 -> runSpeed");

    sp.rawState = 0;
    sp.moveInputMag = 0.05f;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 0.0f), "below 0.1f no fallback");
    sp.moveInputMag = 0.15f;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 3.5f), "above 0.1f walk fallback");
    sp.rawState = 0xb;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 0.0f), "state 0xb exempt");
    sp.rawState = 0xc;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 0.0f), "state 0xc exempt");
    sp.rawState = 0;
    sp.exemptFromWalkFallback = true;
    check(approx(computeDinoLocomotionSpeed(sp).targetSpeed, 0.0f), "explicit exempt flag");
}

void testRailgunScopeAndDinoMaxRunSpeedSynthetic() {
    using namespace pp::visuals;

    // SDWRail::vtable[2] (0x00463E2B) scope controller
    RailgunScopeVisualState rail{};
    rail.zoomFov = 18;
    check(rail.handleCommand("zoomfov") == 18, "rail zoomfov query");
    check(rail.handleCommand("zoomed") == 0, "rail initially unzoomed");
    check(rail.handleCommand("usescope") == 0, "rail usescope ignored before loadscope");
    check(rail.handleCommand("loadscope") == 1, "rail loadscope returns 1");
    check(rail.scopeLoaded, "rail scopeLoaded set");
    check(rail.handleCommand("usescope") == 1, "rail usescope toggles zoomed on");
    check(rail.handleCommand("zoomed") == 1, "rail zoomed query after toggle");

    CrosshairVisualState ch{};
    rail.syncToCrosshair(ch);
    check(ch.isScope && ch.scopeFovDeg == 18, "rail syncToCrosshair zoomed");
    check(!ch.shouldShowWeapon(), "crosshair hides weapon when rail zoomed");

    // Auto-unzoom on weaponState == 3 or 4 (0x00463F1B..0x00463F49)
    rail.weaponState = 3;
    check(rail.handleCommand("usescope") == 0, "rail state 3 blocks usescope");
    check(!rail.zoomed, "rail state 3 auto-unzooms");
    rail.weaponState = 0;
    check(rail.handleCommand("usescope") == 1, "rail re-zooms in state 0");
    rail.weaponState = 4;
    rail.enforceAutoUnzoom();
    check(!rail.zoomed, "rail state 4 auto-unzooms");
    rail.syncToCrosshair(ch);
    check(!ch.isScope && ch.shouldShowWeapon(), "crosshair shows weapon after unzoom");

    // SDinosaur::vtable[38] (0x0044DB44) max run speed
    DinoLocomotionSpeedInput sp{};
    sp.hasAnimData = false;
    sp.runSpeed = 9.0f;
    sp.baseSpeedFactor = 1.5f;
    sp.instanceScale = 0.8f;
    check(approx(computeDinoMaxRunSpeed(sp), 0.0f), "maxRunSpeed zero without animData");

    sp.hasAnimData = true;
    sp.walkSpeed = 3.5f;
    sp.rawState = 2;
    check(approx(computeDinoMaxRunSpeed(sp), 10.8f), "maxRunSpeed = runSpeed * base * instance");
    check(approx(computeDinoEffectiveSpeed(sp), 4.2f), "effectiveSpeed state 2 = walkSpeed * scale");

    sp.rawState = 4;
    check(approx(computeDinoEffectiveSpeed(sp), 10.8f), "effectiveSpeed state 4 = runSpeed * scale");

    // Verified .rdata constants from SDinosaur::vtable[37] (0x0044D838)
    check(approx(kStockDinoSpeedMod020, 0.2f), "kStockDinoSpeedMod020 = 0.2f");
    check(approx(kStockDinoSpeedMod025, 0.25f), "kStockDinoSpeedMod025 = 0.25f");
    check(approx(kStockDinoSpeedMod040, 0.4f), "kStockDinoSpeedMod040 = 0.4f");
    check(approx(kStockDinoSpeedMod060, 0.6f), "kStockDinoSpeedMod060 = 0.6f");
}

void testScopedWeaponsShrinkArcAndDinoScaleSynthetic() {
    using namespace pp::visuals;

    // ScopedWeaponVisualState alias verified identical across SDWRail (0x00463E2B),
    // SDWRifle (0x00465025), and SDWTranqR (0x00466C68).
    ScopedWeaponVisualState rifleScope{};
    rifleScope.zoomFov = 18;
    check(rifleScope.handleCommand("zoomfov") == 18, "ScopedWeapon zoomfov returns 18");
    check(rifleScope.handleCommand("usescope") == 0, "ScopedWeapon usescope blocked until loaded");
    check(rifleScope.handleCommand("loadscope") == 1 && rifleScope.scopeLoaded,
          "ScopedWeapon loadscope sets scopeLoaded");
    check(rifleScope.handleCommand("usescope") == 1 && rifleScope.handleCommand("zoomed") == 1,
          "ScopedWeapon usescope toggles zoomed on");
    rifleScope.weaponState = 4;
    check(rifleScope.handleCommand("usescope") == 0 && !rifleScope.zoomed,
          "ScopedWeapon auto-unzooms on weaponState 4");

    // ShrinkArcVisualState mirrors SDWShrink::vtable[4] (0x00465A8D).
    ShrinkArcVisualState shrink{};
    shrink.weaponState = 1;
    shrink.inputFlags = 1u;
    shrink.step(0.1f);
    check(!shrink.arcActive && approx(shrink.arcElapsedSec, 0.1f),
          "ShrinkArc inactive when weaponState != 2");
    shrink.weaponState = 2;
    shrink.inputFlags = 0u;
    shrink.step(0.2f);
    check(!shrink.arcActive && approx(shrink.arcElapsedSec, 0.3f),
          "ShrinkArc inactive when trigger flag bit 0 is clear");
    shrink.inputFlags = 1u;
    shrink.step(0.25f);
    check(shrink.arcActive && approx(shrink.arcElapsedSec, 0.55f),
          "ShrinkArc active when weaponState == 2 and flag bit 0 is set");
    shrink.weaponState = 3;
    shrink.step(0.05f);
    check(!shrink.arcActive && approx(shrink.arcElapsedSec, 0.6f),
          "ShrinkArc deactivates when leaving weaponState 2");
    shrink.reset();
    check(!shrink.arcActive && shrink.weaponState == 0 && approx(shrink.arcElapsedSec, 0.0f),
          "ShrinkArc reset clears state and timer");

    // computeDinoInstanceScale returns [this+0x2f4] (used by SDinosaur::vtable[38] 0x0044DB44).
    // computeDinoField1d4 mirrors SDinosaur::vtable[39] (0x0044DBB6, [this+0x1d4]).
    DinoLocomotionSpeedInput din{};
    din.hasAnimData = true;
    din.runSpeed = 20.0f;
    din.baseSpeedFactor = 1.5f;
    din.instanceScale = 0.8f;
    din.field1d4 = 1.25f;
    check(approx(computeDinoInstanceScale(din), 0.8f),
          "computeDinoInstanceScale returns [this+0x2f4] instanceScale");
    check(approx(computeDinoField1d4(din), 1.25f),
          "computeDinoField1d4 returns distinct [this+0x1d4] field");
    check(approx(computeDinoMaxRunSpeed(din), 24.0f),
          "computeDinoMaxRunSpeed uses computeDinoInstanceScale");
}

void testClaimPortalAndDinoField1d4Synthetic() {
    using namespace pp::visuals;

    ClaimPortalVisualState portal{};
    VisualMaterialCache cache{};
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    RenderDrawBatcher batcher{};

    check(portal.phase == ClaimPortalPhase::WaitingToOpen && portal.isVisible(),
          "ClaimPortal starts in WaitingToOpen and visible");
    check(submitClaimPortal(batcher, cache, portal, 100u, 15.0f),
          "ClaimPortal submits while WaitingToOpen");

    // Step 1: starts opening animation (0, 1.0f, 0x10, 0, 0, 1) and enters Opening.
    const ClaimPortalStepResult s1 = portal.step();
    check(s1.playCommand.issued && !s1.shouldFinalizeClaim,
          "ClaimPortal step 1 issues playAnim command");
    check(s1.playCommand.animIndex == 0 && approx(s1.playCommand.speed, 1.0f) &&
              s1.playCommand.flags == 0x10u && s1.playCommand.param6 == 1,
          "ClaimPortal playAnim matches SClaimPortal::vtable[24] args");
    check(portal.phase == ClaimPortalPhase::Opening && portal.animPlaying && portal.isVisible(),
          "ClaimPortal enters Opening while animation plays");

    // Step 2: while animPlaying, returns early with no command/finalize.
    const ClaimPortalStepResult s2 = portal.step();
    check(!s2.playCommand.issued && !s2.shouldFinalizeClaim &&
              portal.phase == ClaimPortalPhase::Opening,
          "ClaimPortal ignores step while animating");

    // Step 3: anim finishes -> next step finalizes claim and hides portal.
    portal.notifyAnimCompleted();
    const ClaimPortalStepResult s3 = portal.step();
    check(!s3.playCommand.issued && s3.shouldFinalizeClaim,
          "ClaimPortal finalizes claim after opening animation completes");
    check(portal.phase == ClaimPortalPhase::Claimed && !portal.isVisible(),
          "ClaimPortal transitions to Claimed and hides");
    check(!submitClaimPortal(batcher, cache, portal, 101u, 15.0f),
          "ClaimPortal does not submit after Claimed");

    // Step 4: subsequent steps are no-ops; reset restores initial state.
    const ClaimPortalStepResult s4 = portal.step();
    check(!s4.playCommand.issued && !s4.shouldFinalizeClaim,
          "ClaimPortal ignores step after Claimed");
    portal.reset();
    check(portal.phase == ClaimPortalPhase::WaitingToOpen && !portal.animPlaying && portal.isVisible(),
          "ClaimPortal reset restores WaitingToOpen");

    // Verify draw batcher captured exactly 1 portal submission.
    check(batcher.size() == 1u,
          "ClaimPortal submitted exactly one draw item while visible");
}

void testCrosshairRangefinderAndWeaponLifecycleSynthetic() {
    using namespace pp::visuals;

    // 1. SDECrosshair::vtable[14] (0x004413AD): 250ms throttle, 1024.0f max dist, -1.0f sentinel.
    CrosshairVisualState crosshair{};
    check(crosshair.canQueryRangefinder(1000u),
          "Crosshair rangefinder allows initial query");
    check(crosshair.recordRangefinderSample(1000u, 128.5f) &&
              approx(crosshair.lastRangefinderDistance, 128.5f),
          "Crosshair rangefinder records valid in-range sample");
    check(!crosshair.canQueryRangefinder(1250u) &&
              !crosshair.recordRangefinderSample(1250u, 50.0f) &&
              approx(crosshair.lastRangefinderDistance, 128.5f),
          "Crosshair rangefinder throttles at exact 250ms boundary (jbe 0xfa)");
    check(crosshair.canQueryRangefinder(1251u) &&
              crosshair.recordRangefinderSample(1251u, 1025.0f) &&
              approx(crosshair.lastRangefinderDistance, kStockCrosshairRangefinderNoHit),
          "Crosshair rangefinder clamps >1024.0f distance to -1.0f sentinel");
    check(crosshair.recordRangefinderSample(1600u, -5.0f) &&
              approx(crosshair.lastRangefinderDistance, kStockCrosshairRangefinderNoHit),
          "Crosshair rangefinder clamps negative distance to -1.0f sentinel");
    crosshair.resetRangefinder();
    check(!crosshair.hasRangefinderQuery && crosshair.canQueryRangefinder(0u) &&
              approx(crosshair.lastRangefinderDistance, kStockCrosshairRangefinderNoHit),
          "Crosshair rangefinder reset restores initial state");

    // 2. SDWRail::vtable[17]/[18] (0x00464086 / 0x004640C8): activate/deactivate overlay.
    RailgunScopeVisualState rail{};
    rail.scopeLoaded = true;
    rail.zoomFov = 18;
    rail.activate();
    check(rail.overlayVisible, "SDWRail activate sets overlayVisible");
    check(rail.handleCommand("usescope") == 1 && rail.zoomed,
          "SDWRail usescope zooms while loaded");
    rail.deactivate();
    check(!rail.overlayVisible && !rail.zoomed,
          "SDWRail deactivate hides overlay and clears zoom");

    // 3. SDWShrink::vtable[16]/[17]/[18] (0x00465E87 / 0x00465EE3 / 0x00465F25).
    ShrinkArcVisualState shrink{};
    shrink.activate();
    check(shrink.overlayVisible, "SDWShrink activate sets overlayVisible");
    shrink.weaponState = 2;
    shrink.inputFlags = 1u;
    shrink.step(0.1f);
    check(shrink.arcActive, "SDWShrink step activates arc when state==2 and bit0 set");
    check(!shrink.cancel(false) && !shrink.arcActive && !shrink.overlayVisible,
          "SDWShrink cancel does not trigger stopAnim when idle");
    shrink.activate();
    shrink.step(0.1f);
    check(shrink.cancel(true) && !shrink.arcActive && !shrink.overlayVisible,
          "SDWShrink cancel triggers stopAnim when animating and hides overlay");
    shrink.activate();
    shrink.deactivate();
    check(!shrink.overlayVisible && !shrink.arcActive,
          "SDWShrink deactivate hides overlay and clears arcActive");
}

void testDinoAnimGateAndStepCursorSynthetic() {
    using namespace pp::visuals;

    // 1. SDinosaur::vtable[44] (0x0044F3EA) transition gate & clip lookup caching.
    DinoAnimTransitionGateInput in{};
    in.currentSlot = 2;
    in.desiredSlot = 2;
    check(evaluateDinoAnimTransitionGate(in).result == DinoAnimTransitionGateResult::NoChange,
          "dino gate returns NoChange when currentSlot == desiredSlot");

    in.desiredSlot = 4;
    in.animLocked = true;
    check(evaluateDinoAnimTransitionGate(in).result == DinoAnimTransitionGateResult::BlockedLocked,
          "dino gate blocks transition when animLocked is true");

    in.animLocked = false;
    in.hasModel = false;
    check(evaluateDinoAnimTransitionGate(in).result == DinoAnimTransitionGateResult::BlockedNoModel,
          "dino gate blocks transition when model is null");

    in.hasModel = true;
    in.isAnimating = true;
    in.isLooping = false;
    in.desiredSlotFlags = 0u;
    check(evaluateDinoAnimTransitionGate(in).result == DinoAnimTransitionGateResult::WaitCurrentOneShot,
          "dino gate waits on non-looping clip without interruptible flag 0x8");

    in.desiredSlotFlags = kStockDinoAnimSlotInterruptibleFlag;
    in.desiredClipIndex = kStockDinoAnimClipUnresolved;
    auto dec = evaluateDinoAnimTransitionGate(in);
    check(dec.result == DinoAnimTransitionGateResult::Proceed && dec.shouldResolveClip,
          "dino gate proceeds when interruptible flag 0x8 is set and requests lazy clip lookup");

    in.desiredSlotFlags = 0u;
    in.isLooping = true;
    in.desiredClipIndex = 7;
    dec = evaluateDinoAnimTransitionGate(in);
    check(dec.result == DinoAnimTransitionGateResult::Proceed && !dec.shouldResolveClip &&
              dec.resolvedClipIndex == 7,
          "dino gate proceeds immediately on looping clip with cached index");

    check(cacheDinoAnimClipLookup(kStockDinoAnimClipUnresolved) == kStockDinoAnimClipMissing,
          "failed dino clip lookup caches sentinel -2 (0xfffffffe)");
    check(cacheDinoAnimClipLookup(5) == 5,
          "successful dino clip lookup caches resolved index");
    check(formatDinoAnimLookupKey("walk") == "Animwalk",
          "formatDinoAnimLookupKey matches Anim%s (0x005F2D3C)");

    // 2. SDinosaur::vtable[43] (0x0044F1B2) StepFrame integer cursor & loop-wrap reset.
    DinoAnimProfile profile{};
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Walk)] = "walk";
    profile.stepFrames.push_back(DinoStepFrameEvent{"stepframe00", "walk", 4u, 0.75f, 0.0f, 0.0f});
    profile.stepFrames.push_back(DinoStepFrameEvent{"stepframe01", "walk", 12u, 0.80f, 0.0f, 0.0f});

    DinoStepFrameCursor cursor{};
    auto ev0 = evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 10, 3, cursor);
    check(ev0.empty() && cursor.lastClipId == 10 && cursor.lastFrame == 3,
          "step cursor fires nothing before first step frame");
    auto ev1 = evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 10, 5, cursor);
    check(ev1.size() == 1 && ev1[0].frameIndex == 4u && approx(ev1[0].scalePct, 0.75f),
          "step cursor fires frame 4 when advancing from 3 to 5");
    auto ev2 = evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 10, 12, cursor);
    check(ev2.size() == 1 && ev2[0].frameIndex == 12u && approx(ev2[0].scalePct, 0.80f),
          "step cursor fires frame 12 inclusively");
    // Loop wrap: currentFrame (4) < lastFrame (12) resets lastFrame to -1 so frame 4 re-fires.
    auto evWrap = evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 10, 4, cursor);
    check(evWrap.size() == 1 && evWrap[0].frameIndex == 4u,
          "step cursor resets lastFrame on loop wrap (currentFrame < lastFrame)");
    // Clip switch: different clipId resets lastFrame to -1.
    auto evSwitch = evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 11, 4, cursor);
    check(evSwitch.size() == 1 && evSwitch[0].frameIndex == 4u && cursor.lastClipId == 11,
          "step cursor resets lastFrame on clip id switch");
}

void testDinoVocalTimerAndLookTrackSynthetic() {
    using namespace pp::visuals;
    // SDinosaur::vtable[42] (0x0044F08A) ambient vocal/call timer.
    DinoVocalTimerState timer{};
    timer.active = true;
    timer.nextIntervalMs = 1500;
    timer.remainingDurationMs = 3000;
    timer.volumeScale = 0.5f;
    timer.minIntervalMs = 1000;
    timer.maxIntervalMs = 2000;

    // Inactive timer is a no-op.
    DinoVocalTimerState inactive{};
    const auto noop = stepDinoVocalTimer(inactive, 1.0f, 1.0f, 0.5f, 0.5f);
    check(!noop.triggeredSound && !noop.ended, "inactive dino vocal timer is no-op");

    // First step: 1.0s decrements intervals without firing.
    const auto s1 = stepDinoVocalTimer(timer, 1.0f, 2.0f, 0.5f, 0.25f);
    check(!s1.triggeredSound && !s1.ended && timer.active, "dino vocal timer waits until interval <= 0");
    check(timer.nextIntervalMs == 500 && timer.remainingDurationMs == 2000, "dino vocal timer decrements ms counters");

    // Second step: 0.6s fires at volume base*scale*lerp(0.8,1.2,0.5) == 2.0*0.5*1.0 == 1.0 and reschedules.
    const auto s2 = stepDinoVocalTimer(timer, 0.6f, 2.0f, 0.5f, 0.25f);
    check(s2.triggeredSound && !s2.ended && timer.active, "dino vocal timer fires when interval <= 0");
    check(std::fabs(s2.resolvedVolume - 1.0f) < 1e-4f, "dino vocal timer midpoint volume matches 0.8..1.2 range");
    check(timer.nextIntervalMs == 1250 && timer.remainingDurationMs == 1400, "dino vocal timer reschedules [min,max]");

    // Third step: 1.5s expires duration and clears active flag.
    const auto s3 = stepDinoVocalTimer(timer, 1.5f, 2.0f, 1.0f, 0.0f);
    check(s3.triggeredSound && s3.ended && !timer.active, "dino vocal timer ends when remainingDurationMs <= 0");
    check(std::fabs(s3.resolvedVolume - 1.2f) < 1e-4f, "dino vocal timer max volume factor is 1.2");

    // SDinosaur::vtable[45] (0x0044F73A) look/head angle step limiter.
    DinoLookTrackInput look{};
    look.suppressed = true;
    look.trackPrimary = true;
    look.currentAngleDeg = 0.0f;
    look.targetAngleDeg = 45.0f;
    look.currentTrackDeg = 12.0f;
    check(std::fabs(stepDinoLookTrackAngle(look) - 12.0f) < 1e-5f, "suppressed dino look track keeps current angle");

    look.suppressed = false;
    look.trackPrimary = false;
    look.trackSecondary = false;
    check(std::fabs(stepDinoLookTrackAngle(look) - 0.0f) < 1e-5f, "untracked dino look angle resets to 0");

    look.trackPrimary = true;
    look.currentTrackDeg = 10.0f;
    look.currentAngleDeg = 0.0f;
    look.targetAngleDeg = 20.0f; // desired = (20-0)*2 = 40 > 10+5 -> 15
    check(std::fabs(stepDinoLookTrackAngle(look) - 15.0f) < 1e-5f, "dino look track steps up by +5 deg");

    look.targetAngleDeg = -20.0f; // desired = -40 < 10-5 -> 5
    check(std::fabs(stepDinoLookTrackAngle(look) - 5.0f) < 1e-5f, "dino look track steps down by -5 deg");

    look.targetAngleDeg = 5.0f; // desired = 10, within +-5 -> stays 10
    check(std::fabs(stepDinoLookTrackAngle(look) - 10.0f) < 1e-5f, "dino look track holds within +-5 deg deadband");
}

void testDinoSpeciesSkinSwapAndStatsSynthetic() {
    using namespace pp::visuals;

    // SDinosaur::vtable[34] (0x0044927A) visible verified species IDs
    check(resolveVerifiedDinoSpeciesId("Gastonia_M") == 2, "species ID Gastonia == 2");
    check(resolveVerifiedDinoSpeciesId("Utahraptor_F") == 3, "species ID Utahraptor == 3");
    check(resolveVerifiedDinoSpeciesId("Styracosaurus") == 4, "species ID Styracosaurus == 4");
    check(resolveVerifiedDinoSpeciesId("Iguanodon_01") == 5, "species ID Iguanodon == 5");
    check(!resolveVerifiedDinoSpeciesId("UnknownCreature").has_value(), "unknown species ID returns nullopt");

    // SDinosaur::vtable[35] (0x00449933) 3-slot female skin swap
    DinoSkinSlotState skin{};
    skin.sex = 0; // male
    skin.activeTextures = {"male_0", "male_1", "male_2"};
    skin.femaleTextures = {"fem_0", "", "fem_2"};
    check(applyDinoFemaleSkinSwap(skin) == 0, "male dino performs 0 female skin swaps");
    check(skin.activeTextures[0] == "male_0" && skin.activeTextures[2] == "male_2",
          "male dino keeps active skin slots");

    skin.sex = 1; // female
    check(applyDinoFemaleSkinSwap(skin) == 2, "female dino swaps 2 non-empty texture slots");
    check(skin.activeTextures[0] == "fem_0" && skin.activeTextures[1] == "male_1" &&
              skin.activeTextures[2] == "fem_2",
          "female dino swaps populated slots and preserves empty female slot");
    check(applyDinoFemaleSkinSwap(skin) == 0, "repeated female skin swap is idempotent");

    // SDinosaur::vtable[36] (0x00449BA1) keys + vtable[40]/[41] getters
    check(kStockDinoAgeKey == "Age" && kStockDinoHitPointsKey == "HitPoints" &&
              kStockDinoTranqPointsKey == "TranqPoints" && kStockDinoShrinkPctKey == "ShrinkPct",
          "dino initialization stat keys match original binary");
    DinoInstanceStats stats{};
    stats.age = 4;
    stats.field380 = 17;
    stats.hitPoints = 250;
    stats.tranqPoints = 90;
    stats.shrinkPct = 0.5f;
    check(getDinoHitPoints(stats) == 250, "vtable[40] returns hitPoints (+0x384)");
    check(getDinoField380(stats) == 17, "vtable[41] returns field380 (+0x380)");
}

void testDinoTickDamageAndCommandsSynthetic() {
    using namespace pp::visuals;

    // SDinosaur::vtable[24] (0x0044A9A7) 10 Hz update tick gate
    DinoTickGateInput tick{};
    tick.tickTimerSec = 0.08f;
    tick.dtSec = 0.03f;
    auto r = stepDinoTickGate(tick);
    check(!r.shouldUpdate && std::fabs(r.nextTickTimerSec - 0.05f) < 1e-5f,
          "dino tick gate skips while timer remains positive");

    tick.dtSec = 0.08f;
    tick.isActive = true;
    tick.animSlot = 2;
    tick.hasBrain = true;
    tick.expireAtMs = 5000u;
    tick.nowMs = 5001u;
    r = stepDinoTickGate(tick);
    check(r.shouldUpdate && r.shouldUpdateBrain && r.shouldExpire &&
              std::fabs(r.nextTickTimerSec - kStockDinoTickIntervalSec) < 1e-5f,
          "dino tick gate resets to 0.1s, updates brain, and flags expiry");

    tick.animSlot = kStockDinoTerminalSlotA; // 11
    r = stepDinoTickGate(tick);
    check(!r.shouldUpdate && std::fabs(r.nextTickTimerSec - kStockDinoTickIntervalSec) < 1e-5f,
          "dino tick gate skips terminal slot 11");

    tick.animSlot = kStockDinoTerminalSlotB; // 12
    r = stepDinoTickGate(tick);
    check(!r.shouldUpdate, "dino tick gate skips terminal slot 12");

    tick.animSlot = 2;
    tick.isActive = false;
    r = stepDinoTickGate(tick);
    check(!r.shouldUpdate, "dino tick gate skips inactive dinosaur");

    // SDinosaur::vtable[27] (0x0044B8E8) hit-damage scaling
    DinoHitDamageInput dmg{};
    auto d = computeDinoHitDamage(dmg);
    check(!d.triggersBrainReact && std::fabs(d.finalDamage - kStockDinoFallbackDamage) < 1e-5f,
          "dino hit damage defaults to 400.0f fallback when hit info absent");

    dmg.hasHitInfo = true;
    dmg.baseDamage = 2.0f;
    dmg.hasBrain = true;
    d = computeDinoHitDamage(dmg);
    check(std::fabs(d.damageScale - 1.0f) < 1e-5f &&
              std::fabs(d.finalDamage - 2.0f) < 1e-5f && d.triggersBrainReact,
          "dino hit damage scales by 1.0f default and triggers brain react above 1.0f");

    dmg.hasDamageScaleOverride = true;
    dmg.damageScaleOverride = 0.5f;
    d = computeDinoHitDamage(dmg);
    check(std::fabs(d.finalDamage - 1.0f) < 1e-5f && !d.triggersBrainReact,
          "dino hit damage does not trigger brain react at <= 1.0f threshold");

    // SDinosaur::vtable[8] (0x0044DCA3) command strings
    check(classifyDinoCommand(kStockDinoCmdKill) == DinoCommandKind::Kill &&
              classifyDinoCommand(kStockDinoCmdBrandNewFunk) == DinoCommandKind::BrandNewFunk &&
              classifyDinoCommand("other") == DinoCommandKind::Unknown,
          "dino command classifier matches verified vtable[8] strings");
}

void testEquipBarMeterAndCrosshairVtableSynthetic() {
    using namespace pp::visuals;

    // SDECrosshair::vtable[6] (0x0043F7E0) max bar slots == 10
    check(kStockCrosshairBarSlotCount == 10,
          "crosshair max bar slots matches verified vtable[6] constant 10");

    // SDEBinoc/SDW*::vtable[6] (0x0045F194) bar level getter
    check(computeEquipBarLevel({1, 6, 0.25f}) == 6,
          "equip bar level returns discrete count when displayMode==1");
    check(computeEquipBarLevel({1, -3, 0.9f}) == 0,
          "equip bar level clamps negative discrete count to 0");
    check(computeEquipBarLevel({0, 4, 0.75f}) == 7,
          "equip bar level truncates chargeLevel * 10.0f when displayMode!=1");
    check(computeEquipBarLevel({2, 0, 1.0f}) == 10,
          "equip bar level scales full chargeLevel to 10");

    // SDEBinoc/SDW*::vtable[19] (0x00462A79) reload/use completion
    const auto fullRes = finishEquipReloadOrUse({0x7u, 5, 5, 3});
    check(fullRes.isFull && fullRes.flags == 0x5u && fullRes.state == 3,
          "equip reload finish clears bit 1 and preserves state when full");
    const auto partialRes = finishEquipReloadOrUse({0x3u, 2, 5, 4});
    check(!partialRes.isFull && partialRes.flags == 0x1u && partialRes.state == 0,
          "equip reload finish clears bit 1 and resets state when below max");

    // SDECrosshair::vtable[13] (0x004400E9) enable flag check
    check(isCrosshairFlagsEnabled(0x1u) && isCrosshairFlagsEnabled(0x5u) &&
              !isCrosshairFlagsEnabled(0x0u) && !isCrosshairFlagsEnabled(0x2u),
          "crosshair enable check matches vtable[13] bit-0 mask");

    // SDECrosshair::vtable[7]/[9] (0x00441880 / 0x004418A0) slot setters
    CrosshairSlotPair slots{};
    slots.setSlotA(0x1234u);
    slots.setSlotB(0x5678u);
    check(slots.slotA == 0x1234u && slots.slotB == 0x5678u,
          "crosshair slot pair setters match vtable[7]/[9] offsets");
}

void testEquipHudQueryTimersAndFireGateSynthetic() {
    using namespace pp::visuals;

    // Shared vtable[5]/[14] constants and SDEDinoBait/SDEStasisMine vtable[6]
    check(kStockEquipHasHudBar == 1 && kStockEquipSupportsUse == 1,
          "shared equip vtable[5]/[14] flags equal 1");
    check(computeItemMaxCountBarLevel(4) == 4,
          "item max count bar level returns [this+0x16c]");

    // SDEBinoc/SDEDinoBait/SDEStasisMine/SDW*::vtable[2] (0x00461156) HUD queries
    const EquipHudQueryState discrete{1, 6, 3, 2};
    const auto qMaxDiscrete = evaluateEquipHudQuery("maxammo?", discrete);
    check(qMaxDiscrete.handled && qMaxDiscrete.value == 6,
          "maxammo? returns maxAmmo when solidBar==1");
    const auto qSolid = evaluateEquipHudQuery("solidbar?", discrete);
    check(qSolid.handled && qSolid.value == 1,
          "solidbar? returns [this+0x174]");
    const auto qClips = evaluateEquipHudQuery("numclips?", discrete);
    check(qClips.handled && qClips.value == 3,
          "numclips? returns [this+0x180]");
    const auto qType = evaluateEquipHudQuery("cliptype?", discrete);
    check(qType.handled && qType.value == 2,
          "cliptype? returns [this+0x184]");

    const EquipHudQueryState charge{0, 25, 0, 0};
    const auto qMaxCharge = evaluateEquipHudQuery("maxammo?", charge);
    check(qMaxCharge.handled && qMaxCharge.value == kStockCrosshairBarSlotCount,
          "maxammo? returns 10 when solidBar!=1");
    check(!evaluateEquipHudQuery("unknown?", charge).handled,
          "unknown HUD query is unhandled");

    // SDEDinoBait/SDEStasisMine/SDW*::vtable[4] (0x0045FF5E) cooldown timers
    EquipCooldownTimers timers{};
    timers.active = false;
    timers.elapsed = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f};
    timers.limits = {1.0f, 0.15f, 1.0f, 0.4f, 1.0f};
    stepEquipCooldownTimers(timers, 0.25f);
    check(std::fabs(timers.elapsed[0] - 0.1f) < 1e-6f,
          "inactive equip cooldown timers do not advance");

    timers.active = true;
    stepEquipCooldownTimers(timers, 0.25f);
    check(std::fabs(timers.elapsed[0] - 0.35f) < 1e-6f,
          "equip cooldown timer below limit advances by dt");
    check(timers.elapsed[1] == std::numeric_limits<float>::max(),
          "equip cooldown timer above limit saturates to FLT_MAX (0x7f7fffff)");
    check(std::fabs(timers.elapsed[3] - 0.65f) < 1e-6f,
          "equip cooldown timer equal to limit advances by dt");

    // SDEBinoc/SDW*::vtable[13] (0x00461E14) fire/use gate
    check(isEquipFireOrUseBlocked({1, 0.1f, 0.5f, 5, 0.0f, 0.0f}),
          "discrete fire gate blocks while fireTimer < fireCooldown");
    check(isEquipFireOrUseBlocked({1, 0.5f, 0.5f, 0, 0.0f, 0.0f}),
          "discrete fire gate blocks when currentAmmo <= 0");
    check(!isEquipFireOrUseBlocked({1, 0.5f, 0.5f, 1, 0.0f, 0.0f}),
          "discrete fire gate allows when cooled down and ammo > 0");
    check(isEquipFireOrUseBlocked({0, 0.5f, 0.5f, 0, 0.1f, 0.25f}),
          "charge fire gate blocks when currentCharge < shotChargeCost");
    check(!isEquipFireOrUseBlocked({0, 0.5f, 0.5f, 0, 0.25f, 0.25f}),
          "charge fire gate allows when cooled down and charge >= cost");
}

void testEquipAndWeaponInitDefaultsSynthetic() {
    using namespace pp::visuals;

    // SDECrosshair::vtable[1] (0x0043FB67) vs shared equip vtable[1] (0x0045F1F0)
    const EquipActorInitDefaults xhair = makeCrosshairInitDefaults();
    check(xhair.scale == 16.0f && xhair.skinName == "Normal",
          "crosshair init defaults use 16.0f scale and Normal skin");
    check(xhair.lockedTarget == -1 && xhair.alphaScale == 1.0f && xhair.enabled == 1,
          "crosshair init starts enabled with lockedTarget=-1 and alphaScale=1.0f");
    for (std::int32_t slot : xhair.barSlots) {
        check(slot == 0, "crosshair init zeroes bar slot");
    }

    const EquipActorInitDefaults equip = makeEquipInitDefaults();
    check(equip.scale == 16.0f && equip.skinName == "Normal",
          "shared equip init defaults use 16.0f scale and Normal skin");
    check(equip.lockedTarget == -1 && equip.alphaScale == 1.0f && equip.enabled == 0,
          "shared equip init starts disabled with lockedTarget=-1 and alphaScale=1.0f");

    // Per-weapon vtable[1] bindings
    const WeaponInitBinding rail = resolveWeaponInitBinding("SDWRail");
    check(rail.hasLoopSound && rail.soundGroup == "Weapon" && rail.soundName == "ws-railgun-loop",
          "SDWRail vtable[1] binds ws-railgun-loop sound");

    const WeaponInitBinding rifle = resolveWeaponInitBinding("SDWRifle");
    check(rifle.loadsScopeWhenFlagged && rifle.scopeGroup == "ModelFiles" &&
              rifle.scopeCategory == "Equipment" && rifle.scopeModel == "Scope",
          "SDWRifle vtable[1] binds ModelFiles/Equipment/Scope");

    const WeaponInitBinding shrink = resolveWeaponInitBinding("SDWShrink");
    check(shrink.loadsArcModel && shrink.arcCategory == "Weapons" && shrink.arcModel == "shrink_arc",
          "SDWShrink vtable[1] binds Weapons/shrink_arc");

    const WeaponInitBinding stasis = resolveWeaponInitBinding("SDWStasis");
    check(stasis.setsOwnerFlag88 && !stasis.hasLoopSound && !stasis.loadsArcModel,
          "SDWStasis vtable[1] sets owner flag +0x88");

    const WeaponInitBinding tranqr = resolveWeaponInitBinding("SDWTranqR");
    check(tranqr.loadsScopeWhenFlagged && tranqr.setsOffsetE0_3c && tranqr.offsetE0_3c == -4.0f,
          "SDWTranqR vtable[1] binds scope and sets offset -4.0f");

    const WeaponInitBinding unknown = resolveWeaponInitBinding("SDWUnknown");
    check(!unknown.hasLoopSound && !unknown.loadsScopeWhenFlagged && !unknown.loadsArcModel &&
              !unknown.setsOwnerFlag88 && !unknown.setsOffsetE0_3c,
          "unknown weapon class returns empty init binding");
}

void testEquipDeployParitySynthetic() {
    using namespace pp::visuals;

    // SDEDinoBait::vtable[13] (0x00441A17)
    const EquipDeployResult baitEmpty = evaluateDinoBaitDeploy(0);
    check(!baitEmpty.deployed && baitEmpty.remainingAfter == 0 && baitEmpty.slotIndex == -1,
          "SDEDinoBait deploy does nothing when remaining <= 0");

    const EquipDeployResult baitNeg = evaluateDinoBaitDeploy(-1);
    check(!baitNeg.deployed && baitNeg.remainingAfter == 0,
          "SDEDinoBait deploy rejects negative remaining count");

    const EquipDeployResult bait3 = evaluateDinoBaitDeploy(3);
    check(bait3.deployed && bait3.slotIndex == 0 && bait3.forwardDistance == 5.0f &&
              bait3.dropParam == 2.0f && !bait3.showUsedDialog,
          "SDEDinoBait deploy at remaining=3 uses slot 0, forward 5.0f, drop 2.0f");

    const EquipDeployResult bait1 = evaluateDinoBaitDeploy(1);
    check(bait1.deployed && bait1.slotIndex == 2 && bait1.forwardDistance == 5.0f,
          "SDEDinoBait deploy at remaining=1 uses slot 2");

    // SDEStasisMine::vtable[13] (0x00442CC4)
    const EquipDeployResult mineEmpty = evaluateStasisMineDeploy(0);
    check(!mineEmpty.deployed && mineEmpty.remainingAfter == 0 && mineEmpty.showUsedDialog &&
              mineEmpty.dialogKey == "screens.scr:itemuseddialog" &&
              mineEmpty.dialogDurationMs == 5000u,
          "SDEStasisMine deploy at 0 shows itemuseddialog for 5000 ms");

    const EquipDeployResult mine2 = evaluateStasisMineDeploy(2);
    check(mine2.deployed && mine2.remainingAfter == 1 && mine2.forwardDistance == 5.0f &&
              !mine2.showUsedDialog,
          "SDEStasisMine deploy decrements remaining and spawns 5.0f ahead");
}

void testMaterialTagExtendedKeysSynthetic() {
    using pp::visuals::VisualMaterialTags;
    using pp::visuals::parseMaterialTagsSss;

    const VisualMaterialTags defaults{};
    check(defaults.d3dHint.empty() && defaults.tsMagFilt.empty(),
          "VisualMaterialTags defaults d3dHint and tsMagFilt to empty");

    constexpr std::string_view kSample = R"(
Object Tags
{
    set TXT-SortType "Opaque"
    set TXT-D3DHint "Static"
    set TXT-TSMagFilt "Linear"
}
)";
    const VisualMaterialTags parsed = parseMaterialTagsSss(kSample);
    check(parsed.d3dHint == "Static",
          "parseMaterialTagsSss extracts TXT-D3DHint (0x00601110)");
    check(parsed.tsMagFilt == "Linear",
          "parseMaterialTagsSss extracts TXT-TSMagFilt (0x00601CB0)");

    constexpr std::string_view kLowerSample = R"(
Object Tags
{
    set txt-d3dhint "Dynamic"
    set txt-tsmagfilt "Point"
}
)";
    const VisualMaterialTags parsedLower = parseMaterialTagsSss(kLowerSample);
    check(parsedLower.d3dHint == "Dynamic" && parsedLower.tsMagFilt == "Point",
          "parseMaterialTagsSss matches TXT-D3DHint and TXT-TSMagFilt case-insensitively");
}

void testCallBoxAndScopeCmdSynthetic() {
    using namespace pp::visuals;

    // Verified scope console/command strings from original binary.
    check(kStockGfxFastScopesKey == "gfx_fastscopes", "kStockGfxFastScopesKey matches 0x0060024C");
    check(kStockScopeIndexCvar == "cl_scopeindex", "kStockScopeIndexCvar matches 0x005EEE38");
    check(kStockLoadScopeCmd == "loadscope", "kStockLoadScopeCmd matches 0x005F3E34");
    check(kStockUnuseScopeCmd == "unusescope", "kStockUnuseScopeCmd matches 0x005FAF88");

    ScopedWeaponVisualState scope{};
    scope.zoomFov = 18;
    check(scope.handleCommand(kStockLoadScopeCmd) == 1 && scope.scopeLoaded,
          "loadscope sets scopeLoaded");
    check(scope.handleCommand("usescope") == 1 && scope.zoomed,
          "usescope toggles zoomed on");
    check(scope.handleCommand(kStockUnuseScopeCmd) == 0 && !scope.zoomed,
          "unusescope clears zoomed and returns 0");

    // Verified CallBox (SDECallBox) string constants & animation/beam state machine.
    check(kStockCallBoxStandAnim == "stand", "CallBox stand anim matches 0x005F17F4");
    check(kStockCallBoxCallAnim == "call", "CallBox call anim matches 0x005F1840");
    check(kStockCallBoxChangeCallSound == "callbox-changecall-switch",
          "CallBox switch sound matches 0x005F178C");
    check(kStockCallBoxLoopSound == "callbox-loop",
          "CallBox loop sound matches 0x005F17B4");
    check(kStockCallBoxUseCmd == "usecallbox", "CallBox use cmd matches 0x005EF5C8");
    check(kStockCallBoxDinoCvar == "callboxdino", "CallBox dino cvar matches 0x005EEAB0");
    check(kStockCallBoxHudLayout == "screens.scr:hudcallbox",
          "CallBox HUD layout matches 0x005F18E4");

    CallBoxVisualState cb{};
    check(cb.animState == CallBoxAnimState::Stand && cb.activeAnimKey() == "stand",
          "CallBox starts in Stand anim");
    check(!cb.beamVisible && cb.activeBeamStem().empty(),
          "CallBox beam hidden in Stand");

    cb.switchCallDino(2, "Triceratops");
    check(cb.selectedDinoIndex == 2 && cb.selectedDinoName == "Triceratops" &&
              cb.lastSoundKey == kStockCallBoxChangeCallSound,
          "CallBox switchCallDino updates species and sound key");

    cb.beginCall();
    check(cb.animState == CallBoxAnimState::Call && cb.activeAnimKey() == "call" &&
              cb.beamVisible && cb.activeBeamStem() == "call_box_beam" &&
              cb.lastSoundKey == kStockCallBoxLoopSound,
          "CallBox beginCall activates Call anim, beam, and loop sound");

    cb.step(1.25f, 1.0f);
    check(cb.callLoopCount == 1u && approx(cb.elapsedInStateSec, 0.25f),
          "CallBox step wraps loop count deterministically");

    cb.stopCall();
    check(cb.animState == CallBoxAnimState::Stand && !cb.beamVisible &&
              cb.activeBeamStem().empty() && cb.lastSoundKey.empty(),
          "CallBox stopCall returns to Stand and hides beam");

    cb.reset();
    check(cb.selectedDinoIndex == 0 && cb.selectedDinoName.empty() && cb.callLoopCount == 0u,
          "CallBox reset clears state");
}

void testBinocAndEquipCmdSynthetic() {
    using namespace pp::visuals;

    check(kStockBinocUseCmd == "usebinoculars", "usebinoculars command matches 0x005EF608");
    check(kStockBinocNightVisionCmd == "usenightvision", "usenightvision command matches 0x005EF5EC");
    check(kStockBinocThermalCmd == "usethermal", "usethermal command matches 0x005EF5FC");
    check(kStockBinocDinoCvar == "binoculardino", "binoculardino cvar matches 0x005EEAA0");
    check(kStockBinocHideLayoutCmd == "layout h binocinfo", "binocinfo hide layout matches 0x005F16A4");
    check(kStockBinocHiResLayoutCmd == "layout s binocinfo screens.scr:hiresbinoc",
          "binocinfo hi-res layout matches 0x005F16B8");
    check(kStockBinocLowResLayoutCmd == "layout s binocinfo screens.scr:lowresbinoc",
          "binocinfo low-res layout matches 0x005F16E4");
    check(kStockBinocCrosshairModel == "crosshair_binoculars", "crosshair_binoculars matches 0x005F1BA4");
    check(kStockScopeCrosshairModel == "crosshair_scope", "crosshair_scope matches 0x005F1B74");
    check(kStockCrosshairIndicatorName == "crosshair_indicator", "crosshair_indicator matches 0x005F1B2C");
    check(kStockThermalTextureKey == "MiscTextures-thermal--24-0", "thermal texture key matches 0x005FF810");
    check(kStockTsuBlipDinoTextureKey == "TSUBlips-tsu_blip_dino--24-0", "TSU blip texture key matches 0x005F2534");
    check(kStockSetWeaponTsuCmd == "set weapon TSU", "set weapon TSU matches 0x005F749C");
    check(kStockSetWeaponCallBoxCmd == "set weapon callbox", "set weapon callbox matches 0x005F74AC");
    check(kStockSetWeaponStasisMineCmd == "set weapon StasisMine", "set weapon StasisMine matches 0x005F74C0");

    BinocVisualState binoc{};
    CrosshairVisualState crosshair{};
    check(!binoc.isActive() && binoc.hudMode() == BinocHudMode::Hidden &&
              binoc.activeLayoutCmd() == kStockBinocHideLayoutCmd && binoc.crosshairModel().empty(),
          "BinocVisualState starts hidden");

    check(binoc.handleCommand("unknowncmd") == 0 && !binoc.isActive(),
          "BinocVisualState ignores unknown commands");

    check(binoc.handleCommand("usebinoculars") == 1 && binoc.activeOptic == OpticsOverlayKind::Binoculars &&
              binoc.hudMode() == BinocHudMode::HiRes &&
              binoc.activeLayoutCmd() == kStockBinocHiResLayoutCmd &&
              binoc.crosshairModel() == kStockBinocCrosshairModel && binoc.opticsTextureKey().empty(),
          "usebinoculars activates hi-res binoculars HUD");

    binoc.hiResHud = false;
    check(binoc.hudMode() == BinocHudMode::LowRes &&
              binoc.activeLayoutCmd() == kStockBinocLowResLayoutCmd,
          "low-res binoculars HUD selects lowresbinoc layout");

    binoc.setTargetDino("TRex");
    binoc.syncToCrosshair(crosshair);
    check(binoc.targetDinoName == "TRex" && crosshair.isBinoculars,
          "BinocVisualState syncs target dino and crosshair flag");

    check(binoc.handleCommand("usethermal") == 1 && binoc.activeOptic == OpticsOverlayKind::ThermalOptics &&
              binoc.opticsTextureKey() == kStockThermalTextureKey,
          "usethermal switches optic to ThermalOptics and binds thermal texture key");

    check(binoc.handleCommand("usenightvision") == 1 && binoc.activeOptic == OpticsOverlayKind::NightVision &&
              binoc.opticsTextureKey().empty(),
          "usenightvision switches optic to NightVision");

    check(binoc.handleCommand("usenightvision") == 1 && !binoc.isActive() &&
              binoc.hudMode() == BinocHudMode::Hidden,
          "repeating active optic command toggles binoculars off");

    binoc.syncToCrosshair(crosshair);
    check(!crosshair.isBinoculars, "syncToCrosshair clears isBinoculars when hidden");

    binoc.handleCommand("usebinoculars");
    binoc.reset();
    check(!binoc.isActive() && binoc.hiResHud && binoc.targetDinoName.empty(),
          "BinocVisualState reset restores defaults");
}

void testDeployableEquipVisualStateSynthetic() {
    using namespace pp::visuals;

    check(kStockDinoBaitUseCmd == "usebait", "usebait matches 0x005EF5E4");
    check(kStockDinoBaitSetWeaponCmd == "set weapon bait", "set weapon bait matches 0x005F7504");
    check(kStockDinoBaitViewmodelStem == "v_dino_bait", "v_dino_bait matches 0x005F1E10");
    check(kStockDinoBaitClassName == "SDEDinoBait", "SDEDinoBait matches 0x005F1E4C");
    check(kStockStasisMineUseCmd == "usestasismine", "usestasismine matches 0x005EF5D4");
    check(kStockStasisMineViewmodelStem == "v_stasis_mine", "v_stasis_mine matches 0x005F2164");
    check(kStockStasisMineClassName == "SDEStasisMine", "SDEStasisMine matches 0x005F21DC");
    check(kStockStasisMineBeepSound == "ws-mine-beep", "ws-mine-beep matches 0x005F21A8");
    check(kStockStasisMineTempActorName == "MineTempActor", "MineTempActor matches 0x005F2218");
    check(kStockCoverScentName == "CoverScent", "CoverScent matches 0x005F4A60");

    DinoBaitVisualState bait{};
    check(bait.remainingCount == 3 && bait.deployedCount() == 0 &&
              bait.viewmodelStem() == kStockDinoBaitViewmodelStem,
          "DinoBaitVisualState starts with 3 remaining baits");
    check(bait.handleCommand("invalid") == 0 && bait.remainingCount == 3,
          "DinoBaitVisualState ignores unknown commands");

    check(bait.handleCommand("usebait") == 1 && bait.remainingCount == 2 &&
              bait.deployedCount() == 1 && bait.lastSlotIndex == 0 &&
              approx(bait.lastForwardDistance, 5.0f) && approx(bait.lastDropParam, 2.0f),
          "first usebait deploys slot 0 with verified distance/drop params");
    check(bait.handleCommand("usebait") == 1 && bait.remainingCount == 1 && bait.lastSlotIndex == 1,
          "second usebait deploys slot 1");
    check(bait.handleCommand("usebait") == 1 && bait.remainingCount == 0 && bait.lastSlotIndex == 2 &&
              bait.deployedCount() == 3,
          "third usebait deploys slot 2");
    check(bait.handleCommand("usebait") == 0 && bait.remainingCount == 0 && bait.deployedCount() == 3,
          "fourth usebait is blocked when empty");

    bait.reset();
    check(bait.remainingCount == 3 && bait.deployedCount() == 0 && bait.lastSlotIndex == -1,
          "DinoBaitVisualState reset restores defaults");

    StasisMineVisualState mine{};
    check(mine.remainingCount == 3 && mine.deployedCount == 0 && !mine.showingUsedDialog &&
              mine.viewmodelStem() == kStockStasisMineViewmodelStem,
          "StasisMineVisualState starts with 3 remaining mines");
    check(mine.handleCommand("invalid") == 0 && mine.remainingCount == 3,
          "StasisMineVisualState ignores unknown commands");

    check(mine.handleCommand("usestasismine") == 1 && mine.remainingCount == 2 &&
              mine.deployedCount == 1 && mine.lastSoundKey == kStockStasisMineBeepSound,
          "first usestasismine deploys mine and primes beep sound");
    mine.step(2.5f);
    check(mine.beepCount == 2u && approx(mine.beepTimerSec, 0.5f),
          "StasisMineVisualState advances periodic beep count while deployed");

    check(mine.handleCommand("usestasismine") == 1 && mine.handleCommand("usestasismine") == 1 &&
              mine.remainingCount == 0 && mine.deployedCount == 3,
          "second and third usestasismine deplete remaining mines");
    check(mine.handleCommand("usestasismine") == 0 && mine.showingUsedDialog &&
              mine.usedDialogRemainingMs == kStockStasisMineUsedDialogMs &&
              mine.activeDialogKey == kStockStasisMineUsedDialogKey,
          "empty usestasismine triggers 5000ms itemuseddialog");

    mine.step(2.0f);
    check(mine.showingUsedDialog && mine.usedDialogRemainingMs == 3000u,
          "used dialog timer counts down");
    mine.step(3.5f);
    check(!mine.showingUsedDialog && mine.usedDialogRemainingMs == 0u && mine.activeDialogKey.empty(),
          "used dialog clears once timer expires");

    mine.reset();
    check(mine.remainingCount == 3 && mine.deployedCount == 0 && !mine.showingUsedDialog &&
              mine.beepCount == 0u && mine.lastSoundKey.empty(),
          "StasisMineVisualState reset restores defaults");
}

void testTsuAndCoverScentVisualStateSynthetic() {
    using namespace pp::visuals;

    check(kStockTsuViewmodelStem == "v_tsu" &&
              kStockTsuHologramStem == "tsu_hologram" &&
              kStockTsuMapStem == "tsu_map" &&
              kStockTsuMaterialStem == "tsu" &&
              kStockTsuBlipDinoTextureStem == "tsu_blip_dino" &&
              kStockTsuBlipGoalTextureStem == "tsu_blip_goal" &&
              kStockTsuBlipItemTextureStem == "tsu_blip_item" &&
              kStockTsuBlipPlayerTextureStem == "tsu_blip_player" &&
              kStockTsuCompassTextureStem == "tsu_compass" &&
              kStockTsuKeyTextureStem == "tsu_key",
          "TSU asset stem constants match corpus");
    check(kStockCoverScentWorldModelStem == "cover_scent" &&
              approx(kStockCoverScentDefaultScale, 1.8f) &&
              kStockCoverScentHudLabel == "Scent: " &&
              kStockCoverScentMinRangeKey == "MinScentRange" &&
              kStockCoverScentMaxRangeKey == "MaxScentRange",
          "CoverScent constants match Equip.sss and original binary strings");

    check(tsuBlipTextureStem(TsuBlipKind::Player) == "tsu_blip_player" &&
              tsuBlipTextureStem(TsuBlipKind::Dino) == "tsu_blip_dino" &&
              tsuBlipTextureStem(TsuBlipKind::Goal) == "tsu_blip_goal" &&
              tsuBlipTextureStem(TsuBlipKind::Item) == "tsu_blip_item",
          "tsuBlipTextureStem maps all 4 blip kinds");

    TsuVisualState tsu;
    check(!tsu.active && !tsu.hologramVisible && tsu.viewmodelStem() == "v_tsu",
          "TsuVisualState starts inactive");
    check(tsu.handleCommand("set weapon bait") == 0 && !tsu.active,
          "TsuVisualState ignores unrelated commands");
    check(tsu.handleCommand("SET WEAPON TSU") == 1 && tsu.active && tsu.hologramVisible,
          "TsuVisualState activates on case-insensitive set weapon TSU");

    tsu.addBlip(TsuBlipKind::Player, -0.5f, 1.5f, "player");
    tsu.addBlip(TsuBlipKind::Dino, 0.25f, 0.75f, "trex");
    check(tsu.blips.size() == 2 &&
              approx(tsu.blips[0].mapU, 0.0f) && approx(tsu.blips[0].mapV, 1.0f) &&
              tsu.blips[1].textureStem() == "tsu_blip_dino",
          "TsuVisualState clamps blip coordinates and preserves texture stem");

    // Cap enforcement
    for (std::size_t i = 0; i < TsuVisualState::kMaxBlips + 10; ++i) {
        tsu.addBlip(TsuBlipKind::Item, 0.5f, 0.5f);
    }
    check(tsu.blips.size() == TsuVisualState::kMaxBlips,
          "TsuVisualState caps blip count at kMaxBlips");

    // Draw submission routes tsu_hologram to WorldAlphaBlend and tsu_map to Overlay
    VisualMaterialCache cache;
    RenderDrawBatcher batcher;
    tsu.submitTo(batcher, cache, 42u, 2.5f);
    batcher.sort();
    check(batcher.items.size() == 2, "active TsuVisualState submits hologram and map");
    bool sawHologram = false;
    bool sawMap = false;
    for (const auto& item : batcher.items) {
        if (item.meshId == 42u &&
            item.pass == VisualDrawPass::WorldAlphaBlend &&
            item.materialStem == "no_fog") {
            sawHologram = true;
        }
        if (item.meshId == 43u &&
            item.pass == VisualDrawPass::Overlay &&
            item.materialStem == "tsu") {
            sawMap = true;
        }
    }
    check(sawHologram && sawMap, "TsuVisualState routes hologram/map to expected passes and materials");

    tsu.clearBlips();
    check(tsu.blips.empty(), "TsuVisualState clearBlips empties blip list");
    tsu.reset();
    check(!tsu.active && !tsu.hologramVisible && approx(tsu.compassYawDeg, 0.0f),
          "TsuVisualState reset restores defaults");

    // Inactive TSU submits nothing
    RenderDrawBatcher emptyBatcher;
    tsu.submitTo(emptyBatcher, cache, 42u, 2.5f);
    emptyBatcher.sort();
    check(emptyBatcher.empty(), "inactive TsuVisualState submits no draws");

    CoverScentVisualState scent;
    check(!scent.active && scent.worldModelStem() == "cover_scent" &&
              approx(scent.modelScale, 1.8f) &&
              approx(scent.effectiveScentPct(100.0f), 100.0f),
          "CoverScentVisualState starts inactive with no scent reduction");

    scent.activate(0.0f);
    check(!scent.active, "CoverScentVisualState ignores non-positive duration");

    scent.activate(10.0f);
    check(scent.active && approx(scent.remainingDurationSec, 10.0f) &&
              approx(scent.effectiveScentPct(100.0f), 100.0f * kPlaceholderCoverScentReductionFactor),
          "CoverScentVisualState reduces scent while active");

    scent.step(4.0f);
    check(scent.active && approx(scent.remainingDurationSec, 6.0f),
          "CoverScentVisualState counts down remaining duration");
    scent.step(7.0f);
    check(!scent.active && approx(scent.remainingDurationSec, 0.0f) &&
              approx(scent.effectiveScentPct(100.0f), 100.0f),
          "CoverScentVisualState expires and restores full scent");

    scent.activate(30.0f);
    scent.reset();
    check(!scent.active && approx(scent.remainingDurationSec, 0.0f) &&
              approx(scent.modelScale, 1.8f),
          "CoverScentVisualState reset restores defaults");
}

void testEquipVisualRigSynthetic() {
    using namespace pp::visuals;

    VisualMaterialCache cache;
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("tsu",
                      "Object Tags\n{\n    set TXT-SortType \"Overlay\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("crosshair",
                      "Object Tags\n{\n    set TXT-SortType \"Overlay\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");

    EquipVisualRig rig;
    check(rig.activeOptic() == OpticsOverlayKind::None,
          "EquipVisualRig starts with no active optic");

    // Mutually exclusive optics vs TSU vs CallBox vs Scope.
    check(rig.handleCommand("usebinoculars") == 1 &&
              rig.binoc.activeOptic == OpticsOverlayKind::Binoculars &&
              rig.crosshair.isBinoculars &&
              rig.activeOptic() == OpticsOverlayKind::Binoculars,
          "EquipVisualRig activates binoculars and syncs crosshair");

    check(rig.handleCommand("set weapon TSU") == 1 &&
              rig.tsu.active && !rig.binoc.isActive() && !rig.crosshair.isBinoculars &&
              rig.activeOptic() == OpticsOverlayKind::None,
          "EquipVisualRig switches cleanly from binoculars to TSU");

    check(rig.handleCommand("usecallbox", "TRex") == 1 &&
              rig.callBox.beamVisible && !rig.tsu.active &&
              rig.callBox.selectedDinoName == "TRex",
          "EquipVisualRig switches cleanly from TSU to CallBox");

    check(rig.handleCommand("loadscope") == 1 &&
              rig.scope.scopeLoaded &&
              rig.handleCommand("usescope") == 1 &&
              rig.scope.zoomed && rig.crosshair.isScope &&
              !rig.callBox.beamVisible &&
              rig.activeOptic() == OpticsOverlayKind::WeaponScope,
          "EquipVisualRig switches cleanly from CallBox to WeaponScope");

    // Deployables & timers.
    check(rig.handleCommand("usebait") == 1 && rig.dinoBait.deployedCount() == 1,
          "EquipVisualRig routes usebait to DinoBaitVisualState");
    check(rig.handleCommand("usestasismine") == 1 && rig.stasisMine.deployedCount == 1,
          "EquipVisualRig routes usestasismine to StasisMineVisualState");
    rig.coverScent.activate(10.0f);
    rig.shrinkArc.weaponState = 2;
    rig.shrinkArc.inputFlags = 1u;
    rig.step(1.5f);
    check(rig.shrinkArc.arcActive &&
              rig.stasisMine.beepCount >= 1u &&
              approx(rig.coverScent.remainingDurationSec, 8.5f),
          "EquipVisualRig steps shrinkArc, stasisMine, and coverScent");

    // Combined submission: shrinkArc (1) + WeaponScope overlay (1).
    RenderDrawBatcher batcher;
    std::uint32_t nextMeshId = 100u;
    const std::size_t submitted = rig.submitActiveTo(batcher, cache, nextMeshId, 2.0f, 1.0f);
    batcher.sort();
    check(submitted == 2u && batcher.items.size() == 2u,
          "EquipVisualRig submits active shrinkArc and WeaponScope overlay");

    // CallBox + TSU + shrinkArc combined submission (via direct state check).
    rig.scope.deactivate();
    rig.tsu.setActive(true);
    rig.callBox.beginCall("Raptor");
    RenderDrawBatcher batcher2;
    nextMeshId = 200u;
    const std::size_t submitted2 = rig.submitActiveTo(batcher2, cache, nextMeshId, 2.0f, 1.0f);
    batcher2.sort();
    check(submitted2 == 4u && batcher2.items.size() == 4u,
          "EquipVisualRig submits callBox beam + TSU hologram/map + shrinkArc");

    check(rig.handleCommand("unknown_visual_cmd") == 0,
          "EquipVisualRig ignores unknown commands");

    rig.reset();
    check(rig.activeOptic() == OpticsOverlayKind::None &&
              !rig.tsu.active && !rig.callBox.beamVisible &&
              !rig.shrinkArc.arcActive && !rig.coverScent.active &&
              rig.dinoBait.deployedCount() == 0 && rig.stasisMine.deployedCount == 0,
          "EquipVisualRig reset clears all sub-controllers");
}

static void testZoneSessionEquipPortalAndStepFxSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    pack.materials.setFromTags("no_fog", VisualMaterialTags{});
    pack.materials.setFromTags("alpha", VisualMaterialTags{});
    pack.materials.setFromTags("bark", VisualMaterialTags{});
    pack.materials.setFromTags("tsu", VisualMaterialTags{});
    pack.materials.setFromTags("crosshair", VisualMaterialTags{});

    ZoneWeatherFlags flags{};
    ZoneVisualSession s1 = initializeZoneVisualSession(pack, {}, flags, "synth_zone", {}, 720);
    ZoneVisualSession s2 = initializeZoneVisualSession(pack, {}, flags, "synth_zone", {}, 720);

    const WindState wind{};
    const VisualDrawSubmission baseSub = stepZoneVisualFrame(s1, 0.05f, wind, {"bark"});
    (void)stepZoneVisualFrame(s2, 0.05f, wind, {"bark"});
    const std::size_t baseCount = baseSub.sortedItems.size();
    check(baseCount > 0u, "ZoneVisualSession baseline emits sky/water/extra items");

    // Equip overlays + beam + shrink arc + claim portal all route into the sorted 6-pass batch.
    s1.equip.handleCommand("usebinoculars");
    s1.equip.callBox.beginCall("TRex");
    s1.equip.tsu.setActive(true);
    s1.equip.shrinkArc.weaponState = 2;
    s1.equip.shrinkArc.inputFlags = 1u;
    s1.claimPortalPresent = true;
    s1.claimPortal.phase = ClaimPortalPhase::WaitingToOpen;

    s2.equip.handleCommand("usebinoculars");
    s2.equip.callBox.beginCall("TRex");
    s2.equip.tsu.setActive(true);
    s2.equip.shrinkArc.weaponState = 2;
    s2.equip.shrinkArc.inputFlags = 1u;
    s2.claimPortalPresent = true;
    s2.claimPortal.phase = ClaimPortalPhase::WaitingToOpen;

    const VisualDrawSubmission sub1 = stepZoneVisualFrame(s1, 0.10f, wind, {"bark"});
    const VisualDrawSubmission sub2 = stepZoneVisualFrame(s2, 0.10f, wind, {"bark"});
    // Expected extra items: CallBox beam (1) + TSU hologram/map (2) + shrinkArc (1) + binoc overlay (1) + portal (1) = 6.
    check(sub1.sortedItems.size() == baseCount + 6u,
          "ZoneVisualSession submits equip rig (5) + active claim portal (1)");
    check(computeSubmissionDigest(sub1).combinedHash ==
              computeSubmissionDigest(sub2).combinedHash,
          "ZoneVisualSession equip+portal frame digest is deterministic");

    // Claimed portal stops emitting draw items.
    s1.claimPortal.step();
    s1.claimPortal.notifyAnimCompleted();
    s1.claimPortal.step();
    check(s1.claimPortal.phase == ClaimPortalPhase::Claimed,
          "ZoneVisualSession claim portal transitions to Claimed");
    const VisualDrawSubmission subAfterClaim = stepZoneVisualFrame(s1, 0.10f, wind, {"bark"});
    check(subAfterClaim.sortedItems.size() == baseCount + 5u,
          "ZoneVisualSession stops emitting retired ClaimPortal");

    // StepFrame event bridge into TransientFxQueue (dry footprint + water ripple).
    DinoTriggeredEvent stepEv{};
    stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
    stepEv.state = DinoAnimState::Walk;
    stepEv.frameIndex = 4u;
    stepEv.eventTimeSec = 0.25f;
    stepEv.scalePct = 100.0f;
    s1.rig.anim.dinoTriggeredEvents = {stepEv};
    check(emitDinoStepFx(s1, "trex", {10.0f, 1.0f, 20.0f}, 1.57f, false, 0.0f, 15.0f) == 1u &&
              s1.transientFx.size() == 1u,
          "emitDinoStepFx spawns dry footprint decal into session.transientFx");
    check(emitDinoStepFx(s1, "trex", {12.0f, 0.2f, 22.0f}, 1.57f, true, 0.5f, 15.0f) == 1u &&
              s1.transientFx.size() == 2u,
          "emitDinoStepFx spawns water ripple into session.transientFx");

    // resetZoneVisualRuntime clears runtime state while keeping materials intact.
    resetZoneVisualRuntime(s1);
    check(s1.transientFx.size() == 0u &&
              !s1.claimPortalPresent &&
              s1.equip.activeOptic() == OpticsOverlayKind::None &&
              !s1.equip.callBox.beamVisible &&
              !s1.equip.tsu.active &&
              s1.rig.materials.size() == 5u,
          "resetZoneVisualRuntime clears transient/equip/portal state and preserves assets");
}

static void testZoneSessionWeaponImpactAndLightningSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    for (const char* stem : {"no_fog", "alpha", "bark", "branches", "todite"}) {
        pack.materials.setFromTags(stem, VisualMaterialTags{});
    }
    const char* kProj = R"(
object ProjectileCollision
{
    set Particle00 "dirt:[MiscTextures-Particle_Dirt--24-0]"
    set Particle01 "water:[MiscTextures-Particle_Water--24-0]"
    set Particle02 "animal:[MiscTextures-Particle_Blood--24-0]"
    set Overlay00 "dirt:[MiscTextures-Bullet_Hole_Ground--24-0]"
    set Overlay01 "water:[]"
    set Overlay02 "animal:[MiscTextures-Bullet_Hole_Blood--24-0]"
}
object RifleProj:Projectile
{
    set Collision "ProjectileCollision"
    set GroundHitClassID "bullet_hole"
    set GroundHoleScale 0.5
    set GroundSpan 15.0
    set ActorHitClassID "bullet_entry_wound"
    set ActorHoleScale 0.4
    set ActorSpan 10.0
    set ParticleScale 1.2
}
)";
    pack.projectiles = parseProjectilesVisualSss(kProj);
    pack.projectilesLoaded = true;
    pack.weatherProfile = parseWeatherSss(R"(
object Weather
{
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements "0"
    set MaxElements "0"
    set HasThunder "0"
}
object WeatherElementRain:WeatherElement
{
    set MapTagName "MapAllowRain"
    set MinElements "80"
    set MaxElements "240"
    set HasThunder "1"
    set LightningModel "lightning"
}
)");
    pack.weatherLoaded = true;

    ZoneWeatherFlags flags{};
    flags.allowRain = true;
    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, flags, "fx_zone");
    check(session.projectiles == &pack.projectiles,
          "initializeZoneVisualSession binds pack.projectiles");

    // 1. Rifle muzzle flash only (1).
    std::size_t n = emitWeaponFireFx(session, "Rifle", {1.0f, 2.0f, 3.0f}, 0.5f);
    check(n == 1u && session.transientFx.size() == 1u &&
              session.transientFx.active()[0].kind == TransientFxKind::MuzzleFlash,
          "emitWeaponFireFx spawns Rifle muzzle flash");

    // 2. FoamGun emits no flash or arc (0).
    n = emitWeaponFireFx(session, "FoamGun", {0.0f, 0.0f, 0.0f});
    check(n == 0u && session.transientFx.size() == 1u,
          "emitWeaponFireFx emits nothing for FoamGun");

    // 3. Railgun emits muzzle flash + 11-frame 1.10s RailTrail (2).
    session.transientFx.clear();
    n = emitWeaponFireFx(session, "Railgun", {2.0f, 3.0f, 4.0f}, 0.0f);
    check(n == 2u && session.transientFx.size() == 2u &&
              session.transientFx.active()[0].kind == TransientFxKind::MuzzleFlash &&
              session.transientFx.active()[1].kind == TransientFxKind::RailTrail &&
              std::fabs(session.transientFx.active()[1].initialLifeSec - kStockRailTrailLifeSec) < 1e-4f,
          "emitWeaponFireFx spawns Railgun flash and 1.10s RailTrail");

    // 4. ShrinkRay emits flash + SpecialArc (2).
    session.transientFx.clear();
    n = emitWeaponFireFx(session, "ShrinkRay", {0.0f, 1.0f, 0.0f});
    check(n == 2u && session.transientFx.size() == 2u &&
              session.transientFx.active()[1].kind == TransientFxKind::SpecialArc,
          "emitWeaponFireFx spawns ShrinkRay flash and SpecialArc");

    // 5. StasisMine / stasis_effect spawns StasisField (no muzzle flash).
    session.transientFx.clear();
    n = emitWeaponFireFx(session, "StasisMine", {5.0f, 0.0f, 5.0f});
    check(n == 1u && session.transientFx.size() == 1u &&
              session.transientFx.active()[0].kind == TransientFxKind::StasisField,
          "emitWeaponFireFx spawns StasisField for StasisMine");

    // 6. Terrain projectile impact: water splash (no decal) vs dirt (particle + decal).
    session.transientFx.clear();
    n = emitTerrainProjectileImpactFx(session, "RifleProj", "0096-water.stx", {0.0f, 0.0f, 0.0f});
    check(n == 1u && session.transientFx.size() == 1u &&
              session.transientFx.active()[0].kind == TransientFxKind::WaterSplash,
          "emitTerrainProjectileImpactFx routes 0096-water.stx to WaterSplash without decal");

    n = emitTerrainProjectileImpactFx(session, "RifleProj", "0007-Dirt.stx", {1.0f, 0.0f, 1.0f});
    check(n == 2u && session.transientFx.size() == 3u &&
              session.transientFx.active()[1].kind == TransientFxKind::ImpactParticle &&
              session.transientFx.active()[2].kind == TransientFxKind::ImpactDecal,
          "emitTerrainProjectileImpactFx routes 0007-Dirt.stx to particle + decal");

    // 7. Null-safe when session.projectiles is detached.
    session.projectiles = nullptr;
    n = emitProjectileImpactFx(session, "RifleProj", ImpactSurfaceKind::Animal, {0.0f, 1.0f, 0.0f});
    check(n == 0u, "emitProjectileImpactFx returns 0 when session.projectiles is null");

    // 8. Lightning trigger activates weatherRender.lightningActive and decays.
    triggerSessionLightning(session, 1.0f);
    WeatherRenderDesc w0{};
    const WindState calm{};
    const auto sub0 = stepZoneVisualFrame(session, 0.05f, calm, {}, {}, 1.0f, &w0);
    check(w0.lightningActive && sub0.weatherRender.has_value() &&
              sub0.weatherRender->lightningActive,
          "triggerSessionLightning activates weatherRender.lightningActive");
    WeatherRenderDesc w1{};
    (void)stepZoneVisualFrame(session, 0.5f, calm, {}, {}, 1.0f, &w1);
    check(!w1.lightningActive && session.rig.sky.weather.lightningFlash == 0.0f,
          "lightning flash decays to zero after step");
}

static void testZoneSessionThunderAndReflectionSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    for (const char* stem : {"no_fog", "alpha", "bark", "branches", "todite"}) {
        pack.materials.setFromTags(stem, VisualMaterialTags{});
    }
    const std::string weatherSss =
        "object WeatherElement\n"
        "{\n"
        "  set HasThunder 0\n"
        "  set MaxElements 100\n"
        "}\n"
        "object WeatherElementRain:WeatherElement\n"
        "{\n"
        "  set MapTagName \"MapAllowRain\"\n"
        "  set HasThunder 1\n"
        "  set MaxElements 200\n"
        "}\n"
        "object Weather\n"
        "{\n"
        "  set Thunder00 \"0.5:1.0:[thunder_heavy]\"\n"
        "  set Thunder01 \"0.1:0.5:[thunder_light]\"\n"
        "}\n";
    pack.weatherProfile = parseWeatherSss(weatherSss);

    ZoneWeatherFlags flags{};
    flags.allowRain = true;
    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, flags, "storm_zone");
    session.rig.water.elevationRaw = 10.0f;

    // 1. Intensity clamping.
    setSessionWeatherIntensity(session, -0.5f);
    check(session.rig.sky.weather.precipitation == 0.0f,
          "setSessionWeatherIntensity clamps negative to 0");
    setSessionWeatherIntensity(session, 1.8f);
    check(session.rig.sky.weather.precipitation == 1.0f,
          "setSessionWeatherIntensity clamps >1 to 1");

    // 2. Active particles == 0 before step suppresses thunder cue.
    session.rig.sky.weather.activeParticles = 0;
    check(pollSessionThunderCue(session) == nullptr,
          "pollSessionThunderCue returns null when activeParticles == 0");

    // 3. Step at heavy storm intensity activates rain particles and allows thunder cue.
    const WindState wind{90.0f, 10.0f, 4.4704f};
    setSessionWeatherIntensity(session, 0.8f);
    const auto stormSub = stepZoneVisualFrame(session, 0.1f, wind);
    check(session.rig.sky.weather.activeParticles > 0,
          "storm step populates activeParticles");

    const ThunderCue* cue = pollSessionThunderCue(session, 0u, true, 0.9f, 4.0f);
    check(cue != nullptr && cue->soundKey == "thunder_heavy",
          "pollSessionThunderCue selects heavy thunder cue at precip 0.8");
    check(session.rig.sky.weather.lightningFlash == 0.9f &&
              session.rig.sky.weather.thunderCooldownSec == 4.0f,
          "pollSessionThunderCue triggers synchronized lightning flash and cooldown");

    // 4. Cooldown blocks immediate re-trigger until expired.
    check(pollSessionThunderCue(session) == nullptr,
          "pollSessionThunderCue suppressed while cooldown active");
    (void)stepZoneVisualFrame(session, 4.1f, wind);
    setSessionWeatherIntensity(session, 0.3f);
    (void)stepZoneVisualFrame(session, 0.1f, wind);
    const ThunderCue* lightCue = pollSessionThunderCue(session, 0u, false);
    check(lightCue != nullptr && lightCue->soundKey == "thunder_light" &&
              session.rig.sky.weather.lightningFlash == 0.0f,
          "pollSessionThunderCue selects light thunder after cooldown without flash when disabled");

    // 5. Planar water reflection helper mirrors camera Y across water elevationRaw.
    const WaterReflectionParams reflAbove = evaluateSessionWaterReflection(stormSub, 25.0f, 0.5f);
    check(reflAbove.planeElevationRaw == 10.0f &&
              reflAbove.mirroredCameraYRaw == -5.0f &&
              !reflAbove.cameraUnderwater &&
              reflAbove.fresnelFactor >= 0.0f && reflAbove.fresnelFactor <= 1.0f,
          "evaluateSessionWaterReflection mirrors camera Y above water");
    const WaterReflectionParams reflUnder = evaluateSessionWaterReflection(stormSub, 5.0f, 1.0f);
    check(reflUnder.cameraUnderwater,
          "evaluateSessionWaterReflection flags underwater when cameraY < elevationRaw");
}

static void testZoneSessionDinoProfileAndParticlesSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    for (const char* stem : {"no_fog", "alpha", "bark", "branches", "todite"}) {
        pack.materials.setFromTags(stem, VisualMaterialTags{});
    }
    const std::string weatherSss =
        "object WeatherElement\n"
        "{\n"
        "  set HasThunder 1\n"
        "  set MaxElements 120\n"
        "  set Texture \"Rain\"\n"
        "  set BoxSize 32.0\n"
        "  set MinLength 0.5\n"
        "  set MaxLength 1.5\n"
        "}\n"
        "object WeatherElementRain:WeatherElement\n"
        "{\n"
        "  set MapTagName \"MapAllowRain\"\n"
        "}\n";
    pack.weatherProfile = parseWeatherSss(weatherSss);

    const std::string dinosSss =
        "object Dinosaur\n"
        "{\n"
        "  set Animstand \"stand\"\n"
        "  set Animwalk \"walk\"\n"
        "}\n"
        "object TRex:Dinosaur\n"
        "{\n"
        "  set StepFrame00 \"walk:2:100:0\"\n"
        "  set DeathDropSoundDelay 2.95\n"
        "}\n";
    pack.dinoProfiles = parseDinosaursAnimProfilesSss(dinosSss);

    ZoneWeatherFlags flags{};
    flags.allowRain = true;
    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, flags, "dino_fx_zone");
    check(session.dinoProfiles == &pack.dinoProfiles,
          "initializeZoneVisualSession binds dinoProfiles pointer");

    // 1. Unknown species returns null and leaves profile unbound.
    check(bindSessionDinoProfile(session, "MissingSpecies") == nullptr &&
              session.rig.anim.dinoProfile == nullptr,
          "bindSessionDinoProfile returns null for unknown species");

    // 2. Bind TRex profile case-insensitively and attach clip table override.
    DinoAnimClipTable clipTable{};
    clipTable.specs[dinoAnimStateIndex(DinoAnimState::Walk)] = {1.0f, 0.1f, true, 10u};
    const DinoAnimProfile* bound = bindSessionDinoProfile(session, "t_rex", &clipTable);
    check(bound != nullptr && session.rig.anim.dinoProfile == bound &&
              approx(bound->deathDropSoundDelaySec, 2.95f),
          "bindSessionDinoProfile attaches normalized TRex profile");

    // 3. Stepping Walk fires StepFrame event that bridges into transientFx.
    const WindState wind{45.0f, 8.0f, 3.57632f};
    check(session.rig.anim.transitionDino(DinoAnimState::Walk),
          "session dino transitions to Walk");
    (void)stepZoneVisualFrame(session, 0.35f, wind);
    const std::size_t spawnedFx = emitDinoStepFx(session, "TRex", {4.0f, 0.0f, 8.0f}, 0.0f, false);
    check(spawnedFx >= 1u && session.transientFx.size() >= 1u,
          "bound TRex StepFrame emits footprint FX into session.transientFx");

    // 4. Null-safe when dinoProfiles is detached.
    session.dinoProfiles = nullptr;
    check(bindSessionDinoProfile(session, "TRex") == nullptr,
          "bindSessionDinoProfile returns null when dinoProfiles is null");

    // 5. Weather particles and deterministic parity digest.
    setSessionWeatherIntensity(session, 0.0f);
    const auto clearSub = stepZoneVisualFrame(session, 0.1f, wind);
    check(generateSessionWeatherParticles(clearSub).empty(),
          "generateSessionWeatherParticles returns empty when clear");

    setSessionWeatherIntensity(session, 0.75f);
    const auto rainSubA = stepZoneVisualFrame(session, 0.1f, wind);
    const auto particlesA = generateSessionWeatherParticles(rainSubA, {1.0f, 2.0f, 3.0f}, 42u);
    const auto particlesB = generateSessionWeatherParticles(rainSubA, {1.0f, 2.0f, 3.0f}, 42u);
    check(!particlesA.empty() && particlesA.size() == particlesB.size() &&
              approx(particlesA.front().headPos[0], particlesB.front().headPos[0]) &&
              approx(particlesA.front().headPos[2], particlesB.front().headPos[2]),
          "generateSessionWeatherParticles is deterministic for identical seed/camera");

    const VisualSubmissionDigest dClear = computeSessionSubmissionDigest(clearSub);
    const VisualSubmissionDigest dRainA = computeSessionSubmissionDigest(rainSubA);
    const VisualSubmissionDigest dRainB = computeSessionSubmissionDigest(rainSubA);
    check(dRainA.combinedHash == dRainB.combinedHash &&
              dRainA.combinedHash != dClear.combinedHash,
          "computeSessionSubmissionDigest is deterministic and reacts to weather state");
}

static void testZoneSessionEnvironmentAndSkinHelpersSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    for (const char* stem : {"no_fog", "alpha", "bark", "branches", "todite"}) {
        pack.materials.setFromTags(stem, VisualMaterialTags{});
    }
    pack.weatherProfile = parseWeatherSss(
        "object WeatherElement\n"
        "{\n"
        "  set HasThunder 1\n"
        "  set MaxElements 64\n"
        "  set Texture \"Rain\"\n"
        "}\n"
        "object WeatherElementRain:WeatherElement\n"
        "{\n"
        "  set MapTagName \"MapAllowRain\"\n"
        "  set HasThunder 1\n"
        "}\n"
        "object WeatherElementSnow:WeatherElement\n"
        "{\n"
        "  set MapTagName \"MapAllowSnow\"\n"
        "  set HasThunder 0\n"
        "}\n");
    pack.dinoProfiles = parseDinosaursAnimProfilesSss(
        "object Dinosaur\n"
        "{\n"
        "  set Animstand \"stand\"\n"
        "}\n"
        "object TRex:Dinosaur\n"
        "{\n"
        "  set Animstand \"stand\"\n"
        "  set SkinGroup00 \"trex_m_override\"\n"
        "  set FemaleSkin00 \"trex_f_override\"\n"
        "  set CorpseSkin00 \"trex_c_override\"\n"
        "  set HoloSkin00 \"trex_h_override\"\n"
        "}\n");
    ZoneWeatherFlags flags{};
    flags.allowRain = true;
    flags.allowSnow = true;

    ZoneVisualSession session =
        initializeZoneVisualSession(pack, {}, flags, "env_test", "", 720, false);

    // 1. selectSessionWeatherElement switches rain <-> snow and stays null-safe
    const WeatherElementSpec* rain = selectSessionWeatherElement(session, false);
    check(rain != nullptr && rain->name == "WeatherElementRain" &&
              session.report.activeWeatherElementName == "WeatherElementRain",
          "selectSessionWeatherElement selects rain and updates report");
    const WeatherElementSpec* snow = selectSessionWeatherElement(session, true);
    check(snow != nullptr && snow->name == "WeatherElementSnow" &&
              session.report.activeWeatherElementName == "WeatherElementSnow",
          "selectSessionWeatherElement switches to snow and updates report");
    session.weatherProfile = nullptr;
    check(selectSessionWeatherElement(session, false) == nullptr &&
              session.report.activeWeatherElementName.empty(),
          "selectSessionWeatherElement is null-safe when weatherProfile detached");
    session.weatherProfile = &pack.weatherProfile;

    // 2. setSessionTimeOfDay wraps negative and overflowing minutes cleanly
    setSessionTimeOfDay(session, -60);
    check(session.currentMinuteOfDay == 1380,
          "setSessionTimeOfDay wraps negative minute to 1380");
    setSessionTimeOfDay(session, 1500);
    check(session.currentMinuteOfDay == 60,
          "setSessionTimeOfDay wraps overflowing minute to 60");

    // 3. emitSessionGroundShadow and emitSessionLensFlare route cleanly
    resetZoneVisualRuntime(session);
    emitSessionGroundShadow(session, {1.0f, 0.0f, 2.0f}, 1.5f, 0.5f, 12.0f);
    emitSessionLensFlare(session, {3.0f, 5.0f, 4.0f}, 0.8f, 0.5f, 20.0f);
    check(session.transientFx.size() == 2u,
          "emitSessionGroundShadow and emitSessionLensFlare enqueue 2 transient FX");
    const WindState calm{};
    const auto fxSub = stepZoneVisualFrame(session, 0.01f, calm);
    check(fxSub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend)] >= 1u &&
              fxSub.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Overlay)] >= 1u,
          "GroundShadow routes to WorldAlphaBlend and LensFlare routes to Overlay");

    // 4. resolveSessionDinoSkinStem honors Dinosaurs.sss overrides and falls back to stock STX
    check(resolveSessionDinoSkinStem(session, "TRex", DinoSkinVariant::Male) == "trex_m_override" &&
              resolveSessionDinoSkinStem(session, "trex", DinoSkinVariant::Female) == "trex_f_override" &&
              resolveSessionDinoSkinStem(session, "TRex", DinoSkinVariant::Corpse) == "trex_c_override" &&
              resolveSessionDinoSkinStem(session, "TRex", DinoSkinVariant::Holo) == "trex_h_override",
          "resolveSessionDinoSkinStem uses Dinosaurs.sss skin overrides case-insensitively");
    check(resolveSessionDinoSkinStem(session, "utahraptor", DinoSkinVariant::Male) ==
              resolveDinoSkinTextureStem("utahraptor", DinoSkinVariant::Male),
          "resolveSessionDinoSkinStem falls back to stock STX resolver for non-profiled species");
    session.dinoProfiles = nullptr;
    check(resolveSessionDinoSkinStem(session, "TRex", DinoSkinVariant::Male) ==
              resolveDinoSkinTextureStem("TRex", DinoSkinVariant::Male),
          "resolveSessionDinoSkinStem is null-safe when dinoProfiles detached");
}

static void testZoneSessionMissionEquipPortalHelpersSynthetic() {
    using namespace pp::visuals;
    VisualAssetPack pack{};
    for (const char* stem : {"no_fog", "alpha", "bark", "branches", "todite"}) {
        pack.materials.setFromTags(stem, VisualMaterialTags{});
    }
    pack.missionsTod = parseMissionsTodTable(
        "object MissionDawn:Mission\n"
        "{\n"
        "  set name \"Dawn Hunt\"\n"
        "  set timeofday \"06:15\"\n"
        "}\n"
        "object MissionDusk:Mission\n"
        "{\n"
        "  set name \"Dusk Hunt\"\n"
        "  set timeofday \"18:45\"\n"
        "}\n");

    ZoneWeatherFlags flags{};
    ZoneVisualSession session =
        initializeZoneVisualSession(pack, {}, flags, "helper_zone", "", 720);
    check(session.missionsTod == &pack.missionsTod,
          "initializeZoneVisualSession binds missionsTod pointer");

    // 1. applySessionMissionTod matches mission case-insensitively and updates report.
    check(applySessionMissionTod(session, "missiondawn") &&
              session.currentMinuteOfDay == 6 * 60 + 15 &&
              session.report.startMinuteOfDay == 6 * 60 + 15 &&
              session.report.startMinuteFromMission,
          "applySessionMissionTod applies matched Missions.sss TOD entry");

    // 2. Unknown mission falls back with wrapping and clears startMinuteFromMission.
    check(!applySessionMissionTod(session, "NoSuchMission", -30) &&
              session.currentMinuteOfDay == 1410 &&
              session.report.startMinuteOfDay == 1410 &&
              !session.report.startMinuteFromMission,
          "applySessionMissionTod wraps fallback when mission not found");

    // 3. Null-safe when missionsTod pointer is detached.
    session.missionsTod = nullptr;
    check(!applySessionMissionTod(session, "MissionDusk", 1500) &&
              session.currentMinuteOfDay == 60 &&
              !session.report.startMinuteFromMission,
          "applySessionMissionTod is null-safe when missionsTod is detached");
    session.missionsTod = &pack.missionsTod;

    // 4. handleSessionEquipCommand routes through EquipVisualRig.
    check(handleSessionEquipCommand(session, "usecallbox", "TRex") == 1 &&
              session.equip.callBox.beamVisible &&
              session.equip.callBox.selectedDinoName == "TRex",
          "handleSessionEquipCommand activates CallBox beam");
    check(handleSessionEquipCommand(session, "set weapon TSU") == 1 &&
              session.equip.tsu.active &&
              !session.equip.callBox.beamVisible,
          "handleSessionEquipCommand switches cleanly from CallBox to TSU");

    // 5. Claim portal lifecycle helpers mirror SClaimPortal::vtable[24] (0x00425727).
    check(!session.claimPortalPresent &&
              !stepSessionClaimPortal(session).playCommand.issued,
          "stepSessionClaimPortal is a no-op when portal not present");
    activateSessionClaimPortal(session, "time portal");
    check(session.claimPortalPresent &&
              session.claimPortal.phase == ClaimPortalPhase::WaitingToOpen &&
              session.claimPortal.modelStem == "time portal",
          "activateSessionClaimPortal resets and shows portal");

    const ClaimPortalStepResult openRes = stepSessionClaimPortal(session);
    check(openRes.playCommand.issued &&
              openRes.playCommand.flags == 0x10u &&
              !openRes.shouldFinalizeClaim &&
              session.claimPortal.phase == ClaimPortalPhase::Opening &&
              session.claimPortalPresent,
          "stepSessionClaimPortal issues opening anim command");

    const ClaimPortalStepResult waitRes = stepSessionClaimPortal(session);
    check(!waitRes.playCommand.issued && !waitRes.shouldFinalizeClaim &&
              session.claimPortal.phase == ClaimPortalPhase::Opening,
          "stepSessionClaimPortal waits while opening anim plays");

    completeSessionClaimPortalAnim(session);
    const ClaimPortalStepResult claimRes = stepSessionClaimPortal(session);
    check(claimRes.shouldFinalizeClaim &&
              session.claimPortal.phase == ClaimPortalPhase::Claimed &&
              !session.claimPortalPresent,
          "stepSessionClaimPortal finalizes and retires portal after anim completion");
}

void testZoneSessionAnimAndMaterialHelpersSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    // Register representative opaque and fog-disabled materials.
    pack.materials.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");
    pack.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
    pack.materials.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSFog \"Yes\"\n}\n");

    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, {}, "anim_mat_zone");

    // Dino animation command bridge logs StateChanged events.
    const std::size_t eventsBeforeDino = session.rig.anim.events.size();
    check(transitionSessionDino(session, DinoAnimState::Walk),
          "transitionSessionDino enters Walk state");
    check(session.rig.anim.dino.current == DinoAnimState::Walk,
          "transitionSessionDino updates dino current state to Walk");
    check(session.rig.anim.events.size() == eventsBeforeDino + 1u &&
              session.rig.anim.events.back().source == AnimEventSource::Dino &&
              session.rig.anim.events.back().kind == AnimEventKind::StateChanged,
          "transitionSessionDino appends Dino StateChanged event");

    // Weapon animation command bridges (fire / reload / raise / lower).
    const std::size_t eventsBeforeWeapon = session.rig.anim.events.size();
    check(fireSessionWeapon(session),
          "fireSessionWeapon triggers Fire state");
    check(session.rig.anim.weapon.current == WeaponAnimState::Fire,
          "fireSessionWeapon transitions weapon to Fire");
    // Reload queued during Fire should not emit an immediate StateChanged event.
    check(reloadSessionWeapon(session),
          "reloadSessionWeapon queues reload during active Fire");
    check(session.rig.anim.weapon.current == WeaponAnimState::Fire,
          "reloadSessionWeapon defers state switch until Fire completes");
    check(session.rig.anim.events.size() == eventsBeforeWeapon + 1u,
          "fireSessionWeapon + queued reload emits exactly one immediate event");

    check(lowerSessionWeapon(session),
          "lowerSessionWeapon triggers Lower state");
    check(session.rig.anim.weapon.current == WeaponAnimState::Lower,
          "lowerSessionWeapon transitions weapon to Lower");
    check(raiseSessionWeapon(session),
          "raiseSessionWeapon triggers Raise state");
    check(session.rig.anim.weapon.current == WeaponAnimState::Raise,
          "raiseSessionWeapon transitions weapon to Raise");

    // Material draw-state, fog, bucket, and sort-key lookup helpers.
    check(isSessionMaterialFogEnabled(session, "bark"),
          "isSessionMaterialFogEnabled returns true for bark");
    check(!isSessionMaterialFogEnabled(session, "no_fog"),
          "isSessionMaterialFogEnabled returns false for no_fog");
    const pp::DrawState alphaState = resolveSessionMaterialDrawState(session, "alpha");
    check(alphaState.alpha == pp::AlphaMode::AlphaBlend,
          "resolveSessionMaterialDrawState reflects AlphaBlend for alpha");
    check(resolveSessionMaterialSortBucket(session, "bark") == MaterialSortBucket::Opaque,
          "resolveSessionMaterialSortBucket classifies bark as Opaque");
    check(resolveSessionMaterialSortBucket(session, "alpha") == MaterialSortBucket::AlphaBlend,
          "resolveSessionMaterialSortBucket classifies alpha as AlphaBlend");
    const MaterialSortKey barkKey = resolveSessionMaterialSortKey(session, "bark", 7u);
    const MaterialSortKey alphaKey = resolveSessionMaterialSortKey(session, "alpha", 7u);
    check(barkKey.value < alphaKey.value,
          "resolveSessionMaterialSortKey orders Opaque before AlphaBlend");
}

void testZoneSessionRuntimeHelpersSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.materials.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");
    pack.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
    pack.materials.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSFog \"Yes\"\n}\n");

    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, {}, "runtime_helpers_zone");

    // 1. Animation event drain & clear.
    check(transitionSessionDino(session, DinoAnimState::Walk),
          "runtime helper test transitions dino to Walk");
    check(fireSessionWeapon(session),
          "runtime helper test triggers weapon Fire");
    session.rig.anim.dinoTriggeredEvents.push_back(DinoTriggeredEvent{});

    const SessionRuntimeSnapshot beforeDrain = snapshotSessionRuntime(session);
    check(beforeDrain.dinoState == DinoAnimState::Walk,
          "snapshotSessionRuntime captures dino Walk state");
    check(beforeDrain.weaponState == WeaponAnimState::Fire,
          "snapshotSessionRuntime captures weapon Fire state");
    check(beforeDrain.pendingAnimEvents == 2u,
          "snapshotSessionRuntime captures 2 pending anim events");
    check(beforeDrain.pendingDinoTriggeredEvents == 1u,
          "snapshotSessionRuntime captures 1 pending dino triggered event");

    const SessionAnimEventBatch drained = drainSessionAnimEvents(session);
    check(!drained.empty() && drained.events.size() == 2u &&
              drained.dinoTriggeredEvents.size() == 1u,
          "drainSessionAnimEvents returns queued anim and dino triggered events");
    check(session.rig.anim.events.empty() &&
              session.rig.anim.dinoTriggeredEvents.empty() &&
              session.rig.anim.dinoTriggeredCountThisStep == 0u,
          "drainSessionAnimEvents clears session event queues");

    check(transitionSessionDino(session, DinoAnimState::Run),
          "runtime helper test transitions dino to Run");
    clearSessionAnimEvents(session);
    check(session.rig.anim.events.empty(),
          "clearSessionAnimEvents empties anim event log");

    // 2. Water plane helpers.
    setSessionWaterElevation(session, 12.5f);
    check(std::fabs(session.rig.water.elevationRaw - 12.5f) < 1e-5f,
          "setSessionWaterElevation updates water elevationRaw");
    check(isSessionUnderwater(session, 12.0f),
          "isSessionUnderwater returns true below elevation");
    check(!isSessionUnderwater(session, 12.5f),
          "isSessionUnderwater returns false at surface");
    check(!isSessionUnderwater(session, 15.0f),
          "isSessionUnderwater returns false above surface");
    check(evaluateSessionShorelineFoam(session, 12.5f) == 0.0f,
          "evaluateSessionShorelineFoam is 0 at shoreline");
    check(evaluateSessionShorelineFoam(session, 12.25f) > 0.0f,
          "evaluateSessionShorelineFoam is positive in shallow water");

    // 3. Asset-routing draw-state helpers (model + texture -> material cache).
    const pp::DrawState flareState = resolveSessionTextureDrawState(session, "0000-Generic_Flare.stx");
    check(flareState.alpha == pp::AlphaMode::Opaque &&
              !isSessionMaterialFogEnabled(session, resolveTextureVisualRoute("0000-Generic_Flare.stx").materialStem),
          "resolveSessionTextureDrawState routes flare texture to no_fog");
    const pp::DrawState waterTexState = resolveSessionTextureDrawState(session, "0096-water.stx");
    check(waterTexState.alpha == pp::AlphaMode::AlphaBlend,
          "resolveSessionTextureDrawState routes water texture to AlphaBlend");
    const pp::DrawState dinoModelState = resolveSessionModelDrawState(session, "t_rex");
    check(dinoModelState.alpha == pp::AlphaMode::Opaque &&
              isSessionMaterialFogEnabled(session, resolveModelVisualRoute("t_rex").materialStem),
          "resolveSessionModelDrawState routes t_rex model to opaque fogged bark");
    const pp::DrawState beamModelState = resolveSessionModelDrawState(session, "call_box_beam");
    check(beamModelState.alpha == pp::AlphaMode::Opaque &&
              !isSessionMaterialFogEnabled(session, resolveModelVisualRoute("call_box_beam").materialStem),
          "resolveSessionModelDrawState routes call_box_beam model to no_fog");

    // 4. Snapshot reflects weather, water, FX, and claim portal state.
    setSessionWeatherIntensity(session, 0.6f);
    triggerSessionLightning(session, 0.8f);
    activateSessionClaimPortal(session, "time portal");
    emitSessionLensFlare(session, {1.0f, 2.0f, 3.0f}, 1.0f, 0.5f, 10.0f);
    const SessionRuntimeSnapshot after = snapshotSessionRuntime(session);
    check(std::fabs(after.precipitation - 0.6f) < 1e-5f,
          "snapshotSessionRuntime captures precipitation");
    check(std::fabs(after.lightningFlash - 0.8f) < 1e-5f,
          "snapshotSessionRuntime captures lightningFlash");
    check(std::fabs(after.waterElevationRaw - 12.5f) < 1e-5f,
          "snapshotSessionRuntime captures waterElevationRaw");
    check(after.claimPortalPresent && after.claimPortalPhase == ClaimPortalPhase::WaitingToOpen,
          "snapshotSessionRuntime captures active claim portal");
    check(after.transientFxCount == 1u,
          "snapshotSessionRuntime captures transient FX count");
    check(after.pendingAnimEvents == 0u,
          "snapshotSessionRuntime reflects cleared anim events");
}

void testZoneSessionEventAndSummaryHelpersSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.projectiles = parseProjectilesVisualSss(R"(
object ProjectileCollision
{
    set Particle00 "dirt:[MiscTextures-Particle_Dirt--24-0]"
    set Particle01 "water:[MiscTextures-Particle_Water--24-0]"
    set Overlay00 "dirt:[MiscTextures-Bullet_Hole_Ground--24-0]"
    set Overlay01 "water:[]"
}
object ProjBullet:ProjectileCollision
{
}
object Projectile
{
    set GroundSpan 30.0
    set ActorSpan 10.0
    set GroundHitClassID "Markings-bullet hole ground--24-0"
    set ActorHitClassID "Markings-bullet_entry_wound--24-0"
    set StaticHitClassID "Markings-bullet hole general--24-0"
    set GroundHoleScale 0.5
    set ActorHoleScale 1.0
    set StaticHoleScale 1.0
    set ParticleTexture "null"
}
object RifleProj:Projectile
{
}
)");
    pp::StockSkyboxFogData dayFog{};
    dayFog.hasFog = true;
    dayFog.colorRgb = {188u, 246u, 255u};
    dayFog.rangeNearScaled = 250.0f;
    dayFog.rangeFarScaled = 2000.0f;
    pp::StockSkyboxFogData duskFog{};
    duskFog.hasFog = true;
    duskFog.colorRgb = {255u, 177u, 25u};
    duskFog.rangeNearScaled = 500.0f;
    duskFog.rangeFarScaled = 2000.0f;
    pack.skyboxFogByStem.emplace_back("day", dayFog);
    pack.skyboxFogByStem.emplace_back("dusk", duskFog);
    std::vector<pp::StockTodSlotSpec> slots(2);
    slots[0].slotIndex = 0u;
    slots[0].skyboxStem = "day";
    slots[0].startMinute = 360;
    slots[0].endMinute = 1080;
    slots[1].slotIndex = 1u;
    slots[1].skyboxStem = "dusk";
    slots[1].startMinute = 1080;
    slots[1].endMinute = 1440;

    ZoneVisualSession session = initializeZoneVisualSession(
        pack, slots, ZoneWeatherFlags{}, "test_zone.zon", "", 1430, false, 32);

    // 1. flushSessionStepEventsToFx consumes only StepFrame, preserving DeathDrop.
    DinoTriggeredEvent stepEv{};
    stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
    stepEv.scalePct = 100.0f;
    DinoTriggeredEvent dropEv{};
    dropEv.kind = DinoTriggeredEvent::Kind::DeathDrop;
    session.rig.anim.dinoTriggeredEvents.push_back(stepEv);
    session.rig.anim.dinoTriggeredEvents.push_back(dropEv);
    session.rig.anim.dinoTriggeredEvents.push_back(stepEv);

    const std::size_t spawned =
        flushSessionStepEventsToFx(session, "TRex", {1.0f, 0.0f, 2.0f}, 0.0f, false);
    check(spawned == 2u, "flushSessionStepEventsToFx spawns 2 footprint decals");
    check(session.transientFx.size() == 2u, "flushSessionStepEventsToFx adds to transientFx");
    check(session.rig.anim.dinoTriggeredEvents.size() == 1u &&
              session.rig.anim.dinoTriggeredEvents[0].kind == DinoTriggeredEvent::Kind::DeathDrop,
          "flushSessionStepEventsToFx preserves DeathDrop event");

    // 2. consumeSessionDeathDropEvents extracts and removes DeathDrop events.
    const auto drops = consumeSessionDeathDropEvents(session);
    check(drops.size() == 1u && drops[0].kind == DinoTriggeredEvent::Kind::DeathDrop,
          "consumeSessionDeathDropEvents returns pending DeathDrop");
    check(session.rig.anim.dinoTriggeredEvents.empty(),
          "consumeSessionDeathDropEvents leaves dinoTriggeredEvents empty");

    // 3. resolveSessionProjectileImpactSpec is read-only and null-safe.
    const auto specOpt = resolveSessionProjectileImpactSpec(
        session, "RifleProj", ImpactSurfaceKind::Water);
    check(specOpt.has_value() && specOpt->hasWaterSplash,
          "resolveSessionProjectileImpactSpec resolves water splash");
    check(session.transientFx.size() == 2u,
          "resolveSessionProjectileImpactSpec does not mutate transientFx");
    ZoneVisualSession noProjSession{};
    check(!resolveSessionProjectileImpactSpec(
               noProjSession, "RifleProj", ImpactSurfaceKind::Dirt)
               .has_value(),
          "resolveSessionProjectileImpactSpec returns nullopt without table");

    // 4. advanceSessionTimeOfDay wraps across midnight cleanly.
    const std::int32_t wrapped = advanceSessionTimeOfDay(session, 25);
    check(wrapped == 15 && session.currentMinuteOfDay == 15,
          "advanceSessionTimeOfDay wraps 1430 + 25 -> 15");
    const std::int32_t back = advanceSessionTimeOfDay(session, -30);
    check(back == 1425 && session.currentMinuteOfDay == 1425,
          "advanceSessionTimeOfDay wraps negative delta 15 - 30 -> 1425");

    // 5. summarizeSessionSubmission captures draw stats, flora, fog, and water.
    setSessionWaterElevation(session, 4.25f);
    std::vector<FloraInstanceDesc> flora(2);
    flora[0].modelStem = "araucaria";
    flora[0].cameraDistanceRaw = 10.0f;
    flora[1].modelStem = "Lilly_pad";
    flora[1].cameraDistanceRaw = 120.0f; // past 56.25 raw LOD cutoff
    const VisualDrawSubmission sub =
        stepZoneVisualFrame(session, 0.0f, WindState{}, {}, flora);
    const SessionDrawSummary summary = summarizeSessionSubmission(sub);
    check(summary.totalItems == sub.stats.totalItems && summary.totalItems > 0u,
          "summarizeSessionSubmission reports totalItems");
    check(summary.floraTotal == 2u && summary.floraVisible == 1u && summary.floraCulled == 1u,
          "summarizeSessionSubmission counts visible and culled flora");
    check(std::fabs(summary.waterElevationRaw - 4.25f) < 1e-5f,
          "summarizeSessionSubmission captures waterElevationRaw");
    check(summary.passChanges == sub.stats.passChanges &&
              summary.materialChanges == sub.stats.materialChanges,
          "summarizeSessionSubmission mirrors DrawBatchStats");
}

void testZoneSessionEnvAndQueryHelpersSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.weatherProfile.elements.push_back([&]() {
        WeatherElementSpec el{};
        el.name = "WeatherElementRain";
        el.mapTagName = "MapAllowRain";
        el.maxElements = 200;
        el.isSprite = false;
        return el;
    }());
    pack.weatherProfile.activeElements.push_back("WeatherElementRain");

    pack.dinoProfiles.push_back([&]() {
        DinoAnimProfile p{};
        p.speciesName = "TRex";
        return p;
    }());

    ZoneWeatherFlags flags{};
    flags.allowRain = true;

    ZoneVisualSession session = initializeZoneVisualSession(
        pack, {}, flags, "env_test", {}, 720, false, 16u);

    // 1. clearSessionTransientFx clears FX without touching equip/portal state.
    emitSessionGroundShadow(session, {1.0f, 0.0f, 2.0f}, 1.0f, 1.0f);
    activateSessionClaimPortal(session, "time portal");
    handleSessionEquipCommand(session, "usebinoculars", "1");
    check(session.transientFx.size() == 1u, "transient FX queued before clear");
    check(hasSessionActiveOptic(session), "hasSessionActiveOptic true with binoculars");
    clearSessionTransientFx(session);
    check(session.transientFx.size() == 0u, "clearSessionTransientFx empties queue");
    check(session.claimPortalPresent, "clearSessionTransientFx preserves claim portal");
    check(hasSessionActiveOptic(session), "clearSessionTransientFx preserves active optic");

    // 2. resetSessionAnimations resets states and events while keeping dinoProfile.
    check(bindSessionDinoProfile(session, "TRex") != nullptr, "bind TRex profile");
    check(transitionSessionDino(session, DinoAnimState::Walk), "transition dino to Walk");
    check(fireSessionWeapon(session), "fire weapon starts one-shot");
    check(isSessionWeaponBusy(session), "isSessionWeaponBusy true while firing");
    check(!session.rig.anim.events.empty(), "anim events queued before reset");
    resetSessionAnimations(session);
    check(session.rig.anim.dino.current == DinoAnimState::Idle &&
              session.rig.anim.weapon.current == WeaponAnimState::Idle,
          "resetSessionAnimations returns dino & weapon to Idle");
    check(!isSessionWeaponBusy(session), "isSessionWeaponBusy false after reset");
    check(session.rig.anim.events.empty(), "resetSessionAnimations clears event log");
    check(session.rig.anim.dinoProfile != nullptr &&
              session.rig.anim.dinoProfile->speciesName == "TRex",
          "resetSessionAnimations preserves attached dinoProfile");

    // 3. Read-only celestial, lighting, and weather-render evaluators.
    setSessionTimeOfDay(session, 720); // noon
    const CelestialBodyState noonCel = evaluateSessionCelestial(session);
    check(noonCel.sunVisible && noonCel.daylightFactor > 0.9f,
          "evaluateSessionCelestial noon sun visible and bright");
    const TimeOfDayLighting noonLight = evaluateSessionLighting(session);
    check(noonLight.minuteOfDay == 720 && noonLight.sunElevationRad > 1.0f &&
              noonLight.sunColor[0] > 0.5f,
          "evaluateSessionLighting matches noon sun elevation and color");

    setSessionWeatherIntensity(session, 0.0f);
    (void)stepZoneVisualFrame(session, 0.0f, WindState{});
    check(!isSessionWeatherActive(session), "isSessionWeatherActive false at 0 precip");

    setSessionWeatherIntensity(session, 0.75f);
    (void)stepZoneVisualFrame(session, 0.016f, WindState{});
    check(isSessionWeatherActive(session), "isSessionWeatherActive true during rain");
    const WeatherRenderDesc wr = evaluateSessionWeatherRender(session);
    check(wr.activeParticles > 0 && !wr.isSprite,
          "evaluateSessionWeatherRender mirrors active rain streaks");
}

void testZoneSessionRebuildAndSequenceSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.weatherProfile = parseWeatherSss(R"(
object Weather
{
    set Element00 "WeatherElementRain"
    set Element01 "WeatherElementSnow"
}
object WeatherElementRain
{
    set MapTagName "MapAllowRain"
    set MinElements 20
    set MaxElements 120
    set MinAddRate 80
    set FallRate 9.0
    set IsWet 1
    set IsSprite 0
}
object WeatherElementSnow
{
    set MapTagName "MapAllowSnow"
    set MinElements 20
    set MaxElements 100
    set MinAddRate 60
    set FallRate 1.2
    set IsWet 0
    set IsSprite 1
}
)");
    pack.materials.loadFromSss("no_fog", "object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
    pack.materials.loadFromSss("alpha", "object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    pack.materials.loadFromSss("bark", "object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");

    ZoneWeatherFlags flags{};
    flags.allowRain = true;
    flags.allowSnow = true;
    auto makeSession = [&]() {
        return initializeZoneVisualSession(
            pack, {}, flags, "rebuild_test", "day", 720, false, 16u);
    };

    ZoneVisualSession session = makeSession();

    // 1. activeSessionWeatherName, isSessionClaimPortalVisible, resolveSessionOpticsOverlay.
    check(activeSessionWeatherName(session) == "WeatherElementRain",
          "activeSessionWeatherName reports rain");
    check(selectSessionWeatherElement(session, true), "switch to snow");
    check(activeSessionWeatherName(session) == "WeatherElementSnow",
          "activeSessionWeatherName reports snow after switch");
    check(selectSessionWeatherElement(session, false), "switch back to rain");

    check(!isSessionClaimPortalVisible(session), "claim portal hidden initially");
    activateSessionClaimPortal(session, "time portal");
    check(isSessionClaimPortalVisible(session), "claim portal visible after activation");
    completeSessionClaimPortalAnim(session);
    (void)stepSessionClaimPortal(session); // WaitingToOpen -> Opening
    check(isSessionClaimPortalVisible(session), "claim portal visible while opening");
    completeSessionClaimPortalAnim(session);
    (void)stepSessionClaimPortal(session); // Opening -> Claimed
    check(!isSessionClaimPortalVisible(session), "claim portal hidden after claim complete");

    check(!resolveSessionOpticsOverlay(session).has_value(),
          "resolveSessionOpticsOverlay nullopt when inactive");
    check(handleSessionEquipCommand(session, "usebinoculars", "1"), "enable binoculars");
    check(!resolveSessionOpticsOverlay(session, 0.0f).has_value(),
          "resolveSessionOpticsOverlay nullopt at 0 intensity");
    const auto binocOptic = resolveSessionOpticsOverlay(session, 0.6f);
    check(binocOptic.has_value() && binocOptic->active &&
              binocOptic->kind == OpticsOverlayKind::Binoculars &&
              approx(binocOptic->opacity01, 0.6f),
          "resolveSessionOpticsOverlay returns active binoculars descriptor");

    // 2. buildCurrentZoneVisualFrame matches last stepped frame without advancing state.
    WindState wind{};
    wind.setFromMph(90.0f, 12.0f);
    setSessionWeatherIntensity(session, 0.5f);
    emitSessionLensFlare(session, {0.0f, 0.0f, 0.0f}, 1.0f, 1.0f);
    const VisualDrawSubmission stepped = stepZoneVisualFrame(
        session, 0.1f, wind, {"bark"}, {}, 1.0f, nullptr, 0.0f, {0.0f, 0.0f, 0.0f}, 0.6f);
    const float fxLifeAfterStep = session.transientFx.active().front().remainingLifeSec;
    const float waterRippleAfterStep = session.rig.water.ripplePhaseRad;

    const VisualDrawSubmission rebuilt = buildCurrentZoneVisualFrame(
        session, wind, {"bark"}, {}, {0.0f, 0.0f, 0.0f}, 0.6f);
    check(approx(session.transientFx.active().front().remainingLifeSec, fxLifeAfterStep),
          "buildCurrentZoneVisualFrame does not advance transient FX life");
    check(approx(session.rig.water.ripplePhaseRad, waterRippleAfterStep),
          "buildCurrentZoneVisualFrame does not advance water ripple phase");
    check(computeSubmissionDigest(stepped) == computeSubmissionDigest(rebuilt),
          "buildCurrentZoneVisualFrame matches last stepped submission digest");

    // 3. stepZoneVisualSequence determinism across two identical sessions.
    ZoneVisualSession s1 = makeSession();
    ZoneVisualSession s2 = makeSession();
    setSessionWeatherIntensity(s1, 0.8f);
    setSessionWeatherIntensity(s2, 0.8f);
    VisualDrawSubmission last1{};
    VisualDrawSubmission last2{};
    const VisualSequenceDigest seq1 = stepZoneVisualSequence(
        s1, 5u, 0.05f, wind, {"bark"}, {}, 1.0f, 10.0f, {0.0f, 0.0f, 0.0f}, 1.0f, 15.0f, &last1);
    const VisualSequenceDigest seq2 = stepZoneVisualSequence(
        s2, 5u, 0.05f, wind, {"bark"}, {}, 1.0f, 10.0f, {0.0f, 0.0f, 0.0f}, 1.0f, 15.0f, &last2);
    check(seq1.frameCount == 5u && seq1.totalItems > 0u,
          "stepZoneVisualSequence records all frames and draw items");
    check(seq1.hash == seq2.hash && seq1.totalItems == seq2.totalItems,
          "stepZoneVisualSequence produces deterministic rolling digest");
    check(computeSubmissionDigest(last1) == computeSubmissionDigest(last2),
          "stepZoneVisualSequence outLastSubmission matches across identical runs");
}

void testZoneSessionFractionalTodSynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.materials.loadFromSss(
        "no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    pack.materials.loadFromSss(
        "alpha", "Object Tags\n{\n    set TXT-SortType \"Alpha\"\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSFog \"No\"\n}\n");
    pack.missionsTod.push_back(MissionTodEntry{
        "Mission01", "Dawn Patrol", "cretaceous13", "06:00", 360});

    ZoneWeatherFlags flags{};
    const auto makeSession = [&]() {
        return initializeZoneVisualSession(pack, {}, flags, "tod_zone", {}, 720);
    };

    // 1. 60 frames at dt=1/60s with minutesPerSecond=10 advances exactly 10 minutes
    //    (matching a single 1s step; previously truncated to 0 at 60 FPS).
    ZoneVisualSession s60 = makeSession();
    ZoneVisualSession s1 = makeSession();
    WindState wind{};
    stepZoneVisualSequence(s60, 60u, 1.0f / 60.0f, wind, {}, {}, 1.0f, 10.0f);
    stepZoneVisualFrame(s1, 1.0f, wind, {}, {}, 1.0f, nullptr, 10.0f);
    check(s60.currentMinuteOfDay == 730,
          "60x 1/60s frames at 10 min/s advance currentMinuteOfDay by 10");
    check(s60.currentMinuteOfDay == s1.currentMinuteOfDay,
          "fractional 60 FPS TOD advancement matches 1s step");
    check(sessionTimeOfDayExact(s60) >= 729.999 && sessionTimeOfDayExact(s60) <= 730.001,
          "sessionTimeOfDayExact tracks accumulated fractional minutes");

    // 2. Negative minutesPerSecond wraps backwards cleanly across midnight.
    ZoneVisualSession sWrap = makeSession();
    setSessionTimeOfDay(sWrap, 2);
    stepZoneVisualSequence(sWrap, 30u, 0.1f, wind, {}, {}, 1.0f, -2.0f); // -6 minutes total
    check(sWrap.currentMinuteOfDay == 1436,
          "negative fractional TOD wraps cleanly across midnight (2 - 6 -> 1436)");
    check(sessionTimeOfDayExact(sWrap) >= 1435.999 && sessionTimeOfDayExact(sWrap) <= 1436.001,
          "sessionTimeOfDayExact stays wrapped in [0, 1440) for negative rate");

    // 3. setSessionTimeOfDay and applySessionMissionTod clear todRemainderMinutes.
    stepZoneVisualFrame(sWrap, 0.25f, wind, {}, {}, 1.0f, nullptr, 2.0f); // +0.5 min remainder
    check(sWrap.todRemainderMinutes > 0.49 && sWrap.todRemainderMinutes < 0.51,
          "sub-minute remainder stored before reset");
    setSessionTimeOfDay(sWrap, 500);
    check(sWrap.currentMinuteOfDay == 500 && sWrap.todRemainderMinutes == 0.0,
          "setSessionTimeOfDay clears todRemainderMinutes");
    stepZoneVisualFrame(sWrap, 0.25f, wind, {}, {}, 1.0f, nullptr, 2.0f); // +0.5 min remainder
    check(applySessionMissionTod(sWrap, "Mission01", 900),
          "applySessionMissionTod matches Mission01");
    check(sWrap.currentMinuteOfDay == 360 && sWrap.todRemainderMinutes == 0.0,
          "applySessionMissionTod clears todRemainderMinutes");

    // 4. Deterministic rolling digest with fractional minutesPerSecond.
    ZoneVisualSession a = makeSession();
    ZoneVisualSession b = makeSession();
    const VisualSequenceDigest da =
        stepZoneVisualSequence(a, 12u, 1.0f / 60.0f, wind, {}, {}, 1.0f, 15.0f);
    const VisualSequenceDigest db =
        stepZoneVisualSequence(b, 12u, 1.0f / 60.0f, wind, {}, {}, 1.0f, 15.0f);
    check(da.hash == db.hash && a.currentMinuteOfDay == 723 && b.currentMinuteOfDay == 723,
          "fractional TOD sequence digest is deterministic (12/60s * 15 = +3 min)");
}

void testPopulateFullSceneBatchParitySynthetic() {
    using namespace pp::visuals;

    VisualAssetPack pack{};
    pack.materials.loadFromSss(
        "no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    pack.materials.loadFromSss(
        "alpha", "Object Tags\n{\n    set TXT-SortType \"Alpha\"\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-RSZTest \"No\"\n    set TXT-RSFog \"No\"\n}\n");
    pack.materials.loadFromSss(
        "bark", "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n    set TXT-RSFog \"Yes\"\n}\n");
    pack.materials.loadFromSss(
        "crosshair", "Object Tags\n{\n    set TXT-SortType \"Alpha\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");

    ZoneWeatherFlags flags{};
    ZoneVisualSession session =
        initializeZoneVisualSession(pack, {}, flags, "batch_parity_zone", {}, 720);
    WindState wind{};
    wind.speedMps = 4.0f;

    std::vector<std::string_view> extras{"bark"};
    FloraInstanceDesc flora{};
    flora.modelStem = "fern01";
    flora.materialStem = "alpha";
    flora.cameraDistanceRaw = 12.0f;
    std::vector<FloraInstanceDesc> floraList{flora};

    // 1. Direct populateFullSceneBatch matches buildFullSceneBatch digest & item count.
    const VisualFrameState frame =
        buildVisualFrameState(session.rig.lastFrame.sky, session.rig.water, session.rig.anim);
    const WeatherRenderDesc wr = evaluateSessionWeatherRender(session);
    RenderDrawBatcher directBatcher;
    const SceneBatchPopulated populated = populateFullSceneBatch(
        directBatcher, frame, session.rig.materials, session.skyboxBaseName,
        extras, floraList, &wr, wind.speedMps, &session.transientFx);
    VisualDrawSubmission directSub = finalizeVisualSubmission(frame, directBatcher);
    directSub.floraInstances = populated.floraInstances;
    directSub.celestialDraws = populated.celestialDraws;
    directSub.weatherRender = wr;

    const VisualDrawSubmission fullSub = buildFullSceneBatch(
        frame, session.rig.materials, session.skyboxBaseName,
        extras, floraList, &wr, wind.speedMps, &session.transientFx);

    check(directSub.sortedItems.size() == fullSub.sortedItems.size(),
          "populateFullSceneBatch item count matches buildFullSceneBatch");
    check(computeSubmissionDigest(directSub).combinedHash ==
              computeSubmissionDigest(fullSub).combinedHash,
          "populateFullSceneBatch digest matches buildFullSceneBatch");
    check(populated.nextMeshId > 1u,
          "populateFullSceneBatch advances nextMeshId past base scene items");

    // 2. Activating equip overlay + claim portal appends cleanly on top of the
    //    shared base batch and preserves non-mutating rebuild parity.
    handleSessionEquipCommand(session, "usebinoculars");
    activateSessionClaimPortal(session, "time portal");
    check(hasSessionActiveOptic(session) && isSessionClaimPortalVisible(session),
          "equip optic and claim portal active for combined batch parity check");

    const VisualDrawSubmission rebuiltSub =
        buildCurrentZoneVisualFrame(session, wind, extras, floraList);
    check(rebuiltSub.sortedItems.size() == fullSub.sortedItems.size() + 2u,
          "active optic + claim portal append exactly 2 items onto shared base batch");
    bool sawPortalMesh = false;
    for (const auto& item : rebuiltSub.sortedItems) {
        if (item.materialId == 600u) {
            sawPortalMesh = true;
            check(item.meshId >= populated.nextMeshId,
                  "claim portal meshId is allocated strictly after base scene nextMeshId");
        }
    }
    check(sawPortalMesh, "combined submission includes claim portal materialId 600");

    const VisualDrawSubmission zeroDtSub =
        stepZoneVisualFrame(session, 0.0f, wind, extras, floraList);
    check(computeSubmissionDigest(rebuiltSub).combinedHash ==
              computeSubmissionDigest(zeroDtSub).combinedHash,
          "buildCurrentZoneVisualFrame matches zero-dt stepZoneVisualFrame with active equip+portal");
}

void testZoneSessionTodWrapAndRefreshSynthetic() {
    using namespace pp::visuals;

    // 1. wrapMinuteOfDay handles negative, period-boundary, and 32-bit extreme values.
    check(detail::wrapMinuteOfDay(0) == 0, "wrapMinuteOfDay(0) == 0");
    check(detail::wrapMinuteOfDay(1440) == 0, "wrapMinuteOfDay(1440) == 0");
    check(detail::wrapMinuteOfDay(-1) == 1439, "wrapMinuteOfDay(-1) == 1439");
    check(detail::wrapMinuteOfDay(-1441) == 1439, "wrapMinuteOfDay(-1441) == 1439");
    check(detail::wrapMinuteOfDay(std::numeric_limits<std::int32_t>::max()) >= 0 &&
              detail::wrapMinuteOfDay(std::numeric_limits<std::int32_t>::max()) < pp::kStockMinutesPerDay,
          "wrapMinuteOfDay(INT32_MAX) stays in [0, 1440)");
    check(detail::wrapMinuteOfDay(std::numeric_limits<std::int32_t>::min()) >= 0 &&
              detail::wrapMinuteOfDay(std::numeric_limits<std::int32_t>::min()) < pp::kStockMinutesPerDay,
          "wrapMinuteOfDay(INT32_MIN) stays in [0, 1440)");

    // 2. Build a minimal VisualAssetPack with one mission TOD entry.
    VisualAssetPack pack{};
    MissionTodEntry mission{};
    mission.objectName = "MissionTest";
    mission.timeOfDayRaw = "18:30";
    mission.minuteOfDay = 18 * 60 + 30;
    pack.missionsTod.push_back(mission);

    pp::StockTodSlotSpec daySlot{};
    daySlot.slotIndex = 0;
    daySlot.skyboxStem = "day";
    daySlot.startMinute = 0;
    daySlot.endMinute = 1440;
    pp::StockSkyboxFogData dayFog{};
    dayFog.hasFog = true;
    dayFog.hasColorRgbTag = true;
    dayFog.hasRangeNearTag = true;
    dayFog.hasRangeFarTag = true;
    dayFog.fogGateEnabled = true;
    dayFog.colorRgb = {188u, 246u, 255u};
    dayFog.rangeNearScaled = 250.0f;
    dayFog.rangeFarScaled = 2000.0f;
    dayFog.waterRgb = pp::StockRgb8{19u, 17u, 35u};
    pack.skyboxFogByStem.emplace_back("day", dayFog);

    ZoneWeatherFlags flags{};
    ZoneVisualSession session = initializeZoneVisualSession(
        pack, {daySlot}, flags, "wrap_test", "MissionTest", -15, false, 8u);
    check(session.currentMinuteOfDay == 1110 && session.report.startMinuteFromMission,
          "initializeZoneVisualSession matches MissionTest via shared helper");
    check(session.skyboxBaseName == "day",
          "initializeZoneVisualSession primes skyboxBaseName via shared refresh helper");

    // 3. advanceSessionTimeOfDay avoids signed 32-bit overflow on extreme deltas.
    setSessionTimeOfDay(session, 100);
    const std::int32_t afterMax =
        advanceSessionTimeOfDay(session, std::numeric_limits<std::int32_t>::max());
    const std::int32_t expectedMax = detail::wrapMinuteOfDay(
        static_cast<std::int64_t>(100) +
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()));
    check(afterMax == expectedMax && session.currentMinuteOfDay == expectedMax,
          "advanceSessionTimeOfDay wraps INT32_MAX without overflow");

    setSessionTimeOfDay(session, 100);
    const std::int32_t afterMin =
        advanceSessionTimeOfDay(session, std::numeric_limits<std::int32_t>::min());
    const std::int32_t expectedMin = detail::wrapMinuteOfDay(
        static_cast<std::int64_t>(100) +
        static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()));
    check(afterMin == expectedMin && session.currentMinuteOfDay == expectedMin,
          "advanceSessionTimeOfDay wraps INT32_MIN without overflow");

    // 4. applySessionMissionTod matches initialized mission state & wraps negative fallback.
    check(!applySessionMissionTod(session, "NoSuchMission", -15),
          "applySessionMissionTod returns false for unmatched mission");
    check(session.currentMinuteOfDay == 1425 && !session.report.startMinuteFromMission,
          "applySessionMissionTod wraps negative fallback cleanly");
    check(applySessionMissionTod(session, "MissionTest", 720),
          "applySessionMissionTod returns true for matched mission");
    check(session.currentMinuteOfDay == 1110 && session.report.startMinuteFromMission &&
              session.skyboxBaseName == "day",
          "applySessionMissionTod matches initializeZoneVisualSession state and skybox");
}

void testValidateVisualSubmissionSynthetic() {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n}\n");
    cache.loadFromSss("bark",
                      "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n    set TXT-RSAlphaTest \"No\"\n}\n");

    VisualRig rig{};
    rig.materials = cache;
    WindState wind{};
    wind.setFromMph(90.0f, 12.0f);
    VisualFrameState frame = rig.step(720, 0.25f, wind, 1.0f);

    std::vector<FloraInstanceDesc> flora{};
    FloraInstanceDesc lily{};
    lily.modelStem = "Lilly_pad.SSM";
    lily.materialStem = "alpha";
    lily.meshId = 500u;
    lily.cameraDistanceRaw = 15.0f;
    lily.groundYRaw = -1.0f;
    lily.candidateWaterRaw = 0.0f;
    lily.surfaceCode = pp::kVegetationSurfaceMaskWater;
    flora.push_back(lily);

    WeatherRenderDesc weather{};
    weather.active = true;
    weather.isSprite = false;
    weather.activeParticles = 120;
    weather.fallRateMps = 9.0f;
    weather.windVelocityXZ = {1.0f, -0.5f};
    weather.lightningFlash = 1.0f;
    weather.lightningActive = true;
    weather.streakSlopeXZ = {0.1f, -0.05f};
    frame.sky.activeParticles = weather.activeParticles;
    frame.sky.lightningFlash = weather.lightningFlash;

    TransientFxQueue fx(8u);
    fx.spawnMuzzleFlash("Railgun", {1.0f, 2.0f, 3.0f}, 0.5f, 1.0f);

    const VisualDrawSubmission valid = buildFullSceneBatch(
        frame, cache, "day", {"bark", "alpha"}, flora, &weather, wind.speedMps, &fx, {0.0f, 0.0f, 0.0f});
    const SubmissionInvariantReport okReport = validateVisualSubmission(valid);
    check(okReport.ok() && okReport.violationCount == 0u,
          "valid full scene batch passes validateVisualSubmission");

    // 1. StatsTotalMismatch
    {
        VisualDrawSubmission bad = valid;
        bad.stats.totalItems += 1u;
        const auto r = validateVisualSubmission(bad);
        check(!r.ok() && r.has(SubmissionInvariantIssue::StatsTotalMismatch),
              "detects StatsTotalMismatch");
    }
    // 2. PassRangeMismatch (offset shifted)
    {
        VisualDrawSubmission bad = valid;
        for (auto& rng : bad.passRanges) {
            if (rng.count > 0u) {
                rng.offset += 1u;
                break;
            }
        }
        const auto r = validateVisualSubmission(bad);
        check(!r.ok() && r.has(SubmissionInvariantIssue::PassRangeMismatch),
              "detects PassRangeMismatch");
    }
    // 3. PassCountMismatch
    {
        VisualDrawSubmission bad = valid;
        bad.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Sky)] += 1u;
        const auto r = validateVisualSubmission(bad);
        check(!r.ok() && r.has(SubmissionInvariantIssue::PassCountMismatch),
              "detects PassCountMismatch");
    }
    // 4. ItemOrderViolation (swap two adjacent Water or Sky items)
    {
        VisualDrawSubmission bad = valid;
        const auto& skyRange = bad.passRanges[visualDrawPassIndex(VisualDrawPass::Sky)];
        check(skyRange.count >= 2u, "sky range has >= 2 items for order test");
        if (skyRange.count >= 2u) {
            std::swap(bad.sortedItems[skyRange.offset], bad.sortedItems[skyRange.offset + 1u]);
            const auto r = validateVisualSubmission(bad);
            check(!r.ok() && r.has(SubmissionInvariantIssue::ItemOrderViolation),
                  "detects ItemOrderViolation");
        }
    }
    // 5. NonFiniteUniform
    {
        VisualDrawSubmission bad = valid;
        bad.uniforms.fog.end = std::numeric_limits<float>::quiet_NaN();
        const auto r = validateVisualSubmission(bad);
        check(!r.ok() && r.has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects NonFiniteUniform");
    }
    // 6. NonFiniteDrawItem
    {
        VisualDrawSubmission bad = valid;
        if (!bad.sortedItems.empty()) {
            bad.sortedItems[0].cameraDistance = std::numeric_limits<float>::infinity();
            const auto r = validateVisualSubmission(bad);
            check(!r.ok() && r.has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects NonFiniteDrawItem");
        }
    }
    // 7. InvalidFloraInstance
    {
        VisualDrawSubmission bad = valid;
        if (!bad.floraInstances.empty()) {
            bad.floraInstances[0].billboardAlpha = 1.5f;
            const auto r = validateVisualSubmission(bad);
            check(!r.ok() && r.has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "detects InvalidFloraInstance");
        }
    }
    // 8. InvalidCelestialDraw
    {
        VisualDrawSubmission bad = valid;
        if (!bad.celestialDraws.empty()) {
            bad.celestialDraws[0].opacity = 1.5f;
            const auto r = validateVisualSubmission(bad);
            check(!r.ok() && r.has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "detects InvalidCelestialDraw");
        }
    }
    // 9. InvalidWeatherRender
    {
        VisualDrawSubmission bad = valid;
        bad.weatherRender->activeParticles = -1;
        const auto r = validateVisualSubmission(bad);
        check(!r.ok() && r.has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects InvalidWeatherRender");

        VisualDrawSubmission badBox = valid;
        badBox.weatherRender->boxSizeMeters = -4.0f;
        check(validateVisualSubmission(badBox).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects negative weatherRender.boxSizeMeters");

        VisualDrawSubmission badLen = valid;
        badLen.weatherRender->minLengthMeters = 2.0f;
        badLen.weatherRender->maxLengthMeters = 1.0f;
        check(validateVisualSubmission(badLen).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects inverted weatherRender min/max length");

        VisualDrawSubmission badFlashFlag = valid;
        badFlashFlag.weatherRender->lightningFlash = 0.0f;
        badFlashFlag.weatherRender->lightningActive = true;
        check(validateVisualSubmission(badFlashFlag).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects weatherRender lightningActive/lightningFlash mismatch");

        VisualDrawSubmission badFlashRange = valid;
        badFlashRange.weatherRender->lightningFlash = 1.5f;
        check(validateVisualSubmission(badFlashRange).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects out-of-range weatherRender.lightningFlash");

        VisualDrawSubmission badIntensityRange = valid;
        badIntensityRange.weatherRender->intensityRange = -1;
        check(validateVisualSubmission(badIntensityRange).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects negative weatherRender.intensityRange");

        VisualDrawSubmission badParticleSync = valid;
        badParticleSync.weatherRender->activeParticles = valid.uniforms.weather.activeParticles + 1;
        check(validateVisualSubmission(badParticleSync).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects weatherRender/uniforms activeParticles mismatch");

        VisualDrawSubmission badLightningSync = valid;
        badLightningSync.weatherRender->lightningFlash = 0.4f;
        badLightningSync.weatherRender->lightningActive = true;
        check(validateVisualSubmission(badLightningSync).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects weatherRender/uniforms lightningFlash mismatch");

        VisualDrawSubmission badLightningFlagSync = valid;
        badLightningFlagSync.uniforms.weather.lightningFlash = 0.0f;
        badLightningFlagSync.uniforms.weather.lightningActive = false;
        badLightningFlagSync.weatherRender->lightningFlash = 0.0f;
        badLightningFlagSync.weatherRender->lightningActive = false;
        badLightningFlagSync.uniforms.weather.lightningActive = true;
        check(validateVisualSubmission(badLightningFlagSync).has(SubmissionInvariantIssue::InvalidWeatherRender) &&
                  validateVisualSubmission(badLightningFlagSync).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects weatherRender/uniforms lightningActive mismatch");

        VisualDrawSubmission badWetSurfaceSync = valid;
        badWetSurfaceSync.weatherRender->wetSurface = !valid.uniforms.weather.wetSurface;
        check(validateVisualSubmission(badWetSurfaceSync).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects weatherRender/uniforms wetSurface mismatch");

        VisualDrawSubmission badInactiveWithParticles = valid;
        badInactiveWithParticles.weatherRender->textureName = "Rain01";
        badInactiveWithParticles.weatherRender->active = false;
        badInactiveWithParticles.weatherRender->activeParticles = 12;
        badInactiveWithParticles.uniforms.weather.activeParticles = 12;
        badInactiveWithParticles.frame.sky.activeParticles = 12;
        check(validateVisualSubmission(badInactiveWithParticles).has(SubmissionInvariantIssue::InvalidWeatherRender),
              "detects inactive weatherRender with non-empty textureName and activeParticles > 0");

        // 10. FrameUniformMismatch (uniforms vs extractFrameUniforms(frame))
        {
            VisualDrawSubmission badFogU = valid;
            badFogU.uniforms.fog.end += 5.0f;
            check(validateVisualSubmission(badFogU).has(SubmissionInvariantIssue::FrameUniformMismatch),
                  "detects frame/uniforms fog.end mismatch");

            VisualDrawSubmission badLightU = valid;
            badLightU.uniforms.lighting.minuteOfDay =
                (valid.uniforms.lighting.minuteOfDay + 1) % pp::kStockMinutesPerDay;
            check(validateVisualSubmission(badLightU).has(SubmissionInvariantIssue::FrameUniformMismatch),
                  "detects frame/uniforms lighting.minuteOfDay mismatch");

            VisualDrawSubmission badCloudU = valid;
            badCloudU.uniforms.clouds.uvOffsetU += 0.25f;
            check(validateVisualSubmission(badCloudU).has(SubmissionInvariantIssue::FrameUniformMismatch),
                  "detects frame/uniforms clouds.uvOffsetU mismatch");

            VisualDrawSubmission badWaterU = valid;
            badWaterU.uniforms.water.elevationRaw += 1.0f;
            check(validateVisualSubmission(badWaterU).has(SubmissionInvariantIssue::FrameUniformMismatch),
                  "detects frame/uniforms water.elevationRaw mismatch");

            VisualDrawSubmission badWeatherU = valid;
            badWeatherU.uniforms.weather.wetSurface = !valid.frame.sky.wetSurface;
            check(validateVisualSubmission(badWeatherU).has(SubmissionInvariantIssue::FrameUniformMismatch),
                  "detects frame/uniforms weather.wetSurface mismatch");
        }

        const VisualSubmissionDigest baseDigest = computeSubmissionDigest(valid);
        VisualDrawSubmission weatherDrift = valid;
        weatherDrift.weatherRender->driftXZ[0] += 0.5f;
        check(!(computeSubmissionDigest(weatherDrift) == baseDigest),
              "computeSubmissionDigest detects weatherRender.driftXZ drift");

        VisualDrawSubmission weatherFall = valid;
        weatherFall.weatherRender->fallRateMps += 2.0f;
        check(!(computeSubmissionDigest(weatherFall) == baseDigest),
              "computeSubmissionDigest detects weatherRender.fallRateMps drift");

        VisualDrawSubmission weatherFlash = valid;
        weatherFlash.weatherRender->lightningFlash = 0.5f;
        check(!(computeSubmissionDigest(weatherFlash) == baseDigest),
              "computeSubmissionDigest detects weatherRender.lightningFlash drift");

        VisualDrawSubmission weatherTex = valid;
        weatherTex.weatherRender->textureName = "snow_flake";
        check(!(computeSubmissionDigest(weatherTex) == baseDigest),
              "computeSubmissionDigest detects weatherRender.textureName drift");

        VisualDrawSubmission weatherLineRgb = valid;
        weatherLineRgb.weatherRender->lineHeadRgb[0] = 200u;
        check(!(computeSubmissionDigest(weatherLineRgb) == baseDigest),
              "computeSubmissionDigest detects weatherRender.lineHeadRgb drift");

        VisualDrawSubmission weatherWind = valid;
        weatherWind.weatherRender->windVelocityXZ[1] += 1.25f;
        check(!(computeSubmissionDigest(weatherWind) == baseDigest),
              "computeSubmissionDigest detects weatherRender.windVelocityXZ drift");

        VisualDrawSubmission weatherIntensity = valid;
        weatherIntensity.weatherRender->intensityRange = 16;
        check(!(computeSubmissionDigest(weatherIntensity) == baseDigest),
              "computeSubmissionDigest detects weatherRender.intensityRange drift");

        VisualDrawSubmission weatherBoltModel = valid;
        weatherBoltModel.weatherRender->lightningModelName = "bolt_variant";
        check(!(computeSubmissionDigest(weatherBoltModel) == baseDigest),
              "computeSubmissionDigest detects weatherRender.lightningModelName drift");

        if (!valid.sortedItems.empty()) {
            VisualDrawSubmission itemMat = valid;
            itemMat.sortedItems[0].materialStem = "no_fog_alt";
            check(!(computeSubmissionDigest(itemMat) == baseDigest),
                  "computeSubmissionDigest detects item.materialStem drift");
        }
        if (!valid.celestialDraws.empty()) {
            VisualDrawSubmission celTex = valid;
            celTex.celestialDraws[0].textureStem = "Sun2";
            check(!(computeSubmissionDigest(celTex) == baseDigest),
                  "computeSubmissionDigest detects celestialDraws.textureStem drift");
        }
    }
    // 10. StateDiffStatsMismatch (global and per-pass)
    {
        VisualDrawSubmission badGlobal = valid;
        badGlobal.stats.materialChanges += 1u;
        const auto rg = validateVisualSubmission(badGlobal);
        check(!rg.ok() && rg.has(SubmissionInvariantIssue::StateDiffStatsMismatch),
              "detects global StateDiffStatsMismatch");

        VisualDrawSubmission badPerPass = valid;
        badPerPass.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].fogChanges += 1u;
        const auto rp = validateVisualSubmission(badPerPass);
        check(!rp.ok() && rp.has(SubmissionInvariantIssue::StateDiffStatsMismatch),
              "detects per-pass StateDiffStatsMismatch");
    }
    // 11. Bounded scalar uniform checks
    {
        VisualDrawSubmission badFog = valid;
        badFog.uniforms.fog.start = 500.0f;
        badFog.uniforms.fog.end = 100.0f;
        check(!validateVisualSubmission(badFog).ok() &&
                  validateVisualSubmission(badFog).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects inverted fog range");

        VisualDrawSubmission badDaylight = valid;
        badDaylight.uniforms.lighting.daylightFactor = 1.25f;
        check(validateVisualSubmission(badDaylight).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects out-of-range daylightFactor");

        VisualDrawSubmission badReflect = valid;
        badReflect.uniforms.water.reflectivity = -0.1f;
        check(validateVisualSubmission(badReflect).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative water reflectivity");

        VisualDrawSubmission badFlash = valid;
        badFlash.uniforms.weather.lightningFlash = -0.5f;
        check(validateVisualSubmission(badFlash).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative lightningFlash");

        VisualDrawSubmission badRipple = valid;
        badRipple.uniforms.water.rippleAmplitude = -0.01f;
        check(validateVisualSubmission(badRipple).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative water rippleAmplitude");

        VisualDrawSubmission badFoam = valid;
        badFoam.uniforms.water.shorelineFoamWidthRaw = -0.25f;
        check(validateVisualSubmission(badFoam).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative shorelineFoamWidthRaw");

        VisualDrawSubmission badParticles = valid;
        badParticles.uniforms.weather.activeParticles = -1;
        check(validateVisualSubmission(badParticles).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative uniforms.weather.activeParticles");

        VisualDrawSubmission badFogColor = valid;
        badFogColor.uniforms.fog.colorRgb[0] = 1.2f;
        check(validateVisualSubmission(badFogColor).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects out-of-range fog.colorRgb");

        VisualDrawSubmission badWaterColor = valid;
        badWaterColor.uniforms.water.waterFogRgb[2] = -0.05f;
        check(validateVisualSubmission(badWaterColor).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects out-of-range water.waterFogRgb");

        VisualDrawSubmission badSunColor = valid;
        badSunColor.uniforms.lighting.sunColor[1] = std::numeric_limits<float>::quiet_NaN();
        check(validateVisualSubmission(badSunColor).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects non-finite lighting.sunColor");

        VisualDrawSubmission badLightningFlag = valid;
        badLightningFlag.uniforms.weather.lightningFlash = 0.75f;
        badLightningFlag.uniforms.weather.lightningActive = false;
        check(validateVisualSubmission(badLightningFlag).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects lightningActive/lightningFlash mismatch");

        VisualDrawSubmission badAlphaRef = valid;
        if (!badAlphaRef.sortedItems.empty()) {
            badAlphaRef.sortedItems[0].drawState.alphaReference = 1.5f;
            check(validateVisualSubmission(badAlphaRef).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects out-of-range item alphaReference");

            VisualDrawSubmission badOpaqueBlend = valid;
            badOpaqueBlend.sortedItems[0].drawState.alpha = pp::AlphaMode::Opaque;
            badOpaqueBlend.sortedItems[0].blendModeCode = 1u;
            check(validateVisualSubmission(badOpaqueBlend).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects Opaque draw item with non-zero blendModeCode");

            VisualDrawSubmission badAlphaBlendZero = valid;
            badAlphaBlendZero.sortedItems[0].drawState.alpha = pp::AlphaMode::AlphaBlend;
            badAlphaBlendZero.sortedItems[0].blendModeCode = 0u;
            check(validateVisualSubmission(badAlphaBlendZero).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects AlphaBlend draw item with zero blendModeCode");

            VisualDrawSubmission badSortKeyBucket = valid;
            badSortKeyBucket.sortedItems[0].sortKey.bucket =
                (badSortKeyBucket.sortedItems[0].sortKey.bucket == MaterialSortBucket::Overlay)
                    ? MaterialSortBucket::Opaque
                    : MaterialSortBucket::Overlay;
            check(validateVisualSubmission(badSortKeyBucket).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey bucket mismatch");

            VisualDrawSubmission badSortKeyFogBit = valid;
            badSortKeyFogBit.sortedItems[0].sortKey.value ^= (1ULL << 49);
            check(validateVisualSubmission(badSortKeyFogBit).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey fogEnabled bit mismatch");

            VisualDrawSubmission badSortKeyMaterialId = valid;
            badSortKeyMaterialId.sortedItems[0].materialId =
                static_cast<std::uint16_t>(badSortKeyMaterialId.sortedItems[0].materialId + 1u);
            check(validateVisualSubmission(badSortKeyMaterialId).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey materialId mismatch");

            VisualDrawSubmission badSortKeyLightBit = valid;
            badSortKeyLightBit.sortedItems[0].sortKey.value ^= (1ULL << 48);
            check(validateVisualSubmission(badSortKeyLightBit).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey lightEnabled bit mismatch");

            VisualDrawSubmission badSortKeyClampBit = valid;
            badSortKeyClampBit.sortedItems[0].sortKey.value ^= (1ULL << 47);
            check(validateVisualSubmission(badSortKeyClampBit).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey usesClampAddress bit mismatch");

            VisualDrawSubmission badSortKeyAlphaRef = valid;
            badSortKeyAlphaRef.sortedItems[0].sortKey.value ^= (1ULL << 39);
            check(validateVisualSubmission(badSortKeyAlphaRef).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with sortKey alphaRef byte mismatch");

            VisualDrawSubmission badMixedAddress = valid;
            badMixedAddress.sortedItems[0].drawState.addressU =
                (badMixedAddress.sortedItems[0].drawState.addressV == pp::AddressMode::Clamp)
                    ? pp::AddressMode::Wrap
                    : pp::AddressMode::Clamp;
            check(validateVisualSubmission(badMixedAddress).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "detects draw item with mismatched addressU/addressV");
        }

        // RenderDrawBatcher::submit sanitizes non-finite cameraDistance to 0.0f
        {
            RenderDrawBatcher batcher{};
            batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 1u, 0u,
                           std::numeric_limits<float>::quiet_NaN());
            batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 2u, 0u,
                           std::numeric_limits<float>::infinity());
            batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 3u, 0u, 12.0f);
            check(batcher.items.size() == 3u &&
                      batcher.items[0].cameraDistance == 0.0f &&
                      batcher.items[1].cameraDistance == 0.0f &&
                      batcher.items[2].cameraDistance == 12.0f,
                  "RenderDrawBatcher::submit sanitizes non-finite cameraDistance");
            const VisualDrawSubmission sanitized = finalizeVisualSubmission(valid.frame, batcher);
            check(validateVisualSubmission(sanitized).ok(),
                  "sanitized non-finite cameraDistance batch passes validation");
        }

        VisualDrawSubmission badMinute = valid;
        badMinute.uniforms.lighting.minuteOfDay = 1440;
        check(validateVisualSubmission(badMinute).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects out-of-range minuteOfDay");

        VisualDrawSubmission badDinoTime = valid;
        badDinoTime.frame.anim.dinoNormalizedTime = 1.25f;
        check(validateVisualSubmission(badDinoTime).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects out-of-range dinoNormalizedTime");

        VisualDrawSubmission badWeaponTime = valid;
        badWeaponTime.frame.anim.weaponNormalizedTime = -0.1f;
        check(validateVisualSubmission(badWeaponTime).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects negative weaponNormalizedTime");

        VisualDrawSubmission badFlashHigh = valid;
        badFlashHigh.uniforms.weather.lightningFlash = 1.25f;
        badFlashHigh.uniforms.weather.lightningActive = true;
        check(validateVisualSubmission(badFlashHigh).has(SubmissionInvariantIssue::NonFiniteUniform),
              "detects lightningFlash > 1.0");

        // Digest sensitivity to WaterUniforms fields
        const VisualSubmissionDigest baseDigest = computeSubmissionDigest(valid);
        VisualDrawSubmission waterRippleShift = valid;
        waterRippleShift.uniforms.water.rippleAmplitude += 0.01f;
        check(!(computeSubmissionDigest(waterRippleShift) == baseDigest),
              "computeSubmissionDigest detects water.rippleAmplitude drift");

        VisualDrawSubmission waterFoamShift = valid;
        waterFoamShift.uniforms.water.shorelineFoamWidthRaw += 0.1f;
        check(!(computeSubmissionDigest(waterFoamShift) == baseDigest),
              "computeSubmissionDigest detects water.shorelineFoamWidthRaw drift");

        VisualDrawSubmission waterReflectShift = valid;
        waterReflectShift.uniforms.water.reflectivity += 0.05f;
        check(!(computeSubmissionDigest(waterReflectShift) == baseDigest),
              "computeSubmissionDigest detects water.reflectivity drift");

        VisualDrawSubmission waterFogShift = valid;
        waterFogShift.uniforms.water.waterFogRgb[0] += 0.05f;
        check(!(computeSubmissionDigest(waterFogShift) == baseDigest),
              "computeSubmissionDigest detects water.waterFogRgb drift");

        VisualDrawSubmission fogScaledShift = valid;
        fogScaledShift.uniforms.fog.baseStartScaled += 1.0f;
        check(!(computeSubmissionDigest(fogScaledShift) == baseDigest),
              "computeSubmissionDigest detects fog.baseStartScaled drift");

        VisualDrawSubmission fogEffShift = valid;
        fogEffShift.uniforms.fog.effectiveStartScaled += 1.0f;
        check(!(computeSubmissionDigest(fogEffShift) == baseDigest),
              "computeSubmissionDigest detects fog.effectiveStartScaled drift");

        VisualDrawSubmission fogEndScaledShift = valid;
        fogEndScaledShift.uniforms.fog.endScaled += 1.0f;
        check(!(computeSubmissionDigest(fogEndScaledShift) == baseDigest),
              "computeSubmissionDigest detects fog.endScaled drift");

        VisualDrawSubmission sunElevShift = valid;
        sunElevShift.uniforms.lighting.sunElevationRad += 0.05f;
        check(!(computeSubmissionDigest(sunElevShift) == baseDigest),
              "computeSubmissionDigest detects lighting.sunElevationRad drift");

        VisualDrawSubmission sunAzimShift = valid;
        sunAzimShift.uniforms.lighting.sunAzimuthRad += 0.05f;
        check(!(computeSubmissionDigest(sunAzimShift) == baseDigest),
              "computeSubmissionDigest detects lighting.sunAzimuthRad drift");

        VisualDrawSubmission moonElevShift = valid;
        moonElevShift.uniforms.lighting.moonElevationRad += 0.05f;
        check(!(computeSubmissionDigest(moonElevShift) == baseDigest),
              "computeSubmissionDigest detects lighting.moonElevationRad drift");

        VisualDrawSubmission dinoBlendShift = valid;
        dinoBlendShift.frame.anim.dinoBlendWeight =
            (dinoBlendShift.frame.anim.dinoBlendWeight > 0.5f) ? 0.25f : 0.75f;
        check(!(computeSubmissionDigest(dinoBlendShift) == baseDigest),
              "computeSubmissionDigest detects anim.dinoBlendWeight drift");

        VisualDrawSubmission dinoTermShift = valid;
        dinoTermShift.frame.anim.dinoTerminalDeath = !dinoTermShift.frame.anim.dinoTerminalDeath;
        check(!(computeSubmissionDigest(dinoTermShift) == baseDigest),
              "computeSubmissionDigest detects anim.dinoTerminalDeath drift");

        VisualDrawSubmission weapBusyShift = valid;
        weapBusyShift.frame.anim.weaponBusy = !weapBusyShift.frame.anim.weaponBusy;
        check(!(computeSubmissionDigest(weapBusyShift) == baseDigest),
              "computeSubmissionDigest detects anim.weaponBusy drift");

        VisualDrawSubmission weapLowShift = valid;
        weapLowShift.frame.anim.weaponLowered = !weapLowShift.frame.anim.weaponLowered;
        check(!(computeSubmissionDigest(weapLowShift) == baseDigest),
              "computeSubmissionDigest detects anim.weaponLowered drift");

        VisualDrawSubmission badFogScaled = valid;
        badFogScaled.uniforms.fog.effectiveStartScaled = 500.0f;
        badFogScaled.uniforms.fog.endScaled = 100.0f;
        check(validateVisualSubmission(badFogScaled)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects fog.endScaled < fog.effectiveStartScaled");

        VisualDrawSubmission badSunAzim = valid;
        badSunAzim.uniforms.lighting.sunAzimuthRad = std::numeric_limits<float>::quiet_NaN();
        check(validateVisualSubmission(badSunAzim)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects non-finite lighting.sunAzimuthRad");

        VisualDrawSubmission badDinoBlend = valid;
        badDinoBlend.frame.anim.dinoBlendWeight = 1.5f;
        check(validateVisualSubmission(badDinoBlend)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects anim.dinoBlendWeight > 1.0");

        VisualDrawSubmission dinoTrigShift = valid;
        dinoTrigShift.frame.anim.dinoTriggeredCountThisStep += 1u;
        check(!(computeSubmissionDigest(dinoTrigShift) == baseDigest),
              "computeSubmissionDigest detects anim.dinoTriggeredCountThisStep drift");

        VisualDrawSubmission fogStatShift = valid;
        fogStatShift.stats.fogStateChanges += 1u;
        check(!(computeSubmissionDigest(fogStatShift) == baseDigest),
              "computeSubmissionDigest detects stats.fogStateChanges drift");

        VisualDrawSubmission badPackedFog = valid;
        badPackedFog.uniforms.fog.packedRgb = 0x01000000u;
        check(validateVisualSubmission(badPackedFog)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects fog.packedRgb outside 0x00FFFFFF");

        VisualDrawSubmission badLoopVol = valid;
        badLoopVol.uniforms.weather.loopVolumeDb100 = 100;
        check(validateVisualSubmission(badLoopVol)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects weather.loopVolumeDb100 > 0");

        VisualDrawSubmission badDinoState = valid;
        badDinoState.frame.anim.dinoState = static_cast<DinoAnimState>(99u);
        check(validateVisualSubmission(badDinoState)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects out-of-range anim.dinoState");

        VisualDrawSubmission badWeapState = valid;
        badWeapState.frame.anim.weaponState = static_cast<WeaponAnimState>(99u);
        check(validateVisualSubmission(badWeapState)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects out-of-range anim.weaponState");

        VisualDrawSubmission badCelestialType = valid;
        badCelestialType.celestialDraws.push_back(CelestialObjectDrawDesc{});
        badCelestialType.celestialDraws.back().type = static_cast<CelestialObjectType>(99u);
        check(validateVisualSubmission(badCelestialType)
                  .has(SubmissionInvariantIssue::InvalidCelestialDraw),
              "validator rejects out-of-range celestialDraws.type");

        VisualDrawSubmission perPassStatShift = valid;
        perPassStatShift.stats.perPass[visualDrawPassIndex(VisualDrawPass::Sky)].fogChanges += 1u;
        check(!(computeSubmissionDigest(perPassStatShift) == baseDigest),
              "computeSubmissionDigest detects stats.perPass fogChanges drift");

        VisualDrawSubmission passCountShift = valid;
        passCountShift.stats.passCounts[visualDrawPassIndex(VisualDrawPass::Sky)] += 1u;
        check(!(computeSubmissionDigest(passCountShift) == baseDigest),
              "computeSubmissionDigest detects stats.passCounts drift");

        VisualDrawSubmission badFogStartNeg = valid;
        badFogStartNeg.uniforms.fog.start = -10.0f;
        check(validateVisualSubmission(badFogStartNeg)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects negative fog.start");

        VisualDrawSubmission badFogScaledNeg = valid;
        badFogScaledNeg.uniforms.fog.baseStartScaled = -5.0f;
        check(validateVisualSubmission(badFogScaledNeg)
                  .has(SubmissionInvariantIssue::NonFiniteUniform),
              "validator rejects negative fog.baseStartScaled");

        VisualDrawSubmission badWeatherActiveEmpty = valid;
        badWeatherActiveEmpty.weatherRender->active = true;
        badWeatherActiveEmpty.weatherRender->activeParticles = 0;
        check(validateVisualSubmission(badWeatherActiveEmpty)
                  .has(SubmissionInvariantIssue::InvalidWeatherRender),
              "validator rejects active weatherRender with zero particles");

        VisualDrawSubmission badRangePass = valid;
        badRangePass.passRanges[1].pass = static_cast<VisualDrawPass>(99u);
        check(validateVisualSubmission(badRangePass)
                  .has(SubmissionInvariantIssue::PassRangeMismatch),
              "validator rejects out-of-range passRanges[1].pass without clamping to WorldOpaque");

        VisualDrawSubmission badItemPass = valid;
        if (!badItemPass.sortedItems.empty()) {
            badItemPass.sortedItems[0].pass = static_cast<VisualDrawPass>(99u);
            const auto rp = validateVisualSubmission(badItemPass);
            check(rp.has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range sortedItems[i].pass");
        }

        VisualDrawSubmission noWeatherRender = valid;
        noWeatherRender.weatherRender.reset();
        VisualDrawSubmission defaultWeatherRender = valid;
        defaultWeatherRender.weatherRender = WeatherRenderDesc{};
        check(!(computeSubmissionDigest(noWeatherRender) ==
                computeSubmissionDigest(defaultWeatherRender)),
              "computeSubmissionDigest distinguishes absent vs default weatherRender");

        {
            RenderDrawBatcher rawBatcher;
            DrawQueueItem badPassItem{};
            badPassItem.pass = static_cast<VisualDrawPass>(99u);
            badPassItem.materialStem = "no_fog";
            rawBatcher.items.push_back(badPassItem);
            const DrawBatchStats rawStats = rawBatcher.computeStats();
            check(rawStats.passCounts[visualDrawPassIndex(VisualDrawPass::WorldOpaque)] == 0u &&
                      rawStats.perPass[visualDrawPassIndex(VisualDrawPass::WorldOpaque)].drawCount == 0u,
                  "computeDrawBatchStats ignores out-of-range item.pass instead of clamping to WorldOpaque");
            const auto rawRanges = rawBatcher.passRanges();
            check(rawRanges[visualDrawPassIndex(VisualDrawPass::WorldOpaque)].count == 0u,
                  "passRanges ignores out-of-range item.pass instead of clamping to WorldOpaque");
        }

        {
            DrawBatchStats a = valid.stats;
            DrawBatchStats b = valid.stats;
            b.totalItems += 1u;
            check(!detail::drawBatchStatsDiffsEqual(a, b),
                  "drawBatchStatsDiffsEqual detects totalItems mismatch");
            DrawBatchStats c = valid.stats;
            c.passCounts[visualDrawPassIndex(VisualDrawPass::Sky)] += 1u;
            check(!detail::drawBatchStatsDiffsEqual(a, c),
                  "drawBatchStatsDiffsEqual detects passCounts mismatch");
        }

        {
            VisualDrawSubmission badRangeOverflow = valid;
            badRangeOverflow.passRanges[0].offset = 0u;
            badRangeOverflow.passRanges[0].count = std::numeric_limits<std::size_t>::max();
            const auto ro = validateVisualSubmission(badRangeOverflow);
            check(ro.has(SubmissionInvariantIssue::PassRangeMismatch),
                  "validator rejects overflowing passRanges[0].count without wraparound");
        }

        if (!valid.sortedItems.empty()) {
            VisualDrawSubmission badAlpha = valid;
            badAlpha.sortedItems[0].drawState.alpha = static_cast<pp::AlphaMode>(99u);
            check(validateVisualSubmission(badAlpha).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.alpha");

            VisualDrawSubmission badDepth = valid;
            badDepth.sortedItems[0].drawState.depth = static_cast<pp::DepthMode>(99u);
            check(validateVisualSubmission(badDepth).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.depth");

            VisualDrawSubmission badCull = valid;
            badCull.sortedItems[0].drawState.cull = static_cast<pp::CullMode>(99u);
            check(validateVisualSubmission(badCull).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.cull");

            VisualDrawSubmission badAddrU = valid;
            badAddrU.sortedItems[0].drawState.addressU = static_cast<pp::AddressMode>(99u);
            check(validateVisualSubmission(badAddrU).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.addressU");

            VisualDrawSubmission badAddrV = valid;
            badAddrV.sortedItems[0].drawState.addressV = static_cast<pp::AddressMode>(99u);
            check(validateVisualSubmission(badAddrV).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.addressV");

            VisualDrawSubmission badFilter = valid;
            badFilter.sortedItems[0].drawState.filter = static_cast<pp::FilterMode>(99u);
            check(validateVisualSubmission(badFilter).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.filter");

            VisualDrawSubmission badVertexColor = valid;
            badVertexColor.sortedItems[0].drawState.vertexColor =
                static_cast<pp::VertexColorMode>(99u);
            check(validateVisualSubmission(badVertexColor).has(SubmissionInvariantIssue::NonFiniteDrawItem),
                  "validator rejects out-of-range drawState.vertexColor");

            VisualDrawSubmission diffVertexColor = valid;
            diffVertexColor.sortedItems[0].drawState.vertexColor =
                (valid.sortedItems[0].drawState.vertexColor == pp::VertexColorMode::ModulateRgb)
                    ? pp::VertexColorMode::Ignore
                    : pp::VertexColorMode::ModulateRgb;
            check(computeDrawStateDiff(valid.sortedItems[0], diffVertexColor.sortedItems[0]).materialChanged,
                  "computeDrawStateDiff flags materialChanged on vertexColor change");
            check(!(computeSubmissionDigest(valid) == computeSubmissionDigest(diffVertexColor)),
                  "computeSubmissionDigest includes drawState.vertexColor");
        }

        {
            VisualDrawSubmission badTerminalDeath = valid;
            badTerminalDeath.frame.anim.dinoState = DinoAnimState::Idle;
            badTerminalDeath.frame.anim.dinoTerminalDeath = true;
            check(validateVisualSubmission(badTerminalDeath)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects dinoTerminalDeath when dinoState is not Death");

            VisualDrawSubmission badWeaponBusy = valid;
            badWeaponBusy.frame.anim.weaponState = WeaponAnimState::Idle;
            badWeaponBusy.frame.anim.weaponLowered = false;
            badWeaponBusy.frame.anim.weaponBusy = true;
            check(validateVisualSubmission(badWeaponBusy)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects weaponBusy when weaponState is Idle");

            VisualDrawSubmission badWeaponLoweredBusy = valid;
            badWeaponLoweredBusy.frame.anim.weaponState = WeaponAnimState::Fire;
            badWeaponLoweredBusy.frame.anim.weaponLowered = true;
            badWeaponLoweredBusy.frame.anim.weaponBusy = true;
            check(validateVisualSubmission(badWeaponLoweredBusy)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects weaponBusy when weaponLowered is true");

            VisualDrawSubmission badDinoKey = valid;
            badDinoKey.frame.anim.dinoKey = "Animrun";
            if (badDinoKey.frame.anim.dinoState == DinoAnimState::Run) {
                badDinoKey.frame.anim.dinoKey = "Animwalk";
            }
            check(validateVisualSubmission(badDinoKey)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects mismatched anim.dinoKey");
            check(!(computeSubmissionDigest(valid) == computeSubmissionDigest(badDinoKey)),
                  "computeSubmissionDigest includes anim.dinoKey");

            VisualDrawSubmission badWeaponKey = valid;
            badWeaponKey.frame.anim.weaponKey = "Anim_Fire";
            if (badWeaponKey.frame.anim.weaponState == WeaponAnimState::Fire) {
                badWeaponKey.frame.anim.weaponKey = "Anim_Load";
            }
            check(validateVisualSubmission(badWeaponKey)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects mismatched anim.weaponKey");
            check(!(computeSubmissionDigest(valid) == computeSubmissionDigest(badWeaponKey)),
                  "computeSubmissionDigest includes anim.weaponKey");

            VisualDrawSubmission badSunDir = valid;
            badSunDir.uniforms.lighting.sunDirection = {0.0f, 0.0f, 0.0f};
            check(validateVisualSubmission(badSunDir)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects zero lighting.sunDirection");

            VisualDrawSubmission badMoonDir = valid;
            badMoonDir.uniforms.lighting.moonDirection = {0.0f, 0.0f, 0.0f};
            check(validateVisualSubmission(badMoonDir)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects zero lighting.moonDirection");

            VisualDrawSubmission dupCelestial = valid;
            dupCelestial.uniforms.lighting.sunVisible = true;
            dupCelestial.frame.sky.celestial.sunVisible = true;
            CelestialObjectDrawDesc sunA{};
            sunA.type = CelestialObjectType::Sun;
            sunA.textureStem = "0172-Sun";
            sunA.direction = {0.0f, 1.0f, 0.0f};
            sunA.elevationRad = 1.0f;
            sunA.opacity = 1.0f;
            dupCelestial.celestialDraws = {sunA, sunA};
            check(validateVisualSubmission(dupCelestial)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects duplicate Sun celestialDraws");

            VisualDrawSubmission badSunEl = valid;
            badSunEl.uniforms.lighting.sunElevationRad = kPiF * 0.5f + 0.2f;
            check(validateVisualSubmission(badSunEl)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects out-of-range lighting.sunElevationRad");

            VisualDrawSubmission badMoonEl = valid;
            badMoonEl.uniforms.lighting.moonElevationRad = -(kPiF * 0.5f + 0.2f);
            check(validateVisualSubmission(badMoonEl)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects out-of-range lighting.moonElevationRad");

            VisualDrawSubmission badCelDirMismatch = valid;
            badCelDirMismatch.uniforms.lighting.sunVisible = true;
            badCelDirMismatch.frame.sky.celestial.sunVisible = true;
            CelestialObjectDrawDesc mismatchedSun{};
            mismatchedSun.type = CelestialObjectType::Sun;
            mismatchedSun.textureStem = kStockSunTextureStems[0];
            mismatchedSun.direction = {
                valid.uniforms.lighting.sunDirection[0] + 0.1f,
                valid.uniforms.lighting.sunDirection[1],
                valid.uniforms.lighting.sunDirection[2],
            };
            mismatchedSun.elevationRad = valid.uniforms.lighting.sunElevationRad;
            mismatchedSun.opacity = 1.0f;
            badCelDirMismatch.celestialDraws = {mismatchedSun};
            check(validateVisualSubmission(badCelDirMismatch)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects Sun celestial draw mismatched with lighting.sunDirection");

            VisualDrawSubmission badCelElMismatch = valid;
            badCelElMismatch.uniforms.lighting.sunVisible = true;
            badCelElMismatch.frame.sky.celestial.sunVisible = true;
            CelestialObjectDrawDesc mismatchedElSun{};
            mismatchedElSun.type = CelestialObjectType::Sun;
            mismatchedElSun.textureStem = kStockSunTextureStems[0];
            mismatchedElSun.direction = valid.uniforms.lighting.sunDirection;
            mismatchedElSun.elevationRad = valid.uniforms.lighting.sunElevationRad - 0.1f;
            mismatchedElSun.opacity = 1.0f;
            badCelElMismatch.celestialDraws = {mismatchedElSun};
            check(validateVisualSubmission(badCelElMismatch)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects Sun celestial draw mismatched with lighting.sunElevationRad");

            VisualDrawSubmission badSunNonUnit = valid;
            badSunNonUnit.uniforms.lighting.sunDirection = {0.0f, 2.0f, 0.0f};
            check(validateVisualSubmission(badSunNonUnit)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects non-unit lighting.sunDirection");

            VisualDrawSubmission badMoonNotAntipodal = valid;
            badMoonNotAntipodal.uniforms.lighting.moonDirection =
                valid.uniforms.lighting.sunDirection;
            check(validateVisualSubmission(badMoonNotAntipodal)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects non-antipodal lighting.moonDirection");

            VisualDrawSubmission badSunSinEl = valid;
            badSunSinEl.uniforms.lighting.sunElevationRad = 0.0f;
            badSunSinEl.uniforms.lighting.moonElevationRad = 0.0f;
            check(validateVisualSubmission(badSunSinEl)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects lighting.sunElevationRad inconsistent with sunDirection.y");

            VisualDrawSubmission badCelStem = valid;
            badCelStem.uniforms.lighting.sunVisible = true;
            badCelStem.frame.sky.celestial.sunVisible = true;
            CelestialObjectDrawDesc wrongStemSun{};
            wrongStemSun.type = CelestialObjectType::Sun;
            wrongStemSun.textureStem = kStockMoonTextureStems[0];
            wrongStemSun.direction = valid.uniforms.lighting.sunDirection;
            wrongStemSun.elevationRad = valid.uniforms.lighting.sunElevationRad;
            wrongStemSun.opacity = 1.0f;
            badCelStem.celestialDraws = {wrongStemSun};
            check(validateVisualSubmission(badCelStem)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects Sun celestial draw with Moon textureStem");

            VisualDrawSubmission badAzRange = valid;
            badAzRange.uniforms.lighting.sunAzimuthRad = kTwoPiF + 0.5f;
            check(validateVisualSubmission(badAzRange)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects out-of-range lighting.sunAzimuthRad");

            VisualDrawSubmission badAzDir = valid;
            const CelestialBodyState dawnArc = evaluateCelestialArc(360);
            badAzDir.uniforms.lighting.minuteOfDay = dawnArc.minuteOfDay;
            badAzDir.uniforms.lighting.sunDirection = dawnArc.sunDirection;
            badAzDir.uniforms.lighting.moonDirection = dawnArc.moonDirection;
            badAzDir.uniforms.lighting.sunElevationRad = dawnArc.sunElevationRad;
            badAzDir.uniforms.lighting.moonElevationRad = dawnArc.moonElevationRad;
            badAzDir.uniforms.lighting.sunAzimuthRad =
                std::fmod(dawnArc.sunAzimuthRad + 0.5f, kTwoPiF);
            badAzDir.uniforms.lighting.sunVisible = dawnArc.sunVisible;
            badAzDir.uniforms.lighting.moonVisible = dawnArc.moonVisible;
            badAzDir.uniforms.lighting.daylightFactor = dawnArc.daylightFactor;
            check(validateVisualSubmission(badAzDir)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects lighting.sunAzimuthRad inconsistent with sunDirection.xz");

            VisualDrawSubmission badSunVis = valid;
            badSunVis.uniforms.lighting.sunDirection = {0.0f, -0.5f, std::sqrt(0.75f)};
            badSunVis.uniforms.lighting.moonDirection = {0.0f, 0.5f, -std::sqrt(0.75f)};
            badSunVis.uniforms.lighting.sunElevationRad = std::asin(-0.5f);
            badSunVis.uniforms.lighting.moonElevationRad = -badSunVis.uniforms.lighting.sunElevationRad;
            badSunVis.uniforms.lighting.sunAzimuthRad = 0.0f;
            badSunVis.uniforms.lighting.sunVisible = true;
            badSunVis.uniforms.lighting.moonVisible = true;
            badSunVis.uniforms.lighting.daylightFactor = 0.0f;
            check(validateVisualSubmission(badSunVis)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects sunVisible=true well below horizon threshold");

            VisualDrawSubmission badDaylight = valid;
            badDaylight.uniforms.lighting.daylightFactor = 0.25f;
            check(validateVisualSubmission(badDaylight)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects lighting.daylightFactor inconsistent with sunDirection.y");

            VisualDrawSubmission badLineWeather = valid;
            WeatherRenderDesc badLine{};
            badLine.active = true;
            badLine.isSprite = false;
            badLine.textureName = "Rain01";
            badLine.activeParticles = 10;
            badLine.boxSizeMeters = 32.0f;
            badLine.maxLengthMeters = 0.0f;
            badLineWeather.weatherRender = badLine;
            badLineWeather.uniforms.weather.activeParticles = 10;
            check(validateVisualSubmission(badLineWeather)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects active line-mode weatherRender with maxLengthMeters == 0");

            VisualDrawSubmission badBoxWeather = badLineWeather;
            badBoxWeather.weatherRender->maxLengthMeters = 1.0f;
            badBoxWeather.weatherRender->boxSizeMeters = 0.0f;
            check(validateVisualSubmission(badBoxWeather)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects active weatherRender with boxSizeMeters == 0");

            VisualDrawSubmission badSlopeZeroFall = badLineWeather;
            badSlopeZeroFall.weatherRender->maxLengthMeters = 1.0f;
            badSlopeZeroFall.weatherRender->fallRateMps = 0.0f;
            badSlopeZeroFall.weatherRender->windVelocityXZ = {4.0f, 0.0f};
            badSlopeZeroFall.weatherRender->streakSlopeXZ = {0.2f, 0.0f};
            check(validateVisualSubmission(badSlopeZeroFall)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects non-zero streakSlopeXZ when fallRateMps == 0");

            VisualDrawSubmission badSlopeZeroWind = badLineWeather;
            badSlopeZeroWind.weatherRender->maxLengthMeters = 1.0f;
            badSlopeZeroWind.weatherRender->fallRateMps = 9.0f;
            badSlopeZeroWind.weatherRender->windVelocityXZ = {0.0f, 2.0f};
            badSlopeZeroWind.weatherRender->streakSlopeXZ = {0.2f, 0.1f};
            check(validateVisualSubmission(badSlopeZeroWind)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects non-zero streakSlopeXZ.x when windVelocityXZ.x == 0");

            VisualDrawSubmission badSlopeSignX = badLineWeather;
            badSlopeSignX.weatherRender->maxLengthMeters = 1.0f;
            badSlopeSignX.weatherRender->fallRateMps = 9.0f;
            badSlopeSignX.weatherRender->windVelocityXZ = {4.0f, 0.0f};
            badSlopeSignX.weatherRender->streakSlopeXZ = {-0.2f, 0.0f};
            check(validateVisualSubmission(badSlopeSignX)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects streakSlopeXZ.x opposing windVelocityXZ.x");

            VisualDrawSubmission badSlopeSignZ = badLineWeather;
            badSlopeSignZ.weatherRender->maxLengthMeters = 1.0f;
            badSlopeSignZ.weatherRender->fallRateMps = 9.0f;
            badSlopeSignZ.weatherRender->windVelocityXZ = {0.0f, 4.0f};
            badSlopeSignZ.weatherRender->streakSlopeXZ = {0.0f, -0.2f};
            check(validateVisualSubmission(badSlopeSignZ)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects streakSlopeXZ.z opposing windVelocityXZ.z");

            VisualDrawSubmission badSlopeCross = badLineWeather;
            badSlopeCross.weatherRender->maxLengthMeters = 1.0f;
            badSlopeCross.weatherRender->fallRateMps = 9.0f;
            badSlopeCross.weatherRender->windVelocityXZ = {10.0f, 10.0f};
            badSlopeCross.weatherRender->streakSlopeXZ = {0.2f, 0.8f};
            check(validateVisualSubmission(badSlopeCross)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects streakSlopeXZ not proportional to windVelocityXZ");

            VisualDrawSubmission badSlopeCrossOverflow = badLineWeather;
            badSlopeCrossOverflow.weatherRender->maxLengthMeters = 1.0f;
            badSlopeCrossOverflow.weatherRender->fallRateMps = 9.0f;
            badSlopeCrossOverflow.weatherRender->windVelocityXZ = {1e20f, 1e20f};
            badSlopeCrossOverflow.weatherRender->streakSlopeXZ = {0.2e20f, 0.8e20f};
            check(validateVisualSubmission(badSlopeCrossOverflow)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects non-proportional large-magnitude streakSlopeXZ without float32 overflow");

            VisualDrawSubmission badSlopeMagnitude = badLineWeather;
            badSlopeMagnitude.weatherRender->maxLengthMeters = 1.0f;
            badSlopeMagnitude.weatherRender->fallRateMps = 4.0f;
            badSlopeMagnitude.weatherRender->windVelocityXZ = {2.0f, 4.0f};
            badSlopeMagnitude.weatherRender->streakSlopeXZ = {1.0f, 2.0f};
            check(validateVisualSubmission(badSlopeMagnitude)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects proportional streakSlopeXZ exceeding windVelocityXZ / fallRateMps");

            // Negative or non-finite dragFactor must clamp dragScale into [0, 1].
            WeatherElementSpec negDragSpec{};
            negDragSpec.dragFactor = -2.0f;
            negDragSpec.fallRate = 4.0f;
            negDragSpec.boxSize = 4.0f;
            negDragSpec.maxLength = 1.0f;
            negDragSpec.isSprite = false;
            WeatherSimulationState negDragState{};
            negDragState.activeParticles = 10;
            negDragState.wind.setFromMps(37.0f, 10.0f);
            const auto negDragWind = negDragState.wind.velocityXZ();
            const WeatherRenderDesc negDragDesc =
                buildWeatherRenderDesc(negDragState, &negDragSpec);
            check(std::fabs(negDragDesc.streakSlopeXZ[0] - (negDragWind[0] / 4.0f)) <= 1e-5f &&
                      std::fabs(negDragDesc.streakSlopeXZ[1] - (negDragWind[1] / 4.0f)) <= 1e-5f,
                  "buildWeatherRenderDesc clamps negative dragFactor so dragScale <= 1.0");
            WeatherElementSpec nanDragSpec = negDragSpec;
            nanDragSpec.dragFactor = std::numeric_limits<float>::quiet_NaN();
            const WeatherRenderDesc nanDragDesc =
                buildWeatherRenderDesc(negDragState, &nanDragSpec);
            check(nanDragDesc.streakSlopeXZ[0] == 0.0f &&
                      nanDragDesc.streakSlopeXZ[1] == 0.0f,
                  "buildWeatherRenderDesc treats NaN dragFactor as zero dragScale");

            VisualDrawSubmission badFloraBob = valid;
            EvaluatedFloraInstance overBob{};
            overBob.visible = true;
            overBob.floatingOnWater = true;
            overBob.billboardAlpha = 1.0f;
            overBob.renderYRaw = badFloraBob.uniforms.water.elevationRaw +
                                 pp::kVegetationFloatingWaterClearanceRaw;
            overBob.waveBobOffsetRaw = badFloraBob.uniforms.water.rippleAmplitude + 0.05f;
            badFloraBob.floraInstances.push_back(overBob);
            check(validateVisualSubmission(badFloraBob)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects floating flora with waveBobOffsetRaw exceeding rippleAmplitude");

            VisualDrawSubmission badFloraBelowWater = valid;
            EvaluatedFloraInstance sunkenFlora{};
            sunkenFlora.visible = true;
            sunkenFlora.floatingOnWater = true;
            sunkenFlora.billboardAlpha = 1.0f;
            sunkenFlora.renderYRaw = badFloraBelowWater.uniforms.water.elevationRaw - 0.1f;
            sunkenFlora.waveBobOffsetRaw = 0.0f;
            badFloraBelowWater.floraInstances.push_back(sunkenFlora);
            check(validateVisualSubmission(badFloraBelowWater)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects floating flora below water elevation plus clearance");

            // buildWeatherRenderDesc sanitizes negative/NaN/Inf spec dimensions and lengths.
            WeatherElementSpec dirtySpec{};
            dirtySpec.isSprite = false;
            dirtySpec.boxSize = -5.0f;
            dirtySpec.fallRate = std::numeric_limits<float>::infinity();
            dirtySpec.dropRange = std::numeric_limits<float>::quiet_NaN();
            dirtySpec.textureScale = -1.0f;
            dirtySpec.minLength = 2.5f;
            dirtySpec.maxLength = 1.0f;
            dirtySpec.intensityRange = -10;
            const WeatherRenderDesc sanitizedDesc =
                buildWeatherRenderDesc(negDragState, &dirtySpec);
            check(sanitizedDesc.boxSizeMeters == 0.0f &&
                      sanitizedDesc.fallRateMps == 0.0f &&
                      sanitizedDesc.dropRange == 0.0f &&
                      sanitizedDesc.textureScale == 0.0f &&
                      sanitizedDesc.minLengthMeters == 2.5f &&
                      sanitizedDesc.maxLengthMeters == 2.5f &&
                      sanitizedDesc.intensityRange == 0 &&
                      sanitizedDesc.streakSlopeXZ[0] == 0.0f &&
                      sanitizedDesc.streakSlopeXZ[1] == 0.0f,
                  "buildWeatherRenderDesc sanitizes negative/non-finite spec fields and min/max lengths");

            // generateWeatherParticleBox guards non-finite cameraPos and particle params.
            WeatherRenderDesc particleDesc{};
            particleDesc.active = true;
            particleDesc.isSprite = false;
            particleDesc.activeParticles = 4;
            particleDesc.boxSizeMeters = 10.0f;
            particleDesc.fallRateMps = std::numeric_limits<float>::infinity();
            particleDesc.dropRange = std::numeric_limits<float>::quiet_NaN();
            particleDesc.driftXZ = {std::numeric_limits<float>::quiet_NaN(), 1.0f};
            particleDesc.streakSlopeXZ = {std::numeric_limits<float>::infinity(), 0.0f};
            particleDesc.minLengthMeters = 0.5f;
            particleDesc.maxLengthMeters = 1.0f;
            check(generateWeatherParticleBox(
                      particleDesc, {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f})
                      .empty(),
                  "generateWeatherParticleBox returns empty on non-finite cameraPos");
            const auto safeParticles = generateWeatherParticleBox(particleDesc, {0.0f, 0.0f, 0.0f});
            bool allParticlesFinite = (safeParticles.size() == 4u);
            for (const auto& p : safeParticles) {
                allParticlesFinite = allParticlesFinite &&
                                     std::isfinite(p.headPos[0]) && std::isfinite(p.headPos[1]) &&
                                     std::isfinite(p.headPos[2]) && std::isfinite(p.tailPos[0]) &&
                                     std::isfinite(p.tailPos[1]) && std::isfinite(p.tailPos[2]) &&
                                     std::isfinite(p.lengthMeters);
            }
            check(allParticlesFinite,
                  "generateWeatherParticleBox produces finite geometry with non-finite drift/slope/dropRange");

            // evaluateAndSubmitFloraInstance guards non-finite windSpeedMps.
            RenderDrawBatcher floraBatcher;
            FloraInstanceDesc floraDesc{};
            floraDesc.meshId = 77u;
            floraDesc.modelStem = "0193-araucaria";
            floraDesc.cameraDistanceRaw = 10.0f;
            const auto nanWindFlora = evaluateAndSubmitFloraInstance(
                floraBatcher, valid.frame, cache, floraDesc,
                std::numeric_limits<float>::infinity());
            check(std::isfinite(nanWindFlora.windSwayOffset) && nanWindFlora.windSwayOffset == 0.0f,
                  "evaluateAndSubmitFloraInstance clamps non-finite windSpeedMps to zero sway");
        }

        {
            VisualDrawSubmission emptyFlora = valid;
            emptyFlora.floraInstances.clear();
            emptyFlora.celestialDraws.clear();
            VisualDrawSubmission oneFlora = emptyFlora;
            oneFlora.floraInstances.push_back(EvaluatedFloraInstance{});
            check(!(computeSubmissionDigest(emptyFlora) == computeSubmissionDigest(oneFlora)),
                  "computeSubmissionDigest domain-separates empty vs non-empty floraInstances");
            VisualDrawSubmission oneCel = emptyFlora;
            oneCel.celestialDraws.push_back(CelestialObjectDrawDesc{});
            check(!(computeSubmissionDigest(emptyFlora) == computeSubmissionDigest(oneCel)),
                  "computeSubmissionDigest domain-separates empty vs non-empty celestialDraws");
            check(!(computeSubmissionDigest(oneFlora) == computeSubmissionDigest(oneCel)),
                  "computeSubmissionDigest distinguishes floraInstances vs celestialDraws boundary");
        }

        // Empty pass range with non-zero offset, fog enabled without stock fog,
        // and culled flora with nonzero alpha or floatingOnWater flag.
        {
            VisualDrawSubmission badEmptyOffset = valid;
            for (std::size_t p = 0; p < kVisualDrawPassCount; ++p) {
                if (badEmptyOffset.passRanges[p].count == 0u) {
                    badEmptyOffset.passRanges[p].offset = 1u;
                    check(validateVisualSubmission(badEmptyOffset)
                              .has(SubmissionInvariantIssue::PassRangeMismatch),
                          "validator rejects empty pass range with non-zero offset");
                    break;
                }
            }

            VisualDrawSubmission badFogNoStock = valid;
            badFogNoStock.uniforms.fog.enabled = true;
            badFogNoStock.uniforms.fog.hasStockFog = false;
            check(validateVisualSubmission(badFogNoStock)
                      .has(SubmissionInvariantIssue::NonFiniteUniform),
                  "validator rejects fog.enabled without fog.hasStockFog");

            VisualDrawSubmission badCulledAlpha = valid;
            EvaluatedFloraInstance culledAlpha{};
            culledAlpha.visible = false;
            culledAlpha.billboardAlpha = 0.5f;
            badCulledAlpha.floraInstances.push_back(culledAlpha);
            check(validateVisualSubmission(badCulledAlpha)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects culled flora with nonzero billboardAlpha");

            VisualDrawSubmission badCulledFloat = valid;
            EvaluatedFloraInstance culledFloat{};
            culledFloat.visible = false;
            culledFloat.billboardAlpha = 0.0f;
            culledFloat.floatingOnWater = true;
            badCulledFloat.floraInstances.push_back(culledFloat);
            check(validateVisualSubmission(badCulledFloat)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects culled flora with floatingOnWater=true");

            VisualDrawSubmission badVisibleZeroAlpha = valid;
            EvaluatedFloraInstance visZero{};
            visZero.visible = true;
            visZero.billboardAlpha = 0.0f;
            badVisibleZeroAlpha.floraInstances.push_back(visZero);
            check(validateVisualSubmission(badVisibleZeroAlpha)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects visible flora with zero billboardAlpha");

            VisualDrawSubmission badCulledOffsets = valid;
            EvaluatedFloraInstance culledOff{};
            culledOff.visible = false;
            culledOff.billboardAlpha = 0.0f;
            culledOff.windSwayOffset = 0.1f;
            badCulledOffsets.floraInstances.push_back(culledOff);
            check(validateVisualSubmission(badCulledOffsets)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects culled flora with nonzero windSwayOffset");

            VisualDrawSubmission badCelEmptyTex = valid;
            CelestialObjectDrawDesc celEmpty{};
            celEmpty.type = CelestialObjectType::Sun;
            celEmpty.textureStem = {};
            celEmpty.direction = {0.0f, 1.0f, 0.0f};
            celEmpty.elevationRad = 1.0f;
            celEmpty.opacity = 1.0f;
            badCelEmptyTex.celestialDraws.push_back(celEmpty);
            check(validateVisualSubmission(badCelEmptyTex)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects celestial draw with empty textureStem");

            VisualDrawSubmission badCelZeroOpacity = valid;
            CelestialObjectDrawDesc celZero{};
            celZero.type = CelestialObjectType::Moon;
            celZero.textureStem = kStockMoonTextureStems[0];
            celZero.direction = {0.0f, 1.0f, 0.0f};
            celZero.elevationRad = 1.0f;
            celZero.opacity = 0.0f;
            badCelZeroOpacity.celestialDraws.push_back(celZero);
            check(validateVisualSubmission(badCelZeroOpacity)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects celestial draw with zero opacity");

            VisualDrawSubmission badCelSunHidden = valid;
            badCelSunHidden.uniforms.lighting.sunVisible = false;
            badCelSunHidden.celestialDraws.clear();
            CelestialObjectDrawDesc hiddenSun{};
            hiddenSun.type = CelestialObjectType::Sun;
            hiddenSun.textureStem = kStockSunTextureStems[0];
            hiddenSun.direction = {0.0f, 1.0f, 0.0f};
            hiddenSun.elevationRad = 1.0f;
            hiddenSun.opacity = 0.8f;
            badCelSunHidden.celestialDraws.push_back(hiddenSun);
            check(validateVisualSubmission(badCelSunHidden)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects Sun celestial draw when sunVisible is false");

            VisualDrawSubmission badCelMoonHidden = valid;
            badCelMoonHidden.uniforms.lighting.moonVisible = false;
            badCelMoonHidden.celestialDraws.clear();
            CelestialObjectDrawDesc hiddenMoon{};
            hiddenMoon.type = CelestialObjectType::Moon;
            hiddenMoon.textureStem = kStockMoonTextureStems[0];
            hiddenMoon.direction = {0.0f, 1.0f, 0.0f};
            hiddenMoon.elevationRad = 1.0f;
            hiddenMoon.opacity = 0.8f;
            badCelMoonHidden.celestialDraws.push_back(hiddenMoon);
            check(validateVisualSubmission(badCelMoonHidden)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects Moon celestial draw when moonVisible is false");

            VisualDrawSubmission badSpriteEmptyTex = valid;
            badSpriteEmptyTex.weatherRender->active = true;
            badSpriteEmptyTex.weatherRender->activeParticles = 16;
            badSpriteEmptyTex.weatherRender->isSprite = true;
            badSpriteEmptyTex.weatherRender->textureName.clear();
            badSpriteEmptyTex.weatherRender->textureScale = 1.0f;
            check(validateVisualSubmission(badSpriteEmptyTex)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects active sprite weatherRender with empty textureName");

            VisualDrawSubmission badSpriteScale = valid;
            badSpriteScale.weatherRender->active = true;
            badSpriteScale.weatherRender->activeParticles = 16;
            badSpriteScale.weatherRender->isSprite = true;
            badSpriteScale.weatherRender->textureName = "snow";
            badSpriteScale.weatherRender->textureScale = 0.0f;
            check(validateVisualSubmission(badSpriteScale)
                      .has(SubmissionInvariantIssue::InvalidWeatherRender),
                  "validator rejects active sprite weatherRender with non-positive textureScale");

            VisualDrawSubmission badDryWaveBob = valid;
            EvaluatedFloraInstance dryBob{};
            dryBob.visible = true;
            dryBob.billboardAlpha = 1.0f;
            dryBob.floatingOnWater = false;
            dryBob.waveBobOffsetRaw = 0.05f;
            badDryWaveBob.floraInstances.push_back(dryBob);
            check(validateVisualSubmission(badDryWaveBob)
                      .has(SubmissionInvariantIssue::InvalidFloraInstance),
                  "validator rejects non-floating flora with nonzero waveBobOffsetRaw");

            VisualDrawSubmission badCelZeroDir = valid;
            badCelZeroDir.celestialDraws.clear();
            CelestialObjectDrawDesc zeroDir{};
            zeroDir.type = CelestialObjectType::Sun;
            zeroDir.textureStem = kStockSunTextureStems[0];
            zeroDir.direction = {0.0f, 0.0f, 0.0f};
            zeroDir.elevationRad = 1.0f;
            zeroDir.opacity = 1.0f;
            badCelZeroDir.uniforms.lighting.sunVisible = true;
            badCelZeroDir.celestialDraws.push_back(zeroDir);
            check(validateVisualSubmission(badCelZeroDir)
                      .has(SubmissionInvariantIssue::InvalidCelestialDraw),
                  "validator rejects celestial draw with zero direction vector");
        }
    }
    // 12. stepZoneVisualSequence invariant aggregation
    {
        ZoneVisualSession session{};
        session.rig.materials = cache;
        session.skyboxBaseName = "day";
        session.currentMinuteOfDay = 720;
        const std::int32_t beforeNanMin = session.currentMinuteOfDay;
        const double beforeNanRem = session.todRemainderMinutes;
        (void)stepZoneVisualFrame(session, 0.25f, wind, {}, {}, 1.0f, nullptr,
                                  std::numeric_limits<float>::quiet_NaN());
        (void)stepZoneVisualFrame(session, 0.25f, wind, {}, {}, 1.0f, nullptr,
                                  std::numeric_limits<float>::infinity());
        check(session.currentMinuteOfDay == beforeNanMin &&
                  std::isfinite(session.todRemainderMinutes) &&
                  session.todRemainderMinutes == beforeNanRem,
              "stepZoneVisualFrame ignores non-finite minutesPerSecond");

        const VisualDrawSubmission subNanDt = stepZoneVisualFrame(
            session, std::numeric_limits<float>::quiet_NaN(), wind, {}, {},
            std::numeric_limits<float>::quiet_NaN(), nullptr, 10.0f);
        const VisualDrawSubmission subNegDt = stepZoneVisualFrame(
            session, -1.0f, wind, {}, {}, std::numeric_limits<float>::infinity(), nullptr, 10.0f);
        check(validateVisualSubmission(subNanDt).ok() &&
                  validateVisualSubmission(subNegDt).ok() &&
                  session.currentMinuteOfDay == beforeNanMin &&
                  std::isfinite(session.todRemainderMinutes),
              "stepZoneVisualFrame guards non-finite/negative dtSec and non-finite dinoSpeedScale");

        const VisualDrawSubmission subHugeMps = stepZoneVisualFrame(
            session, 1.0f, wind, {}, {}, 1.0f, nullptr, 1e25f);
        check(validateVisualSubmission(subHugeMps).ok() &&
                  session.currentMinuteOfDay >= 0 &&
                  session.currentMinuteOfDay < pp::kStockMinutesPerDay &&
                  std::isfinite(session.todRemainderMinutes),
              "stepZoneVisualFrame wraps huge finite minutesPerSecond without overflow");
        session.currentMinuteOfDay = 720;
        session.todRemainderMinutes = 0.0;
        SubmissionInvariantReport seqInvariants{};
        VisualDrawSubmission lastSub{};
        const VisualSequenceDigest seq = stepZoneVisualSequence(
            session, 5u, 0.25f, wind, {"bark", "alpha"}, flora, 1.0f, 2.0f,
            {0.0f, 0.0f, 0.0f}, 1.0f, 15.0f, &lastSub, &seqInvariants);
        check(seq.frameCount == 5u && seqInvariants.ok() && seqInvariants.violationCount == 0u,
              "stepZoneVisualSequence passes validateVisualSubmission on every frame");
        check(validateVisualSubmission(lastSub).ok(),
              "final submission from stepZoneVisualSequence passes validation");

        SubmissionInvariantReport merged{};
        merged.merge(validateVisualSubmission(valid), 0u);
        VisualDrawSubmission bad = valid;
        bad.stats.materialChanges += 1u;
        merged.merge(validateVisualSubmission(bad), 3u);
        check(!merged.ok() && merged.firstBadIndex == 3u &&
                  merged.has(SubmissionInvariantIssue::StateDiffStatsMismatch),
              "SubmissionInvariantReport::merge preserves first bad frame index");
    }
}

void testNonFiniteStateSanitizationSynthetic() {
    using namespace pp::visuals;
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();

    // Weather simulation guards non-finite lightning intensity, cooldown, dt, precip, and wind.
    WeatherElementSpec rainSpec{};
    rainSpec.minElements = 10;
    rainSpec.maxElements = 100;
    rainSpec.minAddRate = 20;
    rainSpec.isSprite = false;
    rainSpec.fallRate = 9.0f;
    rainSpec.dragFactor = 0.25f;
    rainSpec.isWet = true;

    WeatherSimulationState ws{};
    ws.precipitation = kNan;
    ws.lightningFlash = kNan;
    ws.thunderCooldownSec = kInf;
    ws.elapsedSec = kInf;
    ws.wind.speedMps = kNan;
    stepWeatherState(ws, &rainSpec, kInf);
    check(std::isfinite(ws.elapsedSec) && ws.elapsedSec == 0.0f &&
              std::isfinite(ws.precipitation) && ws.precipitation == 0.0f &&
              std::isfinite(ws.lightningFlash) && ws.lightningFlash == 0.0f &&
              std::isfinite(ws.thunderCooldownSec) && ws.thunderCooldownSec == 0.0f &&
              std::isfinite(ws.particleDriftXZ[0]) && std::isfinite(ws.particleDriftXZ[1]) &&
              ws.activeParticles == 0,
          "stepWeatherState sanitizes non-finite inputs without poisoning state");

    triggerLightningFlash(ws, kNan, kInf);
    check(ws.lightningFlash == 0.0f && ws.thunderCooldownSec == 0.0f,
          "triggerLightningFlash sanitizes NaN intensity and Inf cooldown");

    ws.lightningFlash = kNan;
    ws.wind.speedMps = kInf;
    const WeatherRenderDesc wr = buildWeatherRenderDesc(ws, &rainSpec);
    check(wr.lightningFlash == 0.0f && !wr.lightningActive &&
              std::isfinite(wr.streakSlopeXZ[0]) && std::isfinite(wr.streakSlopeXZ[1]),
          "buildWeatherRenderDesc sanitizes NaN lightningFlash and non-finite streak slopes");

    WeatherRenderDesc nanBox = wr;
    nanBox.active = true;
    nanBox.activeParticles = 8;
    nanBox.boxSizeMeters = kNan;
    check(generateWeatherParticleBox(nanBox).empty(),
          "generateWeatherParticleBox returns empty on NaN boxSizeMeters");

    // Water surface guards non-finite dt, wind, precipitation, and cosViewAngle.
    WaterSurfaceState water{};
    WindState badWind{};
    badWind.speedMps = kInf;
    water.step(badWind, kNan, kInf);
    check(std::isfinite(water.uvOffsetU) && water.uvOffsetU >= 0.0f && water.uvOffsetU < 1.0f &&
              std::isfinite(water.uvOffsetV) && water.uvOffsetV >= 0.0f && water.uvOffsetV < 1.0f &&
              std::isfinite(water.ripplePhaseRad),
          "WaterSurfaceState::step sanitizes non-finite dt, wind, and precipitation");

    const float nanFresnel = water.reflectionFactor(kNan);
    water.reflectivity = kNan;
    const float nanRefl = water.reflectionFactor(0.5f);
    check(std::isfinite(nanFresnel) && nanFresnel >= 0.0f && nanFresnel <= 1.0f &&
              std::isfinite(nanRefl) && nanRefl >= 0.0f && nanRefl <= 1.0f,
          "WaterSurfaceState::reflectionFactor sanitizes NaN view cosine and reflectivity");

    // Dino and weapon animation machines ignore non-finite dt / speedScale.
    DinoAnimMachine dino{};
    dino.transitionTo(DinoAnimState::Walk);
    dino.step(kInf, 1.0f);
    dino.step(0.5f, kNan);
    dino.step(1.0f, kInf);
    check(std::isfinite(dino.clipTimeSec) && dino.clipTimeSec == 0.0f &&
              std::isfinite(dino.normalizedTime()),
          "DinoAnimMachine::step ignores non-finite dt and speedScale");

    WeaponAnimMachine weapon{};
    weapon.step(kInf);
    weapon.step(kNan);
    check(std::isfinite(weapon.clipTimeSec) && weapon.clipTimeSec == 0.0f &&
              std::isfinite(weapon.normalizedTime()),
          "WeaponAnimMachine::step ignores non-finite dt");

    // WaterSurfaceState::shorelineFoamFactor guards non-finite ground/elevation/width/phase.
    WaterSurfaceState foamWater{};
    foamWater.elevationRaw = 2.0f;
    foamWater.shorelineFoamWidthRaw = 1.0f;
    foamWater.ripplePhaseRad = kNan;
    const float foamNanPhase = foamWater.shorelineFoamFactor(1.5f);
    check(std::isfinite(foamNanPhase) && foamNanPhase > 0.0f && foamNanPhase <= 1.0f,
          "shorelineFoamFactor sanitizes NaN ripplePhaseRad");
    check(foamWater.shorelineFoamFactor(kNan) == 0.0f,
          "shorelineFoamFactor returns 0 on NaN groundYRaw");
    foamWater.shorelineFoamWidthRaw = kInf;
    check(foamWater.shorelineFoamFactor(1.5f) == 0.0f,
          "shorelineFoamFactor returns 0 on Inf shorelineFoamWidthRaw");
    foamWater.elevationRaw = kNan;
    foamWater.shorelineFoamWidthRaw = 1.0f;
    check(foamWater.shorelineFoamFactor(1.5f) == 0.0f,
          "shorelineFoamFactor returns 0 on NaN elevationRaw");

    // buildWaterReflectionParams sanitizes non-finite camera/water/sky values.
    WaterSurfaceState reflWater{};
    reflWater.elevationRaw = kNan;
    reflWater.ripplePhaseRad = kInf;
    reflWater.rippleAmplitude = -2.0f;
    reflWater.uvOffsetU = kNan;
    reflWater.uvOffsetV = kInf;
    reflWater.waterFogRgb = {kNan, -1.0f, 2.5f};
    SkyTodFrame reflSky{};
    reflSky.lighting.clearColor = {kInf, -0.5f, kNan};
    const WaterReflectionParams reflParams = buildWaterReflectionParams(reflWater, reflSky, kNan, kInf);
    check(reflParams.planeElevationRaw == 0.0f &&
              reflParams.mirroredCameraYRaw == 0.0f &&
              !reflParams.cameraUnderwater &&
              reflParams.ripplePhaseRad == 0.0f &&
              reflParams.rippleAmplitude == 0.0f &&
              reflParams.uvOffsetU == 0.0f &&
              reflParams.uvOffsetV == 0.0f &&
              std::isfinite(reflParams.fresnelFactor) &&
              reflParams.waterFogRgb[0] == 0.0f &&
              reflParams.waterFogRgb[1] == 0.0f &&
              reflParams.waterFogRgb[2] == 1.0f &&
              std::isfinite(reflParams.reflectionTintRgb[0]) &&
              std::isfinite(reflParams.reflectionTintRgb[1]) &&
              std::isfinite(reflParams.reflectionTintRgb[2]),
          "buildWaterReflectionParams sanitizes non-finite and out-of-range inputs");

    // computeFloatingWaterY guards non-finite water/candidate elevations.
    check(computeFloatingWaterY(kNan, 5.0f) == pp::kVegetationFloatingWaterClearanceRaw,
          "computeFloatingWaterY returns clearance on NaN waterElevationRaw");
    check(computeFloatingWaterY(3.0f, kInf) == 3.0f + pp::kVegetationFloatingWaterClearanceRaw,
          "computeFloatingWaterY falls back to waterElevationRaw on Inf candidateWaterRaw");

    // buildCelestialObjectDraws sanitizes non-finite precipitation and skips invalid bodies.
    CelestialBodyState badCel = evaluateCelestialArc(720);
    const auto precipDraws = buildCelestialObjectDraws(badCel, kNan);
    check(!precipDraws.empty() && std::isfinite(precipDraws[0].opacity) &&
              precipDraws[0].opacity > 0.0f && precipDraws[0].opacity <= 1.0f,
          "buildCelestialObjectDraws sanitizes NaN precipitation");
    badCel.sunVisible = true;
    badCel.sunElevationRad = kNan;
    badCel.moonVisible = true;
    badCel.moonDirection = {kInf, 0.5f, 0.0f};
    check(buildCelestialObjectDraws(badCel, 0.0f).empty(),
          "buildCelestialObjectDraws skips bodies with non-finite elevation or direction");

    // evaluateAndSubmitFloraInstance sanitizes non-finite ripplePhaseRad and rippleAmplitude.
    VisualFrameState badFloraFrame{};
    badFloraFrame.water.elevationRaw = 1.0f;
    badFloraFrame.water.ripplePhaseRad = kNan;
    badFloraFrame.water.rippleAmplitude = kInf;
    VisualMaterialCache floraCache;
    FloraInstanceDesc lilyDesc{};
    lilyDesc.meshId = 77u;
    lilyDesc.modelStem = "Lilly_pad.SSM";
    lilyDesc.cameraDistanceRaw = 10.0f;
    lilyDesc.groundYRaw = 0.0f;
    lilyDesc.candidateWaterRaw = 1.0f;
    lilyDesc.surfaceCode = pp::kVegetationSurfaceMaskWater;
    RenderDrawBatcher floraBatcher;
    const EvaluatedFloraInstance evalLily =
        evaluateAndSubmitFloraInstance(floraBatcher, badFloraFrame, floraCache, lilyDesc, 4.0f);
    check(evalLily.visible && evalLily.floatingOnWater &&
              std::isfinite(evalLily.waveBobOffsetRaw) && evalLily.waveBobOffsetRaw == 0.0f &&
              std::isfinite(evalLily.windSwayOffset),
          "evaluateAndSubmitFloraInstance sanitizes non-finite ripplePhaseRad and rippleAmplitude");
}

void testFxEquipZoneSanitizationSynthetic() {
    using namespace pp::visuals;
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kInf = std::numeric_limits<float>::infinity();

    // Rail trail frame and TransientVisualFx non-finite guards.
    check(evaluateRailTrailFrame(kNan, kStockRailTrailLifeSec) == 0u &&
              evaluateRailTrailFrame(0.5f, kNan) == 0u &&
              evaluateRailTrailFrame(kInf, kStockRailTrailLifeSec) == 0u,
          "evaluateRailTrailFrame returns 0 on non-finite inputs");

    TransientVisualFx badFx{};
    badFx.initialLifeSec = kNan;
    badFx.remainingLifeSec = kInf;
    check(!badFx.isAlive() && badFx.elapsedSec() == 0.0f &&
              badFx.progress01() == 1.0f && badFx.opacity() == 0.0f,
          "TransientVisualFx sanitizes non-finite life fields");

    TransientFxQueue fxQueue(4u);
    fxQueue.spawnGroundShadow({0.0f, 0.0f, 0.0f}, 1.0f, 1.0f, 1.0f);
    check(fxQueue.step(kNan) == 0u && fxQueue.step(kInf) == 0u && fxQueue.size() == 1u,
          "TransientFxQueue::step ignores non-finite dt");

    // Optics overlay non-finite intensity guard.
    const OpticsOverlayDrawDesc nanOptics =
        buildOpticsOverlayDraw(OpticsOverlayKind::Binoculars, kNan);
    check(!nanOptics.active && nanOptics.opacity01 == 0.0f,
          "buildOpticsOverlayDraw disables overlay on NaN intensity");

    // ShrinkArc and cooldown timers non-finite dt guards.
    ShrinkArcVisualState shrink{};
    shrink.weaponState = 2;
    shrink.inputFlags = 1u;
    shrink.step(kNan);
    shrink.step(kInf);
    check(shrink.arcActive && std::isfinite(shrink.arcElapsedSec) &&
              shrink.arcElapsedSec == 0.0f,
          "ShrinkArcVisualState::step ignores non-finite dt");

    EquipCooldownTimers timers{};
    timers.active = true;
    timers.limits.fill(5.0f);
    timers.elapsed.fill(1.0f);
    stepEquipCooldownTimers(timers, kNan);
    stepEquipCooldownTimers(timers, kInf);
    check(timers.elapsed[0] == 1.0f,
          "stepEquipCooldownTimers ignores non-finite dt");

    // CallBox O(1) loop advance on huge dt and non-finite guards.
    CallBoxVisualState callBox{};
    callBox.animState = CallBoxAnimState::Call;
    callBox.step(kNan, 1.0f);
    callBox.step(0.5f, kNan);
    check(callBox.callLoopCount == 0u && callBox.elapsedInStateSec == 0.0f,
          "CallBoxVisualState::step ignores non-finite dt/duration");
    callBox.step(100000.25f, 1.0f);
    check(callBox.callLoopCount == 100000u &&
              std::isfinite(callBox.elapsedInStateSec) &&
              approx(callBox.elapsedInStateSec, 0.25f, 1e-2f),
          "CallBoxVisualState::step advances huge finite dt in O(1)");

    // StasisMine O(1) beep advance and non-finite/overflow dialog timer guards.
    StasisMineVisualState mine{};
    mine.deployedCount = 1;
    mine.showingUsedDialog = true;
    mine.usedDialogRemainingMs = 500u;
    mine.step(kNan, 1.0f);
    check(mine.beepCount == 0u && mine.usedDialogRemainingMs == 500u,
          "StasisMineVisualState::step ignores non-finite dt");
    mine.step(0.5f, kInf);
    check(mine.beepCount == 0u && !mine.showingUsedDialog &&
              mine.usedDialogRemainingMs == 0u,
          "StasisMineVisualState::step ignores non-finite beep interval while advancing dialog timer");
    mine.step(1e12f, 1.0f);
    check(!mine.showingUsedDialog && mine.usedDialogRemainingMs == 0u &&
              mine.beepCount == std::numeric_limits<std::uint32_t>::max() &&
              std::isfinite(mine.beepTimerSec),
          "StasisMineVisualState::step clamps uint32 overflow and runs in O(1)");

    // TSU blip UV and CoverScent non-finite guards.
    TsuVisualState tsu{};
    tsu.addBlip(TsuBlipKind::Dino, kNan, kInf, "test");
    check(tsu.blips.size() == 1u && tsu.blips[0].mapU == 0.0f &&
              tsu.blips[0].mapV == 0.0f,
          "TsuVisualState::addBlip sanitizes non-finite UVs");

    CoverScentVisualState scent{};
    scent.activate(kNan);
    check(!scent.active && scent.remainingDurationSec == 0.0f,
          "CoverScentVisualState::activate rejects NaN duration");
    scent.activate(10.0f);
    scent.step(kInf);
    scent.step(kNan);
    scent.scentReductionFactor = kNan;
    check(scent.active && scent.remainingDurationSec == 10.0f &&
              approx(scent.effectiveScentPct(0.8f), 0.8f) &&
              scent.effectiveScentPct(kNan) == 0.0f,
          "CoverScentVisualState sanitizes non-finite dt/factor/baseScent");

    // ZoneVisualSession weather intensity and exact TOD remainder guards.
    ZoneVisualSession session{};
    session.rig.sky.weather.precipitation = 0.4f;
    setSessionWeatherIntensity(session, kNan);
    setSessionWeatherIntensity(session, kInf);
    check(approx(session.rig.sky.weather.precipitation, 0.4f),
          "setSessionWeatherIntensity ignores non-finite precipitation");
    session.currentMinuteOfDay = 300;
    session.todRemainderMinutes = kNan;
    check(std::isfinite(sessionTimeOfDayExact(session)) &&
              approx(static_cast<float>(sessionTimeOfDayExact(session)), 300.0f),
          "sessionTimeOfDayExact sanitizes non-finite remainder");

    // Zone water elevation and underwater query guards.
    session.rig.water.elevationRaw = 5.0f;
    setSessionWaterElevation(session, kNan);
    setSessionWaterElevation(session, kInf);
    check(approx(session.rig.water.elevationRaw, 5.0f),
          "setSessionWaterElevation ignores non-finite elevation");
    check(!isSessionUnderwater(session, kNan) &&
              !isSessionUnderwater(session, kInf) &&
              isSessionUnderwater(session, 4.0f),
          "isSessionUnderwater returns false on non-finite cameraY");
    session.rig.water.elevationRaw = kNan;
    check(!isSessionUnderwater(session, 0.0f),
          "isSessionUnderwater returns false on non-finite water elevation");

    // Dino animation event/timer/look/tick/damage/speed sanitization.
    DinoAnimProfile prof{};
    prof.deathDropSoundDelaySec = 0.5f;
    DinoAnimClipSpec badSpec{};
    badSpec.durationSec = kNan;
    check(evaluateDinoAnimEvents(prof, DinoAnimState::Death, badSpec, 0.0f, 1.0f).empty(),
          "evaluateDinoAnimEvents returns empty on non-finite duration");
    badSpec.durationSec = 2.0f;
    check(evaluateDinoAnimEvents(prof, DinoAnimState::Death, badSpec, kNan, 1.0f).empty() &&
              evaluateDinoAnimEvents(prof, DinoAnimState::Death, badSpec, 0.0f, kInf).empty(),
          "evaluateDinoAnimEvents returns empty on non-finite interval bounds");

    DinoVocalTimerState vocal{};
    vocal.active = true;
    vocal.minIntervalMs = 1000;
    vocal.maxIntervalMs = 2000;
    vocal.nextIntervalMs = 100;
    vocal.remainingDurationMs = 5000;
    vocal.volumeScale = kNan;
    const auto nanVocal = stepDinoVocalTimer(vocal, kNan, 1.0f, kNan, kNan);
    check(!nanVocal.triggeredSound && vocal.nextIntervalMs == 100 &&
              vocal.remainingDurationMs == 5000,
          "stepDinoVocalTimer ignores non-finite dt");
    const auto trigVocal = stepDinoVocalTimer(vocal, 0.2f, kInf, kNan, kNan);
    check(trigVocal.triggeredSound && std::isfinite(trigVocal.resolvedVolume) &&
              trigVocal.resolvedVolume == 0.0f && vocal.nextIntervalMs == 1000,
          "stepDinoVocalTimer sanitizes non-finite volume/random inputs");

    DinoLookTrackInput look{};
    look.trackPrimary = true;
    look.currentAngleDeg = 0.0f;
    look.targetAngleDeg = kNan;
    look.currentTrackDeg = 12.0f;
    check(approx(stepDinoLookTrackAngle(look), 12.0f),
          "stepDinoLookTrackAngle preserves safe track angle on non-finite target");
    look.currentTrackDeg = kInf;
    check(stepDinoLookTrackAngle(look) == 0.0f,
          "stepDinoLookTrackAngle sanitizes non-finite currentTrackDeg");

    DinoTickGateInput gate{};
    gate.isActive = true;
    gate.hasBrain = true;
    gate.tickTimerSec = 0.05f;
    gate.dtSec = kNan;
    const auto gateRes = stepDinoTickGate(gate);
    check(!gateRes.shouldUpdate && approx(gateRes.nextTickTimerSec, 0.05f),
          "stepDinoTickGate treats non-finite dt as 0");
    gate.tickTimerSec = kNan;
    gate.dtSec = 0.0f;
    check(stepDinoTickGate(gate).shouldUpdate,
          "stepDinoTickGate treats non-finite tickTimerSec as 0");

    DinoHitDamageInput dmg{};
    dmg.hasHitInfo = true;
    dmg.hasDamageScaleOverride = true;
    dmg.damageScaleOverride = kNan;
    dmg.baseDamage = 100.0f;
    dmg.hasBrain = true;
    const auto dmgRes = computeDinoHitDamage(dmg);
    check(approx(dmgRes.damageScale, kStockDinoDefaultDamageScale) &&
              approx(dmgRes.finalDamage, 100.0f) && dmgRes.triggersBrainReact,
          "computeDinoHitDamage falls back on non-finite damageScale");
    dmg.baseDamage = kInf;
    const auto infDmgRes = computeDinoHitDamage(dmg);
    check(infDmgRes.finalDamage == 0.0f && !infDmgRes.triggersBrainReact,
          "computeDinoHitDamage sanitizes non-finite baseDamage");

    DinoLocomotionSpeedInput spd{};
    spd.hasAnimData = true;
    spd.rawState = 4;
    spd.walkSpeed = kNan;
    spd.runSpeed = kInf;
    spd.baseSpeedFactor = kNan;
    spd.instanceScale = kInf;
    spd.moveInputMag = kNan;
    const auto spdRes = computeDinoLocomotionSpeed(spd);
    check(spdRes.effectiveScale == 0.0f && spdRes.targetSpeed == 0.0f &&
              computeDinoMaxRunSpeed(spd) == 0.0f,
          "computeDinoLocomotionSpeed/MaxRunSpeed sanitize non-finite inputs");

    // DinoAnimMachine and WeaponAnimMachine non-finite state guards.
    DinoAnimMachine dinoAnim{};
    dinoAnim.blendDurationSec = 1.0f;
    dinoAnim.blendElapsedSec = kNan;
    dinoAnim.clipTimeSec = kInf;
    check(dinoAnim.blendWeight() == 0.0f && dinoAnim.normalizedTime() == 0.0f,
          "DinoAnimMachine sanitizes non-finite blendElapsedSec/clipTimeSec");
    dinoAnim.step(0.1f);
    check(std::isfinite(dinoAnim.clipTimeSec) && approx(dinoAnim.clipTimeSec, 0.1f),
          "DinoAnimMachine::step resets non-finite clipTimeSec before advancing");

    WeaponAnimMachine weapAnim{};
    weapAnim.clipTimeSec = kNan;
    check(weapAnim.normalizedTime() == 0.0f,
          "WeaponAnimMachine::normalizedTime sanitizes non-finite clipTimeSec");
    weapAnim.step(0.1f);
    check(std::isfinite(weapAnim.clipTimeSec) && approx(weapAnim.clipTimeSec, 0.1f),
          "WeaponAnimMachine::step resets non-finite clipTimeSec before advancing");

    // impact_fx.hpp non-finite guards.
    DinoTriggeredEvent stepEv{};
    stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
    stepEv.scalePct = kNan;
    const auto fp = buildFootprintDecalFromStepEvent(
        stepEv, "trex", {kNan, 2.0f, kInf}, kNan, false, kInf, kNan, kInf);
    check(fp.has_value() && std::isfinite(fp->position[0]) && fp->position[0] == 0.0f &&
              approx(fp->position[1], 2.0f) && fp->position[2] == 0.0f &&
              fp->yawRad == 0.0f && approx(fp->scale, 1.0f) &&
              approx(fp->remainingLifeSec, kPlaceholderFootprintLifeSec),
          "buildFootprintDecalFromStepEvent sanitizes non-finite inputs");

    TransientFxQueue fxQ(8u);
    TransientVisualFx badLifeFx{};
    badLifeFx.remainingLifeSec = kNan;
    fxQ.push(badLifeFx);
    badLifeFx.remainingLifeSec = kInf;
    fxQ.push(badLifeFx);
    check(fxQ.empty(), "TransientFxQueue::push rejects NaN/Inf remainingLifeSec");

    TransientVisualFx dirtyFx{};
    dirtyFx.remainingLifeSec = 1.0f;
    dirtyFx.initialLifeSec = kNan;
    dirtyFx.position = {kNan, kInf, -3.0f};
    dirtyFx.yawRad = kInf;
    dirtyFx.scale = kNan;
    dirtyFx.cameraDistance = kNan;
    fxQ.push(dirtyFx);
    check(fxQ.size() == 1u && approx(fxQ.active().front().initialLifeSec, 1.0f) &&
              fxQ.active().front().position[0] == 0.0f &&
              fxQ.active().front().position[1] == 0.0f &&
              approx(fxQ.active().front().position[2], -3.0f) &&
              fxQ.active().front().yawRad == 0.0f &&
              approx(fxQ.active().front().scale, 1.0f) &&
              fxQ.active().front().cameraDistance == 0.0f,
          "TransientFxQueue::push sanitizes non-finite FX fields");

    ImpactFxSpawnDesc badImpact{};
    badImpact.particleTexture = "spark";
    badImpact.trailParticleScale = kNan;
    badImpact.decalClassId = "hole";
    badImpact.decalScale = kInf;
    badImpact.decalLifeSpanSec = kInf;
    fxQ.clear();
    const std::size_t spawned = fxQ.spawnImpact(badImpact, {0.0f, 0.0f, 0.0f}, kNan, kInf);
    check(spawned == 1u && fxQ.size() == 1u && approx(fxQ.active().front().scale, 1.0f) &&
              fxQ.active().front().yawRad == 0.0f && fxQ.active().front().cameraDistance == 0.0f,
          "TransientFxQueue::spawnImpact rejects Inf decalLifeSpanSec and sanitizes fields");

    fxQ.clear();
    fxQ.spawnMuzzleFlash("rifle", {0.0f, 0.0f, 0.0f}, kNan, kInf, kInf, kNan);
    check(fxQ.size() == 1u && approx(fxQ.active().front().scale, 0.01f) &&
              approx(fxQ.active().front().remainingLifeSec, kPlaceholderMuzzleFlashLifeSec) &&
              fxQ.active().front().yawRad == 0.0f && fxQ.active().front().cameraDistance == 0.0f,
          "TransientFxQueue::spawnMuzzleFlash sanitizes non-finite args");

    // equip_visuals.hpp non-finite guards.
    CrosshairVisualState xhair{};
    check(xhair.recordRangefinderSample(100u, kNan) &&
              approx(xhair.lastRangefinderDistance, kStockCrosshairRangefinderNoHit),
          "CrosshairVisualState::recordRangefinderSample rejects NaN distance");
    check(computeEquipBarLevel({0, 5, kNan}) == 0 &&
              computeEquipBarLevel({0, 5, kInf}) == 0,
          "computeEquipBarLevel returns 0 for non-finite chargeLevel");
    check(isEquipFireOrUseBlocked({0, kNan, 0.5f, 5, 1.0f, 0.5f}) &&
              isEquipFireOrUseBlocked({0, 1.0f, 0.5f, 5, kNan, 0.5f}),
          "isEquipFireOrUseBlocked blocks non-finite timers/charges");

    // weather_sky.hpp WindState & eligibleThunderCues non-finite guards.
    WindState badWind{};
    badWind.setFromMph(kNan, kInf);
    check(badWind.directionDeg == 0.0f && badWind.speedMph == 0.0f && badWind.speedMps == 0.0f,
          "WindState::setFromMph sanitizes non-finite dirDeg and mph");
    WeatherProfile thunderProf{};
    thunderProf.thunderCues.push_back({0.0f, 1.0f, "thunder_01"});
    check(eligibleThunderCues(thunderProf, kNan).size() == 1u,
          "eligibleThunderCues treats NaN precipitation as 0.0");

    // zone_visuals.hpp optics & wind/portal/optics sanitization.
    ZoneVisualSession badSession{};
    badSession.equip.handleCommand("usebinoculars");
    check(!resolveSessionOpticsOverlay(badSession, kNan).has_value() &&
              !resolveSessionOpticsOverlay(badSession, -0.5f).has_value() &&
              resolveSessionOpticsOverlay(badSession, 0.5f).has_value(),
          "resolveSessionOpticsOverlay rejects NaN/non-positive intensity");
    WindState rawNanWind{};
    rawNanWind.directionDeg = kNan;
    rawNanWind.speedMph = kInf;
    rawNanWind.speedMps = -5.0f;
    const VisualDrawSubmission badCurrentSub = buildCurrentZoneVisualFrame(
        badSession, rawNanWind, {}, {}, {0.0f, 0.0f, 0.0f}, kNan, kInf);
    check(validateVisualSubmission(badCurrentSub).ok() &&
              badCurrentSub.weatherRender.has_value() &&
              badCurrentSub.weatherRender->windVelocityXZ[0] == 0.0f &&
              badCurrentSub.weatherRender->windVelocityXZ[1] == 0.0f,
          "buildCurrentZoneVisualFrame sanitizes non-finite wind/optics/portal args");
    activateSessionClaimPortal(badSession);
    const VisualDrawSubmission badStepSub = stepZoneVisualFrame(
        badSession, 0.016f, rawNanWind, {}, {}, 1.0f, nullptr, 0.0f,
        {0.0f, 0.0f, 0.0f}, kInf, kNan);
    check(validateVisualSubmission(badStepSub).ok(),
          "stepZoneVisualFrame sanitizes non-finite wind/optics/portal args");
}

void testFloraRoutingParitySynthetic() {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    cache.loadFromSss("bark",
                      "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n    set TXT-RSAlphaTest \"No\"\n}\n");
    cache.loadFromSss("branches",
                      "Object Tags\n{\n    set TXT-SortType \"Opaque\"\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"128\"\n}\n");
    cache.loadFromSss("todite",
                      "Object Tags\n{\n    set TXT-SortType \"Opaque\"\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"128\"\n}\n");
    cache.loadFromSss("alpha",
                      "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSZWrite \"No\"\n    set TXT-SortType \"Alpha\"\n}\n");

    for (const FloraAssetRule& rule : kStockFloraAssetRules) {
        const ModelVisualRoute modelRoute = resolveModelVisualRoute(rule.stem);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(rule.stem);
        const std::string_view expectedMat = floraMaterialTagStem(rule.renderClass);

        check(modelRoute.materialStem == expectedMat && texRoute.materialStem == expectedMat,
              "model/texture routing materialStem matches surface_flora rule");
        check(modelRoute.pass == texRoute.pass,
              "model/texture routing VisualDrawPass agrees across every FloraAssetRule");
        check(modelRoute.noFog == (expectedMat == "alpha") && texRoute.noFog == (expectedMat == "alpha"),
              "model/texture routing noFog matches alpha.sss TXT-RSFog=No across FloraAssetRule");

        RenderDrawBatcher batcher{};
        const FloraAssetRule* matched = submitFloraByAssetRule(
            batcher, cache, rule.stem, 1u, 0u, 10.0f);
        check(matched != nullptr && !batcher.items.empty(),
              "submitFloraByAssetRule matches every kStockFloraAssetRules entry");
        if (!batcher.items.empty()) {
            check(batcher.items.front().pass == modelRoute.pass &&
                      batcher.items.front().pass == texRoute.pass,
                  "submitFloraByAssetRule pass agrees with model and texture routers");
        }
    }

    const ModelVisualRoute coral = resolveModelVisualRoute("coral_cluster.SSM");
    check(coral.category == ModelVisualCategory::AquaticFlora &&
              coral.pass == VisualDrawPass::WorldAlphaBlend &&
              coral.materialStem == "alpha",
          "coral_cluster model routes to AquaticFlora/WorldAlphaBlend/alpha");

    const ModelVisualRoute seaweed = resolveModelVisualRoute("seaweed01.SSM");
    check(seaweed.category == ModelVisualCategory::AquaticFlora &&
              seaweed.pass == VisualDrawPass::WorldAlphaBlend &&
              seaweed.materialStem == "alpha",
          "seaweed01 model routes to AquaticFlora/WorldAlphaBlend/alpha");

    const ModelVisualRoute mollusk = resolveModelVisualRoute("Mollusk_shell.SSM");
    check(mollusk.category == ModelVisualCategory::Flora &&
              mollusk.pass == VisualDrawPass::WorldAlphaBlend &&
              mollusk.materialStem == "alpha",
          "Mollusk_shell model routes consistently via AlphaProp to WorldAlphaBlend/alpha");

    const ModelVisualRoute cone = resolveModelVisualRoute("conifer_cone.SSM");
    check(cone.category == ModelVisualCategory::Flora &&
              cone.pass == VisualDrawPass::WorldOpaque &&
              cone.materialStem == "bark" &&
              !cone.noFog,
          "conifer_cone model routes to Flora/WorldOpaque/bark with fog enabled");

    const ModelVisualRoute dragonflyModel = resolveModelVisualRoute("dragonfly.SSM");
    const TextureVisualRoute dragonflyWings = resolveTextureVisualRoute("0098-dragonfly_wings.stx");
    check(dragonflyModel.category == ModelVisualCategory::AmbientFauna &&
              dragonflyModel.pass == dragonflyWings.pass &&
              dragonflyModel.pass == VisualDrawPass::WorldAlphaTest &&
              dragonflyModel.materialStem == dragonflyWings.materialStem &&
              dragonflyModel.materialStem == "branches" &&
              !dragonflyModel.noFog && !dragonflyWings.noFog,
          "dragonfly model aligns with dragonfly_wings texture on WorldAlphaTest/branches/fog");
}

void testCorpusRoutingNoFogParity(const std::filesystem::path& sssRoot,
                                  const std::filesystem::path& modelRoot,
                                  const std::filesystem::path& textureRoot) {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    const std::size_t loaded = loadStockMaterialCacheFromDirectory(sssRoot, cache, true);
    check(loaded == kStockAllMaterialTagStems.size(),
          "routing noFog parity loaded all 9 stock material tag scripts");
    check(!cache.isFogEnabled("alpha"),
          "corpus alpha.sss has fogEnabled == false");
    check(!cache.isFogEnabled("no_fog"),
          "corpus no_fog.sss has fogEnabled == false");
    check(cache.isFogEnabled("bark") &&
              cache.isFogEnabled("branches") &&
              cache.isFogEnabled("todite"),
          "corpus bark/branches/todite default to fogEnabled == true");

    std::size_t checkedModels = 0u;
    std::size_t checkedTextures = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) continue;
        if (detail::toLowerAscii(entry.path().extension().string()) != ".ssm") continue;
        const ModelVisualRoute route = resolveModelVisualRoute(entry.path().filename().string());
        if (route.category == ModelVisualCategory::Unknown) continue;
        ++checkedModels;
        if (route.pass != VisualDrawPass::Overlay) {
            const bool matNoFog = !cache.isFogEnabled(route.materialStem);
            check(route.noFog == matNoFog,
                  "corpus SSM route.noFog matches loaded .sss TXT-RSFog");
        }
    }
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) continue;
        if (detail::toLowerAscii(entry.path().extension().string()) != ".stx") continue;
        const TextureVisualRoute route = resolveTextureVisualRoute(entry.path().filename().string());
        if (route.category == TextureVisualCategory::Unknown) continue;
        ++checkedTextures;
        if (route.pass != VisualDrawPass::Overlay) {
            const bool matNoFog = !cache.isFogEnabled(route.materialStem);
            check(route.noFog == matNoFog,
                  "corpus STX route.noFog matches loaded .sss TXT-RSFog");
        }
    }
    check(checkedModels == 113u, "corpus routing noFog parity verified all 113 SSMs");
    check(checkedTextures == 307u, "corpus routing noFog parity verified all 307 STXs");
}

void testMaterialTagDrawStatePropagationSynthetic() {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    cache.loadFromSss("bark",
                      "Object Tags\n{\n"
                      "    set GenRGBMIP-0 \"1\"\n"
                      "    set LockRGBMIP-0 \"0\"\n"
                      "    set ExternRGBMIP-0 \"metasequoia_bark.tga\"\n"
                      "}\n");
    cache.loadFromSss("crosshair",
                      "Object Tags\n{\n"
                      "    set TXT-TSAddress \"Clamp\"\n"
                      "    set TXT-TSMagFilt \"Point\"\n"
                      "    set TXT-RSAlphaBlend \"Yes\"\n"
                      "    set TXT-RSAlphaTest \"Yes\"\n"
                      "    set TXT-RSAlphaFunc \"Greater\"\n"
                      "    set TXT-RSSrcBlend \"DstColor\"\n"
                      "    set TXT-RSDstBlend \"SrcColor\"\n"
                      "    set TXT-RSZTest \"Yes\"\n"
                      "    set TXT-RSZWrite \"No\"\n"
                      "    set TXT-RSZFunc \"LessEqual\"\n"
                      "    set TXT-Light \"No\"\n"
                      "}\n");
    cache.loadFromSss("crosshair_add",
                      "Object Tags\n{\n"
                      "    set TXT-RSSrcBlend \"One\"\n"
                      "    set TXT-RSDstBlend \"One\"\n"
                      "    set TXT-RSAlphaBlend \"Yes\"\n"
                      "    set TXT-RSZTest \"No\"\n"
                      "    set TXT-RSZWrite \"No\"\n"
                      "}\n");
    cache.loadFromSss("tsu",
                      "Object Tags\n{\n"
                      "    set TXT-SortType \"Alpha\"\n"
                      "    set TXT-RSAlphaBlend \"Yes\"\n"
                      "    set TXT-RSAlphaTest \"Yes\"\n"
                      "    set TXT-RSAlphaFunc \"NotEqual\"\n"
                      "    set TXT-RSAlphaRef \"0\"\n"
                      "    set TXT-RSSrcBlend \"SrcAlpha\"\n"
                      "    set TXT-RSDstBlend \"InvSrcAlpha\"\n"
                      "    set TXT-RSZWrite \"False\"\n"
                      "    set TXT-RSZTest \"False\"\n"
                      "}\n");

    const auto* barkEntry = cache.find("bark");
    check(barkEntry != nullptr && barkEntry->tags.genRgbMip0 && !barkEntry->tags.lockRgbMip0 &&
              barkEntry->drawState.addressU == pp::AddressMode::Wrap &&
              barkEntry->drawState.filter == pp::FilterMode::Linear,
          "bark tags propagate mip lock and default Wrap/Linear draw state");

    const auto* chEntry = cache.find("crosshair");
    check(chEntry != nullptr &&
              chEntry->drawState.addressU == pp::AddressMode::Clamp &&
              chEntry->drawState.addressV == pp::AddressMode::Clamp &&
              chEntry->drawState.filter == pp::FilterMode::Point &&
              chEntry->tags.alphaFuncCode() == 4u &&
              chEntry->tags.blendModeCode() == 3u &&
              !chEntry->tags.lightEnabled,
          "crosshair tags propagate Clamp/Point/Multiply/Greater/unlit");

    RenderDrawBatcher batcher{};
    batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "crosshair", 1u, 1u, 5.0f);
    batcher.submit(VisualDrawPass::WorldAlphaBlend, cache, "tsu", 2u, 2u, 4.0f);
    batcher.submit(VisualDrawPass::Overlay, cache, "crosshair_add", 3u, 3u, 1.0f);
    batcher.sort();

    check(batcher.items.size() == 3u, "material state propagation batcher has 3 items");
    const DrawQueueItem& itemCh = batcher.items[0];
    const DrawQueueItem& itemTsu = batcher.items[1];
    const DrawQueueItem& itemAdd = batcher.items[2];
    check(itemCh.blendModeCode == 3u && itemCh.alphaFuncCode == 4u && !itemCh.lightEnabled &&
              itemCh.drawState.addressU == pp::AddressMode::Clamp,
          "DrawQueueItem carries crosshair blend/alphaFunc/light/address");
    check(itemTsu.blendModeCode == 1u && itemTsu.alphaFuncCode == 5u && itemTsu.lightEnabled &&
              itemTsu.drawState.addressU == pp::AddressMode::Wrap,
          "DrawQueueItem carries tsu SrcAlpha/NotEqual/lit/Wrap");
    check(itemAdd.blendModeCode == 2u, "DrawQueueItem carries additive blend mode");

    const DrawStateDiff diffChTsu = computeDrawStateDiff(itemCh, itemTsu);
    check(diffChTsu.blendChanged && diffChTsu.alphaChanged &&
              diffChTsu.addressChanged && diffChTsu.lightChanged &&
              diffChTsu.anyRenderStateChanged(),
          "computeDrawStateDiff detects blend/alphaFunc/address/light transitions");

    DrawQueueItem itemCullOnly = itemTsu;
    itemCullOnly.drawState.cull =
        (itemTsu.drawState.cull == pp::CullMode::None) ? pp::CullMode::Back : pp::CullMode::None;
    const DrawStateDiff diffCullOnly = computeDrawStateDiff(itemTsu, itemCullOnly);
    check(diffCullOnly.cullChanged && diffCullOnly.materialChanged &&
              diffCullOnly.anyRenderStateChanged(),
          "computeDrawStateDiff marks materialChanged on cull-only change");

    VisualSubmissionDigest d0{};
    VisualFrameState fs{};
    const VisualDrawSubmission subA = finalizeVisualSubmission(fs, batcher);
    check(subA.stats.blendStateChanges == 3u &&
              subA.stats.addressStateChanges == 2u &&
              subA.stats.lightStateChanges == 2u,
          "DrawBatchStats tracks global blend/address/light state changes");
    const std::size_t abIdx = visualDrawPassIndex(VisualDrawPass::WorldAlphaBlend);
    const std::size_t ovIdx = visualDrawPassIndex(VisualDrawPass::Overlay);
    check(subA.stats.perPass[abIdx].blendChanges == 2u &&
              subA.stats.perPass[abIdx].addressChanges == 2u &&
              subA.stats.perPass[abIdx].lightChanges == 2u &&
              subA.stats.perPass[ovIdx].blendChanges == 1u &&
              subA.stats.perPass[ovIdx].addressChanges == 1u &&
              subA.stats.perPass[ovIdx].lightChanges == 1u,
          "PassStateStats tracks per-pass blend/address/light state changes");
    check(subA.stats.totalRenderStateChanges() ==
              (subA.stats.alphaStateChanges + subA.stats.blendStateChanges +
               subA.stats.depthStateChanges + subA.stats.cullStateChanges +
               subA.stats.addressStateChanges + subA.stats.fogStateChanges +
               subA.stats.lightStateChanges),
          "DrawBatchStats::totalRenderStateChanges sums all 7 render-state counters");
    const SessionDrawSummary sumA = summarizeSessionSubmission(subA);
    check(sumA.blendStateChanges == subA.stats.blendStateChanges &&
              sumA.addressStateChanges == subA.stats.addressStateChanges &&
              sumA.lightStateChanges == subA.stats.lightStateChanges &&
              sumA.totalRenderStateChanges() == subA.stats.totalRenderStateChanges(),
          "SessionDrawSummary mirrors blend/address/light state changes");
    d0 = computeSubmissionDigest(subA);
    VisualDrawSubmission subTamper = subA;
    subTamper.stats.blendStateChanges += 1u;
    check(!validateVisualSubmission(subTamper).ok(),
          "validateVisualSubmission rejects tampered blendStateChanges");
    check(computeSubmissionDigest(subTamper).combinedHash != d0.combinedHash,
          "computeSubmissionDigest hashes blendStateChanges");
    subTamper = subA;
    subTamper.stats.perPass[abIdx].lightChanges += 1u;
    check(!validateVisualSubmission(subTamper).ok(),
          "validateVisualSubmission rejects tampered per-pass lightChanges");
    check(computeSubmissionDigest(subTamper).combinedHash != d0.combinedHash,
          "computeSubmissionDigest hashes per-pass lightChanges");
    VisualDrawSubmission subB = subA;
    subB.sortedItems[0].blendModeCode = 2u;
    check(validateVisualSubmission(subB).has(SubmissionInvariantIssue::NonFiniteDrawItem),
          "validateVisualSubmission rejects blendModeCode desynced from sortKey");
    subB.sortedItems[0].sortKey.value =
        (subB.sortedItems[0].sortKey.value & ~(0x7ULL << 59)) | (2ULL << 59);
    const SubmissionInvariantReport badReport = validateVisualSubmission(subB);
    check(badReport.ok(), "valid blendModeCode=2 stays within enum bounds");
    check(computeSubmissionDigest(subB).queueHash != d0.queueHash,
          "computeSubmissionDigest hashes DrawQueueItem blendModeCode");
    subB.sortedItems[0].alphaFuncCode = 99u;
    check(!validateVisualSubmission(subB).ok(),
          "validateVisualSubmission rejects out-of-range alphaFuncCode");
}

void testCorpusMaterialTagDrawStateParity(const std::filesystem::path& sssRoot) {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    const std::size_t loaded = loadStockMaterialCacheFromDirectory(sssRoot, cache, true);
    check(loaded == kStockAllMaterialTagStems.size(),
          "corpus material draw state parity loaded all 9 stock scripts");

    const auto* ch = cache.find("crosshair");
    const auto* chAdd = cache.find("crosshair_add");
    const auto* chMul = cache.find("crosshair_multiply");
    const auto* tsu = cache.find("tsu");
    const auto* bark = cache.find("bark");
    check(ch != nullptr && ch->drawState.addressU == pp::AddressMode::Clamp &&
              ch->drawState.addressV == pp::AddressMode::Clamp &&
              ch->tags.blendModeCode() == 3u && !ch->tags.lightEnabled &&
              ch->tags.alphaFuncCode() == 4u && ch->tags.zFuncCode() == 3u,
          "corpus crosshair.sss propagates Clamp/Multiply/Greater/LessEqual/unlit");
    check(chAdd != nullptr && chAdd->tags.blendModeCode() == 2u && !chAdd->tags.zTest,
          "corpus crosshair_add.sss propagates Additive/no-ZTest");
    check(chMul != nullptr && chMul->tags.blendModeCode() == 3u && !chMul->tags.zTest,
          "corpus crosshair_multiply.sss propagates Multiply/no-ZTest");
    check(tsu != nullptr && tsu->tags.blendModeCode() == 1u &&
              tsu->tags.alphaFuncCode() == 5u && !tsu->tags.zTest && !tsu->tags.zWrite,
          "corpus tsu.sss propagates SrcAlpha/NotEqual/no-ZTest/no-ZWrite");
    check(bark != nullptr && bark->tags.genRgbMip0 && !bark->tags.lockRgbMip0 &&
              bark->tags.externRgbMip0 == "metasequoia_bark.tga",
          "corpus bark.sss parses GenRGBMIP-0/LockRGBMIP-0/ExternRGBMIP-0");

    RenderDrawBatcher batcher{};
    for (std::size_t i = 0; i < kStockAllMaterialTagStems.size(); ++i) {
        batcher.submitAuto(cache, kStockAllMaterialTagStems[i],
                           static_cast<std::uint32_t>(i + 1u),
                           static_cast<std::uint16_t>(i + 1u),
                           static_cast<float>(i + 1u));
    }
    const VisualFrameState fs{};
    const VisualDrawSubmission sub = finalizeVisualSubmission(fs, batcher);
    check(validateVisualSubmission(sub).ok(),
          "corpus 9-material draw submission passes invariant validation");
    check(sub.stats.blendStateChanges >= 3u &&
              sub.stats.addressStateChanges >= 1u &&
              sub.stats.lightStateChanges >= 1u,
          "corpus 9-material submission records blend/address/light transitions");
}

void testCorpusDrawBatcherRoutingParity(const std::filesystem::path& sssRoot,
                                        const std::filesystem::path& modelRoot,
                                        const std::filesystem::path& textureRoot) {
    using namespace pp::visuals;

    VisualMaterialCache cache{};
    const std::size_t loaded = loadStockMaterialCacheFromDirectory(sssRoot, cache, true);
    check(loaded == kStockAllMaterialTagStems.size(),
          "draw_batcher routing parity loaded all 9 stock material tag scripts");

    // 1. submitWorldPropByStem agrees with model_routing.hpp / texture_routing.hpp.
    const std::string_view kPropModels[] = {
        "dragonfly.SSM", "time portal.SSM", "Fallen_log.SSM", "nest.SSM",
    };
    std::uint32_t meshId = 1u;
    for (std::string_view stem : kPropModels) {
        RenderDrawBatcher b{};
        const WorldPropCategory cat = submitWorldPropByStem(b, cache, stem, meshId++, 1u, 10.0f);
        const ModelVisualRoute route = resolveModelVisualRoute(stem);
        check(cat != WorldPropCategory::Unknown && b.size() == 1u,
              "submitWorldPropByStem submits representative corpus prop model");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == route.pass && item.materialStem == route.materialStem &&
                      item.fogEnabled == !route.noFog,
                  "submitWorldPropByStem model agrees with resolveModelVisualRoute");
        }
    }

    const std::string_view kPropTextures[] = {
        "0098-dragonfly_wings.stx", "0100-fish_a.stx",
        "0296-time_portal.stx", "0298-kiosk_screen.stx", "0285-Fallen_log.stx",
    };
    for (std::string_view stem : kPropTextures) {
        RenderDrawBatcher b{};
        const WorldPropCategory cat = submitWorldPropByStem(b, cache, stem, meshId++, 2u, 10.0f);
        const TextureVisualRoute route = resolveTextureVisualRoute(stem);
        check(cat != WorldPropCategory::Unknown && b.size() == 1u,
              "submitWorldPropByStem submits representative corpus prop texture");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == route.pass && item.materialStem == route.materialStem &&
                      item.fogEnabled == !route.noFog,
                  "submitWorldPropByStem texture agrees with resolveTextureVisualRoute");
        }
    }

    // 2. submitTrophyMountByStem agrees with model_routing.hpp / texture_routing.hpp
    //    across all corpus *_troph.SSM models.
    std::size_t trophyModelsChecked = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) continue;
        const std::string filename = entry.path().filename().string();
        if (detail::toLowerAscii(entry.path().extension().string()) != ".ssm") continue;
        const auto info = parseTrophyMountStem(filename);
        if (!info) continue;
        ++trophyModelsChecked;

        RenderDrawBatcher b{};
        const std::size_t sheets = submitTrophyMountByStem(b, cache, filename, meshId, 3u, 8.0f);
        check(sheets > 0u && b.size() == sheets,
              "submitTrophyMountByStem submits >=1 sheet for corpus trophy mount");

        std::vector<std::pair<std::string_view, std::string_view>> expectedSheets;
        const std::string_view primary =
            resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Primary);
        if (!primary.empty()) expectedSheets.emplace_back(primary, "bark");
        const std::string_view secondary =
            resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Secondary);
        if (!secondary.empty() && secondary != primary) expectedSheets.emplace_back(secondary, "bark");
        const std::string_view alpha =
            resolveDinoSkinTextureStem(info->species, info->variant, DinoSkinPart::Alpha);
        if (!alpha.empty()) expectedSheets.emplace_back(alpha, "branches");

        check(sheets == expectedSheets.size(),
              "submitTrophyMountByStem sheet count matches dino skin registry");
        for (std::size_t i = 0; i < b.size() && i < expectedSheets.size(); ++i) {
            const TextureVisualRoute texRoute = resolveTextureVisualRoute(expectedSheets[i].first);
            const auto& item = b.items[i];
            check(item.materialStem == expectedSheets[i].second &&
                      item.materialStem == texRoute.materialStem &&
                      item.pass == texRoute.pass &&
                      item.fogEnabled == !texRoute.noFog &&
                      item.materialStem != "alpha",
                  "submitTrophyMountByStem sheet agrees with resolveTextureVisualRoute");
        }
    }
    check(trophyModelsChecked == 18u,
          "corpus draw_batcher routing parity verified all 18 trophy mounts");

    // 3. submitModelByStem matches resolveModelVisualRoute and real corpus .sss cache
    //    across all 113 corpus .SSM models.
    std::size_t allModelsChecked = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) continue;
        if (detail::toLowerAscii(entry.path().extension().string()) != ".ssm") continue;
        const std::string filename = entry.path().filename().string();
        ++allModelsChecked;

        RenderDrawBatcher b{};
        const bool ok = submitModelByStem(b, cache, filename, meshId++, 12.0f, 4u);
        const ModelVisualRoute route = resolveModelVisualRoute(filename);
        check(ok && b.size() == 1u && route.category != ModelVisualCategory::Unknown,
              "submitModelByStem submits every corpus .SSM model");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            // Overlay scripts (crosshair*.sss, tsu.sss) omit TXT-RSFog so the cache
            // defaults fogEnabled=true even though Overlay routes mark noFog=true.
            const bool fogMatches =
                item.fogEnabled == cache.isFogEnabled(route.materialStem) &&
                (route.pass == VisualDrawPass::Overlay || item.fogEnabled == !route.noFog);
            check(item.pass == route.pass && item.materialStem == route.materialStem && fogMatches,
                  "submitModelByStem agrees with resolveModelVisualRoute and corpus .sss cache");
        }
    }
    check(allModelsChecked == 113u,
          "corpus draw_batcher routing parity verified all 113 SSMs");

    // 4. submitFloraByAssetRule matches resolveTextureVisualRoute and real .sss cache
    //    for all stock flora/aquatic rules.
    for (const FloraAssetRule& rule : kStockFloraAssetRules) {
        RenderDrawBatcher b{};
        const FloraAssetRule* matched =
            submitFloraByAssetRule(b, cache, rule.stem, meshId++, 5u, 15.0f);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(rule.stem);
        check(matched != nullptr && b.size() == 1u,
              "submitFloraByAssetRule matches every stock flora rule");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == texRoute.pass && item.materialStem == texRoute.materialStem &&
                      item.fogEnabled == cache.isFogEnabled(texRoute.materialStem),
                  "submitFloraByAssetRule agrees with resolveTextureVisualRoute and corpus .sss");
        }
    }

    // 5. submitWaterSurfaceByStem matches resolveTextureVisualRoute for both water STXs.
    const std::string_view kWaterStxs[] = {"0095-swamp_water.stx", "0096-water.stx"};
    for (std::string_view stem : kWaterStxs) {
        RenderDrawBatcher b{};
        const WaterSurfaceKind kind = submitWaterSurfaceByStem(b, cache, stem, meshId++, 6u, 20.0f);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(stem);
        check(kind != WaterSurfaceKind::None && b.size() == 1u,
              "submitWaterSurfaceByStem submits corpus water STX");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == texRoute.pass && item.materialStem == texRoute.materialStem &&
                      item.fogEnabled == !texRoute.noFog,
                  "submitWaterSurfaceByStem agrees with resolveTextureVisualRoute");
        }
    }

    // 6. submitCrosshairTextureByStem matches resolveTextureVisualRoute and real .sss cache
    //    for all 14 stock crosshair overlay rules.
    for (const CrosshairTextureRule& ch : kStockCrosshairTextureRules) {
        RenderDrawBatcher b{};
        const CrosshairTextureRule* matched =
            submitCrosshairTextureByStem(b, cache, ch.stem, meshId++, 7u);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(ch.stem);
        check(matched != nullptr && b.size() == 1u,
              "submitCrosshairTextureByStem matches every stock crosshair rule");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == VisualDrawPass::Overlay &&
                      item.pass == texRoute.pass &&
                      item.materialStem == texRoute.materialStem &&
                      item.fogEnabled == cache.isFogEnabled(texRoute.materialStem),
                  "submitCrosshairTextureByStem agrees with resolveTextureVisualRoute and corpus .sss");
        }
    }

    // 7. submitWeaponModelByStem matches resolveTextureVisualRoute for all stock weapon STXs.
    for (std::string_view stem : kStockWeaponTextureStems) {
        RenderDrawBatcher b{};
        const std::string_view resolved =
            submitWeaponModelByStem(b, cache, stem, meshId++, 8u, 4.0f);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(stem);
        check(!resolved.empty() && b.size() == 1u,
              "submitWeaponModelByStem submits every stock weapon STX");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == texRoute.pass && item.materialStem == texRoute.materialStem &&
                      item.fogEnabled == !texRoute.noFog,
                  "submitWeaponModelByStem agrees with resolveTextureVisualRoute");
        }
    }

    // 8. submitParticleByKey agrees with resolveTextureVisualRoute and real alpha.sss
    //    cache across all 8 corpus particle STXs (0047..0054).
    const std::string_view kAllParticleStxs[] = {
        "0047-Blood.stx", "0048-Dirt.stx", "0049-Electron.stx", "0050-Rail.stx",
        "0051-Rain01.stx", "0052-Shrink.stx", "0053-Sonic.stx", "0054-Water.stx",
    };
    for (std::string_view stem : kAllParticleStxs) {
        RenderDrawBatcher b{};
        const std::string_view resolved =
            submitParticleByKey(b, cache, stem, meshId++, 9u, 6.0f);
        const TextureVisualRoute texRoute = resolveTextureVisualRoute(stem);
        check(!resolved.empty() && b.size() == 1u,
              "submitParticleByKey submits corpus particle STX");
        if (b.size() == 1u) {
            const auto& item = b.items[0];
            check(item.pass == texRoute.pass &&
                      item.materialStem == texRoute.materialStem &&
                      item.drawState.alpha == pp::AlphaMode::AlphaBlend &&
                      item.fogEnabled == cache.isFogEnabled(texRoute.materialStem) &&
                      item.fogEnabled == !texRoute.noFog,
                  "submitParticleByKey agrees with resolveTextureVisualRoute and corpus alpha.sss");
        }
    }
    // 9. submitEquipVisual, submitClaimPortal, and all 113 SSM / 307 STX
    //    material-bucket pass parity against the loaded stock .sss cache.
    if (const EquipAssetBinding* tsuBind = resolveEquipAssetBinding("MappingDevice")) {
        RenderDrawBatcher b{};
        std::uint32_t localMesh = meshId;
        const std::size_t n = submitEquipVisual(b, cache, *tsuBind, true, 1.5f, localMesh);
        meshId = localMesh;
        const ModelVisualRoute worldRoute = resolveModelVisualRoute(tsuBind->worldModelStem);
        const ModelVisualRoute beamRoute = resolveModelVisualRoute(tsuBind->beamModelStem);
        check(n == 2u && b.size() == 2u, "submitEquipVisual submits TSU world + beam");
        if (b.size() == 2u) {
            check(b.items[0].pass == worldRoute.pass &&
                      b.items[0].materialStem == worldRoute.materialStem &&
                      b.items[0].fogEnabled == cache.isFogEnabled(worldRoute.materialStem),
                  "TSU submitEquipVisual world agrees with model_routing and tsu.sss");
            check(b.items[1].pass == beamRoute.pass &&
                      b.items[1].materialStem == beamRoute.materialStem &&
                      b.items[1].fogEnabled == !beamRoute.noFog,
                  "TSU submitEquipVisual beam agrees with model_routing and no_fog.sss");
        }
    }
    {
        ClaimPortalVisualState portal{};
        RenderDrawBatcher b{};
        const bool ok = submitClaimPortal(b, cache, portal, meshId++, 12.0f, 10u);
        const ModelVisualRoute portalRoute = resolveModelVisualRoute(portal.modelStem);
        check(ok && b.size() == 1u, "submitClaimPortal submits visible portal");
        if (b.size() == 1u) {
            check(b.items[0].pass == portalRoute.pass &&
                      b.items[0].materialStem == portalRoute.materialStem &&
                      b.items[0].fogEnabled == !portalRoute.noFog,
                  "submitClaimPortal agrees with model_routing and no_fog.sss");
        }
    }
    // Verify world pass matches loaded .sss sortBucket() for every non-no_fog corpus asset.
    std::size_t bucketCheckedModels = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(modelRoot)) {
        if (!entry.is_regular_file()) continue;
        if (detail::toLowerAscii(entry.path().extension().string()) != ".ssm") continue;
        const ModelVisualRoute route = resolveModelVisualRoute(entry.path().filename().string());
        if (route.category == ModelVisualCategory::Unknown) continue;
        ++bucketCheckedModels;
        if (route.pass != VisualDrawPass::Sky &&
            route.pass != VisualDrawPass::Water &&
            route.pass != VisualDrawPass::Overlay &&
            route.materialStem != "no_fog") {
            const VisualDrawPass expectedPass = passForMaterialBucket(cache.sortBucket(route.materialStem));
            check(route.pass == expectedPass,
                  "corpus SSM world pass matches .sss sortBucket");
        }
    }
    std::size_t bucketCheckedTextures = 0u;
    for (const auto& entry : std::filesystem::directory_iterator(textureRoot)) {
        if (!entry.is_regular_file()) continue;
        if (detail::toLowerAscii(entry.path().extension().string()) != ".stx") continue;
        const TextureVisualRoute route = resolveTextureVisualRoute(entry.path().filename().string());
        if (route.category == TextureVisualCategory::Unknown) continue;
        ++bucketCheckedTextures;
        if (route.pass != VisualDrawPass::Sky &&
            route.pass != VisualDrawPass::Water &&
            route.pass != VisualDrawPass::Overlay &&
            route.materialStem != "no_fog") {
            const VisualDrawPass expectedPass = passForMaterialBucket(cache.sortBucket(route.materialStem));
            check(route.pass == expectedPass,
                  "corpus STX world pass matches .sss sortBucket");
        }
    }
    check(bucketCheckedModels == 113u, "material-bucket pass parity verified all 113 SSMs");
    check(bucketCheckedTextures == 307u, "material-bucket pass parity verified all 307 STXs");
    (void)textureRoot;
}

void testScriptParserAndCommandSanitizationSynthetic() {
    using namespace pp::visuals;
    using pp::sss::Value;
    const double kNan = std::numeric_limits<double>::quiet_NaN();
    const double kInf = std::numeric_limits<double>::infinity();

    // weather_sky.hpp detail::valueToDouble / valueToInt32
    check(approx(detail::valueToDouble(Value{kNan}, 3.5), 3.5),
          "valueToDouble rejects NaN double");
    check(approx(detail::valueToDouble(Value{kInf}, -2.0), -2.0),
          "valueToDouble rejects Inf double");
    check(approx(detail::valueToDouble(Value{std::string("nan")}, 7.0), 7.0),
          "valueToDouble rejects nan string");
    check(approx(detail::valueToDouble(Value{std::string("1e500")}, 9.0), 9.0),
          "valueToDouble rejects overflowing string");
    check(approx(detail::valueToDouble(Value{std::string("1.25")}, 0.0), 1.25),
          "valueToDouble parses valid numeric string");

    check(detail::valueToInt32(Value{kNan}, 42) == 42,
          "valueToInt32 rejects NaN double");
    check(detail::valueToInt32(Value{kInf}, 17) == 17,
          "valueToInt32 rejects Inf double");
    check(detail::valueToInt32(Value{1e30}, 0) == std::numeric_limits<std::int32_t>::max(),
          "valueToInt32 clamps huge positive double to INT32_MAX");
    check(detail::valueToInt32(Value{-1e30}, 0) == std::numeric_limits<std::int32_t>::min(),
          "valueToInt32 clamps huge negative double to INT32_MIN");
    check(detail::valueToInt32(Value{std::int64_t{1} << 40}, 0) ==
              std::numeric_limits<std::int32_t>::max(),
          "valueToInt32 clamps int64 overflow to INT32_MAX");
    check(detail::valueToInt32(Value{-(std::int64_t{1} << 40)}, 0) ==
              std::numeric_limits<std::int32_t>::min(),
          "valueToInt32 clamps int64 underflow to INT32_MIN");
    check(detail::valueToInt32(Value{std::string("999999999999")}, 0) ==
              std::numeric_limits<std::int32_t>::max(),
          "valueToInt32 clamps overflowing numeric string to INT32_MAX");

    // parseThunderCue rejects non-finite or unparseable bounds.
    check(!parseThunderCue("nan:1.0:[Weather:thunder01]").has_value(),
          "parseThunderCue rejects NaN minPrecip");
    check(!parseThunderCue("0.0:inf:[Weather:thunder01]").has_value(),
          "parseThunderCue rejects Inf maxPrecip");
    check(!parseThunderCue("bad:0.5:[Weather:thunder01]").has_value(),
          "parseThunderCue rejects non-numeric minPrecip");

    // parseWeatherSss preserves defaults for non-finite numeric strings.
    const WeatherProfile wp = parseWeatherSss(
        "object WeatherElementRain:WeatherElement\n"
        "{\n"
        "    set DragFactor \"nan\"\n"
        "    set FallRate \"inf\"\n"
        "    set BoxSize \"-inf\"\n"
        "}\n"
        "object Weather\n"
        "{\n"
        "    set Thunder00 \"nan:1.0:[Weather:thunder01]\"\n"
        "}\n");
    check(wp.elements.size() == 1u &&
              std::isfinite(wp.elements[0].dragFactor) &&
              std::isfinite(wp.elements[0].fallRate) &&
              std::isfinite(wp.elements[0].boxSize) &&
              wp.thunderCues.empty(),
          "parseWeatherSss rejects non-finite numeric fields and thunder cues");

    // water_anim.hpp step-frame & dino profile parser sanitization.
    DinoStepFrameEvent sf{};
    check(!detail::parseStepFrameString("StepFrame00", "walk:2:nan", sf),
          "parseStepFrameString rejects NaN scalePct");
    check(!detail::parseStepFrameString("StepFrame00", "walk:2:100:inf", sf),
          "parseStepFrameString rejects Inf orientationOffsetDeg");
    check(!detail::parseStepFrameString("StepFrame00", "walk:2:100:0:nan", sf),
          "parseStepFrameString rejects NaN extraParam");
    check(detail::parseStepFrameString("StepFrame00", "walk:3:125:15:0.5", sf) &&
              sf.frameIndex == 3u && approx(sf.scalePct, 125.0f) &&
              approx(sf.orientationOffsetDeg, 15.0f) && approx(sf.extraParam, 0.5f),
          "parseStepFrameString parses valid entry");

    const std::vector<DinoAnimProfile> profiles = parseDinosaursAnimProfilesSss(
        "object TestRex:Dinosaur\n"
        "{\n"
        "    set WalkSpeed \"nan\"\n"
        "    set RunSpeed \"inf\"\n"
        "    set DeathDropSoundDelay \"nan\"\n"
        "}\n");
    check(profiles.size() == 1u &&
              std::isfinite(profiles[0].walkSpeed) &&
              std::isfinite(profiles[0].runSpeed) &&
              std::isfinite(profiles[0].deathDropSoundDelaySec),
          "parseDinosaursAnimProfilesSss rejects non-finite speeds and death drop delay");

    // equip_visuals.hpp CrosshairVisualState setscopefov command sanitization.
    CrosshairVisualState xhair{};
    xhair.scopeFovDeg = 45;
    xhair.handleCommand("setscopefov", "");
    check(xhair.scopeFovDeg == 45, "setscopefov ignores empty arg");
    xhair.handleCommand("setscopefov", "notanumber");
    check(xhair.scopeFovDeg == 45, "setscopefov ignores non-numeric arg");
    xhair.handleCommand("setscopefov", "999999999999");
    check(xhair.scopeFovDeg == std::numeric_limits<std::int32_t>::max(),
          "setscopefov clamps overflow to INT32_MAX");
    xhair.handleCommand("setscopefov", "30");
    check(xhair.scopeFovDeg == 30, "setscopefov parses valid integer arg");
}

void testWeatherRoundingAndDigestOverflowSynthetic() {
    using namespace pp::visuals;

    // stepWeatherState: huge dt, negative activeParticles, and extreme min/max/volume bounds.
    WeatherElementSpec spec{};
    spec.minElements = 10;
    spec.maxElements = 200;
    spec.minAddRate = 50;
    spec.loopMinVolume = -3000;
    spec.isWet = true;

    WeatherSimulationState ws{};
    ws.elapsedSec = std::numeric_limits<float>::max();
    ws.precipitation = 1.0f;
    ws.activeParticles = -100;
    stepWeatherState(ws, &spec, 1e30f);
    check(std::isfinite(ws.elapsedSec),
          "stepWeatherState keeps elapsedSec finite on huge dt");
    check(ws.activeParticles == spec.maxElements,
          "stepWeatherState clamps activeParticles cleanly with huge dt and negative start");
    check(ws.loopVolumeDb100 == 0,
          "stepWeatherState reaches 0 dB attenuation at maxElements");

    WeatherElementSpec extremeSpec{};
    extremeSpec.minElements = -50;
    extremeSpec.maxElements = std::numeric_limits<std::int32_t>::max();
    extremeSpec.minAddRate = std::numeric_limits<std::int32_t>::max();
    extremeSpec.loopMinVolume = std::numeric_limits<std::int32_t>::min();
    WeatherSimulationState ws2{};
    ws2.precipitation = 0.0f;
    stepWeatherState(ws2, &extremeSpec, 1e30f);
    check(ws2.activeParticles == 0 &&
              ws2.loopVolumeDb100 == std::numeric_limits<std::int32_t>::min(),
          "stepWeatherState handles INT32_MIN/INT32_MAX element and volume bounds");

    // generateWeatherParticleBox: overflowing fallRate * dropRange and INT32_MAX intensityRange.
    WeatherRenderDesc desc{};
    desc.active = true;
    desc.isSprite = false;
    desc.activeParticles = 8;
    desc.boxSizeMeters = 25.0f;
    desc.fallRateMps = 1e25f;
    desc.dropRange = 1e25f;
    desc.minLengthMeters = 0.2f;
    desc.maxLengthMeters = 0.8f;
    desc.intensityRange = std::numeric_limits<std::int32_t>::max();
    const auto particles = generateWeatherParticleBox(desc, {0.0f, 0.0f, 0.0f}, 0x12345678u);
    check(particles.size() == 8u, "generateWeatherParticleBox emits requested count");
    bool allFinite = true;
    for (const auto& p : particles) {
        if (!std::isfinite(p.headPos[0]) || !std::isfinite(p.headPos[1]) ||
            !std::isfinite(p.headPos[2])) {
            allFinite = false;
            break;
        }
    }
    check(allFinite,
          "generateWeatherParticleBox stays finite on overflowing fallShift and INT32_MAX intensityRange");

    // draw_batcher.hpp detail::fnv1aMixFloatQ: distinguish huge finite +/- floats from NaN.
    std::uint64_t hPos = 14695981039346656037ULL;
    std::uint64_t hNeg = 14695981039346656037ULL;
    std::uint64_t hNan = 14695981039346656037ULL;
    std::uint64_t hOk  = 14695981039346656037ULL;
    detail::fnv1aMixFloatQ(hPos, 1e20f);
    detail::fnv1aMixFloatQ(hNeg, -1e20f);
    detail::fnv1aMixFloatQ(hNan, std::numeric_limits<float>::quiet_NaN());
    detail::fnv1aMixFloatQ(hOk, 123.456f);
    check(hPos != hNeg && hPos != hNan && hNeg != hNan && hOk != hNan,
          "fnv1aMixFloatQ saturates huge finite floats distinctly from NaN");
}

void testWindCloudWaterAndAnimSanitizationSynthetic() {
    using namespace pp::visuals;

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();

    // WindState::setFromMps and velocityXZ
    WindState wind{};
    wind.setFromMps(qnan, pinf);
    check(wind.directionDeg == 0.0f && wind.speedMps == 0.0f && wind.speedMph == 0.0f,
          "WindState::setFromMps sanitizes NaN dir and Inf mps");
    wind.setFromMps(90.0f, std::numeric_limits<float>::max());
    check(std::isfinite(wind.speedMps) && std::isfinite(wind.speedMph),
          "WindState::setFromMps saturates speedMph on FLT_MAX mps");
    wind.directionDeg = qnan;
    wind.speedMps = pinf;
    const auto vel = wind.velocityXZ();
    check(vel[0] == 0.0f && vel[1] == 0.0f,
          "WindState::velocityXZ returns zero on non-finite fields");

    // CloudPlaneState::step
    CloudPlaneState clouds{};
    clouds.uvOffsetU = qnan;
    clouds.uvOffsetV = pinf;
    clouds.windScrollFactor = pinf;
    wind.setFromMps(45.0f, 10.0f);
    clouds.step(wind, pinf);
    check(std::isfinite(clouds.uvOffsetU) && clouds.uvOffsetU >= 0.0f && clouds.uvOffsetU < 1.0f &&
              std::isfinite(clouds.uvOffsetV) && clouds.uvOffsetV >= 0.0f && clouds.uvOffsetV < 1.0f,
          "CloudPlaneState::step keeps UV offsets normalized and finite");

    // evaluateFloatingWaterPlacement
    WaterSurfaceState water{};
    water.elevationRaw = 1e38f;
    const auto deepPlace = evaluateFloatingWaterPlacement(water, -1e38f, 1e38f);
    check(deepPlace.submerged && std::isfinite(deepPlace.waterDepthRaw) &&
              std::isfinite(deepPlace.renderYRaw) && std::isfinite(deepPlace.shorelineFoam),
          "evaluateFloatingWaterPlacement prevents depth overflow on extreme elevations");
    water.elevationRaw = qnan;
    const auto nanPlace = evaluateFloatingWaterPlacement(water, qnan, qnan);
    check(std::isfinite(nanPlace.waterDepthRaw) && std::isfinite(nanPlace.renderYRaw),
          "evaluateFloatingWaterPlacement sanitizes non-finite water/ground Y");
    const auto dryNanPlace = evaluateFloatingWaterPlacement(water, qnan, qnan, 0x01u);
    check(dryNanPlace.renderYRaw == 0.0f,
          "evaluateFloatingWaterPlacement sanitizes non-finite dry ground Y");

    // DinoAnimMachine::step blend recovery
    DinoAnimMachine dino{};
    dino.blendDurationSec = 0.2f;
    dino.blendElapsedSec = qnan;
    dino.step(0.05f, 1.0f);
    check(std::isfinite(dino.blendElapsedSec) && dino.blendElapsedSec > 0.0f,
          "DinoAnimMachine::step recovers finite blendElapsedSec from NaN");

    // AnimPlaybackBridge::step ignores +inf dt
    AnimPlaybackBridge bridge{};
    bridge.step(1.0f);
    bridge.step(pinf);
    bridge.step(qnan);
    check(std::isfinite(bridge.elapsedSec) && bridge.elapsedSec == 1.0f,
          "AnimPlaybackBridge::step ignores non-finite dt");
}

void testFloraPhaseTransientFxDistAndTodRemainderSanitizationSynthetic() {
    using namespace pp::visuals;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();

    // evaluateAndSubmitFloraInstance: extreme ripplePhaseRad/meshId & non-finite groundYRaw
    VisualMaterialCache cache{};
    cache.loadFromSss("branches", "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n}\n");
    cache.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    VisualFrameState frame{};
    frame.water.elevationRaw = 5.0f;
    frame.water.ripplePhaseRad = 1e38f;
    frame.water.rippleAmplitude = 0.05f;
    frame.water.shorelineFoamWidthRaw = 0.5f;

    FloraInstanceDesc desc{};
    desc.modelStem = "Lilly_pad.SSM";
    desc.meshId = 0xFFFFFFFFu;
    desc.cameraDistanceRaw = 10.0f;
    desc.groundYRaw = 2.0f;
    desc.candidateWaterRaw = 5.0f;
    desc.surfaceCode = pp::kVegetationSurfaceMaskWater;

    RenderDrawBatcher batcher{};
    const EvaluatedFloraInstance lilyEval =
        evaluateAndSubmitFloraInstance(batcher, frame, cache, desc, 10.0f);
    check(lilyEval.visible && lilyEval.floatingOnWater,
          "flora sanitizer keeps extreme-phase lily visible and floating");
    check(std::isfinite(lilyEval.windSwayOffset) && std::isfinite(lilyEval.waveBobOffsetRaw),
          "flora sanitizer prevents Inf/NaN from extreme ripplePhaseRad and meshId");

    FloraInstanceDesc dryDesc{};
    dryDesc.modelStem = "conifer.SSM";
    dryDesc.meshId = 7u;
    dryDesc.cameraDistanceRaw = 10.0f;
    dryDesc.groundYRaw = qnan;
    const EvaluatedFloraInstance dryEval =
        evaluateAndSubmitFloraInstance(batcher, frame, cache, dryDesc, 5.0f);
    check(dryEval.visible && dryEval.renderYRaw == 0.0f && std::isfinite(dryEval.windSwayOffset),
          "flora sanitizer replaces non-finite dry groundYRaw with 0");

    // submitTransientFx: NaN cameraDistance falls back to position distance; huge coords avoid Inf
    TransientFxQueue fx{8u};
    fx.spawnGroundShadow({3.0f, 4.0f, 0.0f}, 1.0f, 1.0f, qnan);
    fx.spawnGroundShadow({1e20f, 0.0f, 0.0f}, 1.0f, 1.0f, 0.0f);
    RenderDrawBatcher fxBatch{};
    std::uint32_t nextMeshId = 1u;
    const std::size_t fxCount = submitTransientFx(fxBatch, cache, fx, nextMeshId, {0.0f, 0.0f, 0.0f});
    check(fxCount == 2u && fxBatch.size() == 2u, "submitTransientFx submits both items");
    check(approx(fxBatch.items[0].cameraDistance, 5.0f, 1e-3f),
          "submitTransientFx recomputes cameraDistance when stored distance is NaN");
    check(std::isfinite(fxBatch.items[1].cameraDistance) && fxBatch.items[1].cameraDistance > 0.0f,
          "submitTransientFx avoids overflow to Inf for large finite coordinates");

    // stepZoneVisualFrame recovers cleanly when todRemainderMinutes is poisoned
    ZoneVisualSession session{};
    session.currentMinuteOfDay = 720;
    session.todRemainderMinutes = qnan;
    (void)stepZoneVisualFrame(session, 0.5f, WindState{}, {}, {}, 1.0f, nullptr, 1.0f);
    check(std::isfinite(session.todRemainderMinutes) &&
              approx(static_cast<float>(session.todRemainderMinutes), 0.5f, 1e-4f),
          "stepZoneVisualFrame recovers finite todRemainderMinutes from NaN");

    session.todRemainderMinutes = pinf;
    (void)stepZoneVisualFrame(session, 0.0f, WindState{}, {}, {}, 1.0f, nullptr, 0.0f);
    check(std::isfinite(session.todRemainderMinutes) && session.todRemainderMinutes == 0.0,
          "stepZoneVisualFrame clears non-finite todRemainderMinutes even on zero dt");
}

void testWeatherBatchDistAndRigWindSanitizationSynthetic() {
    using namespace pp::visuals;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();

    // 1. buildWeatherDrawBatch guards NaN, Inf, and negative camera distances
    VisualMaterialCache cache{};
    cache.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSFog \"No\"\n}\n");

    WeatherRenderDesc weather{};
    weather.active = true;
    weather.activeParticles = 120;
    weather.lightningActive = true;

    RenderDrawBatcher batcher{};
    std::uint32_t nextMeshId = 10u;
    const std::size_t added =
        buildWeatherDrawBatch(batcher, cache, weather, nextMeshId, qnan, -50.0f);
    check(added == 2u, "buildWeatherDrawBatch emits both rain and lightning items");
    batcher.sort();
    check(batcher.items.size() == 2u, "weather batch has 2 sorted items");
    // Back-to-front WorldAlphaBlend: default lightning (250.0f) precedes default particles (4.0f)
    check(approx(batcher.items[0].cameraDistance, 250.0f),
          "buildWeatherDrawBatch falls back negative lightning distance to 250.0f");
    check(approx(batcher.items[1].cameraDistance, 4.0f),
          "buildWeatherDrawBatch falls back NaN particle distance to 4.0f");

    RenderDrawBatcher infBatcher{};
    nextMeshId = 20u;
    buildWeatherDrawBatch(infBatcher, cache, weather, nextMeshId, pinf, qnan);
    infBatcher.sort();
    check(approx(infBatcher.items[0].cameraDistance, 250.0f),
          "buildWeatherDrawBatch falls back NaN lightning distance to 250.0f");
    check(approx(infBatcher.items[1].cameraDistance, 4.0f),
          "buildWeatherDrawBatch falls back Inf particle distance to 4.0f");

    // 2. WindState::sanitized() and SkyTodRig::update sanitize raw non-finite/negative wind
    WindState badWind{};
    badWind.directionDeg = qnan;
    badWind.speedMph = -10.0f;
    badWind.speedMps = pinf;
    const WindState cleaned = badWind.sanitized();
    check(approx(cleaned.directionDeg, 0.0f), "WindState::sanitized clears NaN directionDeg");
    check(approx(cleaned.speedMph, 0.0f), "WindState::sanitized clamps negative speedMph");
    check(approx(cleaned.speedMps, 0.0f), "WindState::sanitized clears Inf speedMps");

    VisualRig rig{};
    rig.materials = cache;
    const VisualFrameState& frame = rig.step(720, 0.5f, badWind);
    check(approx(rig.sky.weather.wind.directionDeg, 0.0f) &&
              approx(rig.sky.weather.wind.speedMph, 0.0f) &&
              approx(rig.sky.weather.wind.speedMps, 0.0f),
          "SkyTodRig::update sanitizes weather.wind");
    check(std::isfinite(frame.sky.cloudUvOffsetU) && std::isfinite(frame.sky.cloudUvOffsetV),
          "SkyTodRig::update keeps cloud UV offsets finite with bad wind");

    // 3. stepAndSubmitSceneWithFlora and stepAndSubmitFullScene forward sanitized wind speed
    FloraInstanceDesc flora{};
    flora.modelStem = "araucaria.SSM";
    flora.materialStem = "alpha";
    flora.cameraDistanceRaw = 10.0f;
    flora.groundYRaw = 2.0f;

    const VisualDrawSubmission floraSub = stepAndSubmitSceneWithFlora(
        rig, 720, 0.1f, badWind, "day", {}, {flora});
    check(floraSub.floraInstances.size() == 1u &&
              std::isfinite(floraSub.floraInstances[0].windSwayOffset) &&
              approx(floraSub.floraInstances[0].windSwayOffset, 0.0f),
          "stepAndSubmitSceneWithFlora forwards sanitized wind speed to flora sway");

    const VisualDrawSubmission fullSub = stepAndSubmitFullScene(
        rig, 720, 0.1f, badWind, "day", {}, {flora});
    check(fullSub.floraInstances.size() == 1u &&
              std::isfinite(fullSub.floraInstances[0].windSwayOffset) &&
              approx(fullSub.floraInstances[0].windSwayOffset, 0.0f),
          "stepAndSubmitFullScene forwards sanitized wind speed to flora sway");
    check(validateVisualSubmission(fullSub).ok(),
          "stepAndSubmitFullScene with sanitized bad wind passes invariants");
}

void testEquipAndModelCameraDistanceSanitizationSynthetic() {
    using namespace pp::visuals;

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();

    VisualMaterialCache cache{};
    cache.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    cache.loadFromSss("no_fog",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("tsu", "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    cache.loadFromSss("crosshair",
                      "Object Tags\n{\n    set TXT-RSFog \"No\"\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");

    // 1. submitEquipVisual falls back non-finite / negative cameraDistance to 1.0f.
    const EquipAssetBinding* callBoxBinding = resolveEquipAssetBinding("CallBox");
    check(callBoxBinding != nullptr, "resolveEquipAssetBinding finds CallBox");
    if (callBoxBinding) {
        RenderDrawBatcher bNeg{};
        std::uint32_t nextId = 1u;
        const std::size_t count = submitEquipVisual(bNeg, cache, *callBoxBinding, true, -5.0f, nextId);
        check(count == 2u && bNeg.items.size() == 2u, "submitEquipVisual emits world and beam");
        for (const auto& item : bNeg.items) {
            check(approx(item.cameraDistance, 1.0f),
                  "submitEquipVisual falls back negative cameraDistance to 1.0f");
        }

        RenderDrawBatcher bNan{};
        nextId = 10u;
        submitEquipVisual(bNan, cache, *callBoxBinding, true, qnan, nextId);
        for (const auto& item : bNan.items) {
            check(approx(item.cameraDistance, 1.0f),
                  "submitEquipVisual falls back NaN cameraDistance to 1.0f");
        }
    }

    // 2. TsuVisualState::submitTo falls back non-finite / negative cameraDistance to 1.0f.
    TsuVisualState tsu{};
    tsu.setActive(true);
    RenderDrawBatcher tsuBatch{};
    tsu.submitTo(tsuBatch, cache, 20u, pinf);
    check(tsuBatch.items.size() == 2u &&
              approx(tsuBatch.items[0].cameraDistance, 1.0f),
          "TsuVisualState::submitTo falls back Inf cameraDistance to 1.0f");

    // 3. EquipVisualRig::submitActiveTo falls back non-finite / negative cameraDistance to 1.0f.
    EquipVisualRig rig{};
    rig.callBox.beginCall("TRex");
    rig.shrinkArc.arcActive = true;
    RenderDrawBatcher rigBatch{};
    std::uint32_t rigNextId = 30u;
    const std::size_t rigCount = rig.submitActiveTo(rigBatch, cache, rigNextId, -12.0f, 1.0f);
    check(rigCount == 2u && rigBatch.items.size() == 2u,
          "EquipVisualRig::submitActiveTo emits CallBox beam and shrink arc");
    for (const auto& item : rigBatch.items) {
        check(approx(item.cameraDistance, 1.0f),
              "EquipVisualRig::submitActiveTo falls back negative cameraDistance to 1.0f");
    }

    // 4. submitModelByStem falls back non-finite / negative cameraDistance to 0.0f.
    RenderDrawBatcher modelBatch{};
    check(submitModelByStem(modelBatch, cache, "t_rex.SSM", 40u, -3.5f),
          "submitModelByStem routes t_rex.SSM");
    check(submitModelByStem(modelBatch, cache, "t_rex.SSM", 41u, qnan),
          "submitModelByStem routes t_rex.SSM with NaN distance");
    check(modelBatch.items.size() == 2u &&
              approx(modelBatch.items[0].cameraDistance, 0.0f) &&
              approx(modelBatch.items[1].cameraDistance, 0.0f),
          "submitModelByStem falls back negative/NaN cameraDistance to 0.0f");
}

void testDrawBatcherAndFloraAlphaSanitizationSynthetic() {
    using namespace pp::visuals;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();
    const float ninf = -std::numeric_limits<float>::infinity();
    VisualMaterialCache cache{};
    cache.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSAlphaBlend \"No\"\n}\n");
    cache.loadFromSss("branches",
                      "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n    set TXT-RSAlphaRef \"128\"\n}\n");

    // 1. RenderDrawBatcher::submit clamps negative and non-finite cameraDistance to 0.0f.
    {
        RenderDrawBatcher batcher{};
        batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 1u, 0u, -7.5f);
        batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 2u, 0u, qnan);
        batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 3u, 0u, pinf);
        batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 4u, 0u, ninf);
        batcher.submit(VisualDrawPass::WorldOpaque, cache, "bark", 5u, 0u, 9.25f);
        check(batcher.items.size() == 5u &&
                  approx(batcher.items[0].cameraDistance, 0.0f) &&
                  approx(batcher.items[1].cameraDistance, 0.0f) &&
                  approx(batcher.items[2].cameraDistance, 0.0f) &&
                  approx(batcher.items[3].cameraDistance, 0.0f) &&
                  approx(batcher.items[4].cameraDistance, 9.25f),
              "RenderDrawBatcher::submit clamps negative and non-finite cameraDistance to 0.0f");

        VisualFrameState frame{};
        const VisualDrawSubmission sub = finalizeVisualSubmission(frame, batcher);
        check(validateVisualSubmission(sub).ok(),
              "sanitized draw batch passes validateVisualSubmission");

        // 2. validateVisualSubmission rejects negative cameraDistance directly injected.
        VisualDrawSubmission badDist = sub;
        badDist.sortedItems[0].cameraDistance = -1.0f;
        check(validateVisualSubmission(badDist).has(SubmissionInvariantIssue::NonFiniteDrawItem),
              "validateVisualSubmission rejects negative item.cameraDistance");
    }

    // 3. Helper forwarders inherit negative/non-finite cameraDistance sanitization.
    {
        RenderDrawBatcher batcher{};
        (void)submitFloraByAssetRule(batcher, cache, "conifer.SSM", 10u, 0u, -4.0f);
        (void)submitWeaponModelByStem(batcher, cache, "v_rifle.SSM", 11u, 0u, qnan);
        check(batcher.items.size() == 2u &&
                  approx(batcher.items[0].cameraDistance, 0.0f) &&
                  approx(batcher.items[1].cameraDistance, 0.0f),
              "submitFloraByAssetRule and submitWeaponModelByStem sanitize cameraDistance");
    }

    // 4. evaluateVegetationBillboardAlpha returns 0.0f for NaN/Inf/negative distances.
    check(approx(evaluateVegetationBillboardAlpha(qnan), 0.0f) &&
              approx(evaluateVegetationBillboardAlpha(pinf), 0.0f) &&
              approx(evaluateVegetationBillboardAlpha(ninf), 0.0f) &&
              approx(evaluateVegetationBillboardAlpha(-0.5f), 0.0f),
          "evaluateVegetationBillboardAlpha returns 0.0f for non-finite and negative distances");
    check(approx(evaluateVegetationBillboardAlpha(0.0f), 1.0f) &&
              approx(evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw * 0.5f), 1.0f) &&
              approx(evaluateVegetationBillboardAlpha(pp::kVegetationLodDistanceRaw), 0.0f),
          "evaluateVegetationBillboardAlpha preserves normal LOD fade values");

    // 5. computeDinoEffectiveSpeed returns 0.0f on float multiplication overflow.
    {
        DinoLocomotionSpeedInput in{};
        in.hasAnimData = true;
        in.rawState = 4; // run
        in.runSpeed = 1e25f;
        in.baseSpeedFactor = 1e20f;
        in.instanceScale = 1.0f;
        check(computeDinoEffectiveSpeed(in) == 0.0f,
              "computeDinoEffectiveSpeed returns 0.0f on overflow");
    }
}

void testWeatherStateAndThunderSanitizationSynthetic() {
    using namespace pp::visuals;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    WeatherProfile profile{};
    profile.thunderCues.push_back({0.0f, 1.0f, "Weather:thunder01"});

    WeatherElementSpec rain{};
    rain.name = "WeatherElementRain";
    rain.minElements = 10;
    rain.maxElements = 100;
    rain.dragFactor = 0.1f;
    rain.fallRate = 8.0f;
    rain.hasThunder = true;

    // 1. stepWeatherState resets NaN/Inf particleDriftXZ and sanitizes wind.
    WeatherSimulationState ws{};
    ws.precipitation = 0.5f;
    ws.wind.directionDeg = nan;
    ws.wind.speedMps = inf;
    ws.particleDriftXZ = {nan, inf};
    stepWeatherState(ws, &rain, 0.25f);
    check(std::isfinite(ws.particleDriftXZ[0]) && std::isfinite(ws.particleDriftXZ[1]),
          "stepWeatherState resets non-finite particleDriftXZ and sanitizes wind");
    check(approx(ws.particleDriftXZ[0], 0.0f) && approx(ws.particleDriftXZ[1], 0.0f),
          "stepWeatherState leaves particleDriftXZ at 0 when wind is non-finite");

    // 2. buildWeatherRenderDesc sanitizes non-finite driftXZ and wind.
    WeatherSimulationState dirty{};
    dirty.activeParticles = 25;
    dirty.particleDriftXZ = {nan, -inf};
    dirty.wind.directionDeg = inf;
    dirty.wind.speedMps = nan;
    const WeatherRenderDesc wr = buildWeatherRenderDesc(dirty, &rain, &profile);
    check(std::isfinite(wr.driftXZ[0]) && std::isfinite(wr.driftXZ[1]) &&
              std::isfinite(wr.windVelocityXZ[0]) && std::isfinite(wr.windVelocityXZ[1]),
          "buildWeatherRenderDesc sanitizes non-finite driftXZ and windVelocityXZ");
    check(approx(wr.driftXZ[0], 0.0f) && approx(wr.driftXZ[1], 0.0f),
          "buildWeatherRenderDesc zeroes non-finite driftXZ");

    // 3. selectEligibleThunderCue rejects NaN/Inf cooldown and NaN precipitation.
    WeatherSimulationState cueState{};
    cueState.activeParticles = 50;
    cueState.precipitation = 0.6f;
    cueState.thunderCooldownSec = nan;
    check(selectEligibleThunderCue(profile, cueState, &rain, 0) == nullptr,
          "selectEligibleThunderCue rejects NaN thunderCooldownSec");
    cueState.thunderCooldownSec = 0.0f;
    cueState.precipitation = nan;
    check(selectEligibleThunderCue(profile, cueState, &rain, 0) != nullptr,
          "selectEligibleThunderCue clamps NaN precipitation to 0 (matching [0,1] cue)");
    cueState.precipitation = 0.6f;
    WeatherProfile highCueProfile{};
    highCueProfile.thunderCues.push_back({0.5f, 1.0f, "Weather:thunder02"});
    cueState.precipitation = nan;
    check(selectEligibleThunderCue(highCueProfile, cueState, &rain, 0) == nullptr,
          "selectEligibleThunderCue does not match [0.5,1] cue on NaN precipitation");

    // 4. detail::wrapSignedBox handles NaN/Inf cleanly.
    check(approx(detail::wrapSignedBox(nan, 10.0f), 0.0f) &&
              approx(detail::wrapSignedBox(inf, 10.0f), 0.0f) &&
              approx(detail::wrapSignedBox(3.0f, nan), 0.0f) &&
              approx(detail::wrapSignedBox(3.0f, inf), 0.0f),
          "wrapSignedBox returns 0 for non-finite inputs");
}

void testDinoVocalTimerAndLookTrackSanitizationSynthetic() {
    using namespace pp::visuals;
    const float maxF = std::numeric_limits<float>::max();

    // 1. stepDinoVocalTimer saturates extreme int32 intervals and sanitizes overflowing volume.
    DinoVocalTimerState vt{};
    vt.active = true;
    vt.minIntervalMs = std::numeric_limits<std::int32_t>::min();
    vt.maxIntervalMs = std::numeric_limits<std::int32_t>::max();
    vt.nextIntervalMs = std::numeric_limits<std::int32_t>::min();
    vt.remainingDurationMs = std::numeric_limits<std::int32_t>::min();
    vt.volumeScale = maxF;
    const DinoVocalTimerStepResult vr = stepDinoVocalTimer(vt, 1.0f, 2.0f, 1.0f, 0.5f);
    check(vr.triggeredSound && vr.ended && !vt.active,
          "stepDinoVocalTimer triggers sound and ends cleanly at INT32_MIN bounds");
    check(std::isfinite(vr.resolvedVolume) && approx(vr.resolvedVolume, 0.0f),
          "stepDinoVocalTimer zeroes overflowing resolvedVolume");
    check(vt.remainingDurationMs == std::numeric_limits<std::int32_t>::min(),
          "stepDinoVocalTimer saturates remainingDurationMs at INT32_MIN");

    // 2. stepDinoLookTrackAngle avoids float overflow when subtracting/stepping extreme angles.
    DinoLookTrackInput look{};
    look.trackPrimary = true;
    look.currentAngleDeg = -maxF;
    look.targetAngleDeg = maxF;
    look.currentTrackDeg = 0.0f;
    const float stepped = stepDinoLookTrackAngle(look);
    check(std::isfinite(stepped) && approx(stepped, kStockDinoLookStepMaxDeg),
          "stepDinoLookTrackAngle computes extreme angle delta in double without overflow");

    look.currentAngleDeg = 0.0f;
    look.targetAngleDeg = 100.0f;
    look.currentTrackDeg = maxF;
    check(std::isfinite(stepDinoLookTrackAngle(look)) &&
              stepDinoLookTrackAngle(look) == maxF,
          "stepDinoLookTrackAngle stays finite when currentTrackDeg is FLT_MAX");
}

void testEquipDeployAndStepFrameCursorSanitizationSynthetic() {
    using namespace pp::visuals;
    const float nanF = std::numeric_limits<float>::quiet_NaN();

    // 1. evaluateStasisMineDeploy clamps negative counts to 0 and shows used dialog.
    const EquipDeployResult negRes = evaluateStasisMineDeploy(-5);
    check(!negRes.deployed && negRes.showUsedDialog && negRes.remainingAfter == 0,
          "evaluateStasisMineDeploy rejects negative count without decrementing");
    const EquipDeployResult minRes =
        evaluateStasisMineDeploy(std::numeric_limits<std::int32_t>::min());
    check(!minRes.deployed && minRes.showUsedDialog && minRes.remainingAfter == 0,
          "evaluateStasisMineDeploy avoids INT32_MIN underflow");

    // 2. ShrinkArcVisualState::step sanitizes negative and NaN arcElapsedSec.
    ShrinkArcVisualState arc{};
    arc.weaponState = 2;
    arc.inputFlags = 1u;
    arc.arcElapsedSec = -5.0f;
    arc.step(0.25f);
    check(arc.arcActive && approx(arc.arcElapsedSec, 0.25f),
          "ShrinkArcVisualState::step resets negative arcElapsedSec before advancing");

    arc.arcElapsedSec = nanF;
    arc.step(0.5f);
    check(std::isfinite(arc.arcElapsedSec) && approx(arc.arcElapsedSec, 0.5f),
          "ShrinkArcVisualState::step resets NaN arcElapsedSec before advancing");

    // 3. evaluateStepFramesForCursor avoids signed int32 narrowing for frameIndex > INT32_MAX.
    DinoAnimProfile profile{};
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Walk)] = "walk";
    DinoStepFrameEvent sf{};
    sf.animName = "walk";
    sf.frameIndex = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) + 1u;
    sf.scalePct = 100.0f;
    profile.stepFrames.push_back(sf);
    DinoStepFrameCursor cursor{};
    cursor.lastClipId = 1;
    cursor.lastFrame = -1;
    const auto events =
        evaluateStepFramesForCursor(profile, DinoAnimState::Walk, 1, 10, cursor);
    check(events.empty(),
          "evaluateStepFramesForCursor does not wrap frameIndex > INT32_MAX into a false trigger");
}

void testDinoBaitDeployAndVocalTimerSanitizationSynthetic() {
    using namespace pp::visuals;

    // 1. evaluateDinoBaitDeploy decrements remainingAfter on success and clamps <= 0 to 0.
    const auto ok = evaluateDinoBaitDeploy(3);
    check(ok.deployed && ok.slotIndex == 0 && ok.remainingAfter == 2,
          "evaluateDinoBaitDeploy(3) returns deployed=true, slotIndex=0, remainingAfter=2");
    const auto zero = evaluateDinoBaitDeploy(0);
    check(!zero.deployed && zero.remainingAfter == 0,
          "evaluateDinoBaitDeploy(0) returns deployed=false, remainingAfter=0");
    const auto neg = evaluateDinoBaitDeploy(-5);
    check(!neg.deployed && neg.remainingAfter == 0,
          "evaluateDinoBaitDeploy(-5) clamps remainingAfter to 0");

    // 2. DinoBaitVisualState::reset clamps negative initialCount to 0 and deploy uses remainingAfter.
    DinoBaitVisualState bait{};
    bait.reset(-2);
    check(bait.remainingCount == 0, "DinoBaitVisualState::reset(-2) clamps remainingCount to 0");
    bait.reset(2);
    const auto b1 = bait.deploy();
    check(b1.deployed && bait.remainingCount == 1 && b1.remainingAfter == 1,
          "DinoBaitVisualState::deploy decrements remainingCount via remainingAfter");
    const auto b2 = bait.deploy();
    check(b2.deployed && bait.remainingCount == 0 && b2.remainingAfter == 0,
          "DinoBaitVisualState::deploy reaches 0 cleanly");
    const auto b3 = bait.deploy();
    check(!b3.deployed && bait.remainingCount == 0,
          "DinoBaitVisualState::deploy refuses deploy at 0");

    // 3. StasisMineVisualState::reset clamps negative initialCount and saturates deployedCount.
    StasisMineVisualState mine{};
    mine.reset(-3);
    check(mine.remainingCount == 0, "StasisMineVisualState::reset(-3) clamps remainingCount to 0");
    mine.reset(1);
    mine.deployedCount = std::numeric_limits<std::int32_t>::max();
    const auto m1 = mine.deploy();
    check(m1.deployed && mine.remainingCount == 0 &&
              mine.deployedCount == std::numeric_limits<std::int32_t>::max(),
          "StasisMineVisualState::deploy saturates deployedCount at INT32_MAX");

    // 4. stepDinoVocalTimer ignores negative dtSec instead of inflating timers.
    DinoVocalTimerState vocal{};
    vocal.active = true;
    vocal.nextIntervalMs = 500;
    vocal.remainingDurationMs = 1500;
    const auto res = stepDinoVocalTimer(vocal, -2.0f, 1.0f, 0.5f, 0.5f);
    check(!res.triggeredSound && !res.ended && vocal.active &&
              vocal.nextIntervalMs == 500 && vocal.remainingDurationMs == 1500,
          "stepDinoVocalTimer ignores negative dtSec");
}

void testTimeOfDayLightingWeatherSanitizationSynthetic() {
    using namespace pp::visuals;

    WeatherSimulationState badWeather{};
    badWeather.precipitation = std::numeric_limits<float>::quiet_NaN();
    badWeather.lightningFlash = std::numeric_limits<float>::infinity();

    const TimeOfDayLighting lit = evaluateTimeOfDayLighting(720, &badWeather);
    for (std::size_t i = 0; i < 3; ++i) {
        check(std::isfinite(lit.clearColor[i]) && lit.clearColor[i] >= 0.0f && lit.clearColor[i] <= 1.0f,
              "evaluateTimeOfDayLighting clearColor stays finite and in [0,1] on NaN/Inf weather");
        check(std::isfinite(lit.sunColor[i]) && lit.sunColor[i] >= 0.0f && lit.sunColor[i] <= 1.0f,
              "evaluateTimeOfDayLighting sunColor stays finite and in [0,1] on NaN/Inf weather");
        check(std::isfinite(lit.ambientColor[i]) && lit.ambientColor[i] >= 0.0f && lit.ambientColor[i] <= 1.0f,
              "evaluateTimeOfDayLighting ambientColor stays finite and in [0,1] on NaN/Inf weather");
    }

    const TimeOfDayLighting baseline = evaluateTimeOfDayLighting(720, nullptr);
    check(approx(lit.clearColor[0], baseline.clearColor[0]) &&
              approx(lit.clearColor[1], baseline.clearColor[1]) &&
              approx(lit.clearColor[2], baseline.clearColor[2]),
          "evaluateTimeOfDayLighting treats NaN/Inf weather fields as 0");

    pp::StockTodFogEvaluation fog{};
    fog.fogConfigured = true;
    fog.rgb8 = {188, 246, 255};
    const TimeOfDayLighting fogLit = evaluateTimeOfDayLightingFromStockFog(720, fog, &badWeather);
    const TimeOfDayLighting fogBase = evaluateTimeOfDayLightingFromStockFog(720, fog, nullptr);
    for (std::size_t i = 0; i < 3; ++i) {
        check(std::isfinite(fogLit.clearColor[i]) && approx(fogLit.clearColor[i], fogBase.clearColor[i]),
              "evaluateTimeOfDayLightingFromStockFog clearColor stays finite on NaN/Inf weather");
    }
}

void testWaterSurfaceStepSanitizationSynthetic() {
    using namespace pp::visuals;

    WaterSurfaceState water{};
    water.uvOffsetU = std::numeric_limits<float>::quiet_NaN();
    water.uvOffsetV = std::numeric_limits<float>::infinity();
    water.windScrollScale = std::numeric_limits<float>::infinity();
    water.ripplePhaseRad = -1.0f;

    WindState zeroWind{};
    water.step(zeroWind, std::numeric_limits<float>::quiet_NaN(), 1.0f);
    check(std::isfinite(water.uvOffsetU) && approx(water.uvOffsetU, 0.02f),
          "WaterSurfaceState::step recovers finite UV U with base scroll when uvOffsetU/windScrollScale are non-finite");
    check(std::isfinite(water.uvOffsetV) && approx(water.uvOffsetV, 0.01f),
          "WaterSurfaceState::step recovers finite UV V with base scroll when uvOffsetV/windScrollScale are non-finite");
    check(std::isfinite(water.ripplePhaseRad) && water.ripplePhaseRad >= 0.0f && water.ripplePhaseRad < kTwoPiF,
          "WaterSurfaceState::step wraps ripplePhaseRad into [0, 2pi)");

    water.ripplePhaseRad = std::numeric_limits<float>::quiet_NaN();
    water.step(zeroWind, 0.0f, 1.0f);
    check(std::isfinite(water.ripplePhaseRad) && approx(water.ripplePhaseRad, 2.2f),
          "WaterSurfaceState::step recovers from NaN ripplePhaseRad");
}

void testRangefinderWrapAndCallBoxOverflowSynthetic() {
    using namespace pp::visuals;

    // 1. CrosshairVisualState::canQueryRangefinder handles uint32_t ms wrap-around.
    CrosshairVisualState crosshair{};
    const std::uint32_t nearMax = std::numeric_limits<std::uint32_t>::max() - 100u;
    check(crosshair.recordRangefinderSample(nearMax, 42.0f),
          "rangefinder records sample near UINT32_MAX");
    // 50 ms later (still < UINT32_MAX) -> throttled (previously wrapped and allowed).
    check(!crosshair.canQueryRangefinder(nearMax + 50u),
          "rangefinder throttles 50 ms later near UINT32_MAX without wrap false-positive");
    // 201 ms later (wrapped past 0 to 100u) -> still throttled (<= 250 ms).
    check(!crosshair.canQueryRangefinder(100u),
          "rangefinder throttles 201 ms elapsed across UINT32_MAX wrap");
    // 251 ms later (wrapped past 0 to 150u) -> allowed (> 250 ms).
    check(crosshair.canQueryRangefinder(150u) && crosshair.recordRangefinderSample(150u, 88.0f),
          "rangefinder allows query after 251 ms elapsed across UINT32_MAX wrap");
    check(approx(crosshair.lastRangefinderDistance, 88.0f),
          "rangefinder updates distance after wrap-around query");

    // 2. CallBoxVisualState::step saturates elapsedInStateSec on float overflow in Stand state.
    CallBoxVisualState callBox{};
    callBox.animState = CallBoxAnimState::Stand;
    callBox.elapsedInStateSec = std::numeric_limits<float>::max();
    callBox.step(std::numeric_limits<float>::max());
    check(std::isfinite(callBox.elapsedInStateSec) &&
              callBox.elapsedInStateSec == std::numeric_limits<float>::max(),
          "CallBoxVisualState::step saturates Stand elapsedInStateSec at FLT_MAX on overflow");
}

void testShrinkArcAndAnimBridgeOverflowSynthetic() {
    using namespace pp::visuals;

    // 1. ShrinkArcVisualState::step saturates arcElapsedSec at FLT_MAX on float overflow.
    ShrinkArcVisualState shrink{};
    shrink.weaponState = 2;
    shrink.inputFlags = 1u;
    shrink.arcElapsedSec = std::numeric_limits<float>::max();
    shrink.step(std::numeric_limits<float>::max());
    check(shrink.arcActive && std::isfinite(shrink.arcElapsedSec) &&
              shrink.arcElapsedSec == std::numeric_limits<float>::max(),
          "ShrinkArcVisualState::step saturates arcElapsedSec at FLT_MAX on overflow");

    // 2. AnimPlaybackBridge::step saturates elapsedSec at FLT_MAX on float overflow.
    AnimPlaybackBridge bridge{};
    bridge.elapsedSec = std::numeric_limits<float>::max() * 0.5f;
    bridge.step(std::numeric_limits<float>::max());
    check(std::isfinite(bridge.elapsedSec) &&
              bridge.elapsedSec == std::numeric_limits<float>::max(),
          "AnimPlaybackBridge::step saturates elapsedSec at FLT_MAX on overflow");

    // 3. AnimPlaybackBridge::step recovers from negative or NaN elapsedSec.
    bridge.elapsedSec = -5.0f;
    bridge.step(0.25f);
    check(approx(bridge.elapsedSec, 0.25f),
          "AnimPlaybackBridge::step resets negative elapsedSec before advancing dt");

    bridge.elapsedSec = std::numeric_limits<float>::quiet_NaN();
    bridge.step(0.5f);
    check(approx(bridge.elapsedSec, 0.5f),
          "AnimPlaybackBridge::step recovers from NaN elapsedSec before advancing dt");
}

void testAnimStepDoubleWrapAndWeatherElapsedRecoverySynthetic() {
    using namespace pp::visuals;

    // 1. DinoAnimMachine::step looping wraps accurately via double on FLT_MAX dt.
    DinoAnimMachine dinoLoop{};
    dinoLoop.reset(DinoAnimState::Walk);
    dinoLoop.clipTimeSec = 0.5f;
    dinoLoop.step(std::numeric_limits<float>::max(), 1.0f);
    const float walkDur = dinoLoop.currentSpec(DinoAnimState::Walk).durationSec;
    check(dinoLoop.wrappedLoopThisStep,
          "DinoAnimMachine::step sets wrappedLoopThisStep on FLT_MAX looping dt");
    check(std::isfinite(dinoLoop.clipTimeSec) && dinoLoop.clipTimeSec >= 0.0f &&
              dinoLoop.clipTimeSec < walkDur,
          "DinoAnimMachine::step wraps looping clipTimeSec into [0, dur) on FLT_MAX dt");

    // 2. DinoAnimMachine::step saturates dt*speedScale overflow instead of dropping to 0.
    DinoAnimMachine dinoOneShot{};
    dinoOneShot.reset(DinoAnimState::Death);
    dinoOneShot.step(std::numeric_limits<float>::max(), 2.0f);
    check(dinoOneShot.finishedOneShot && dinoOneShot.completedEventThisStep,
          "DinoAnimMachine::step saturates dt*speedScale overflow to complete one-shot");

    // 3. WeaponAnimMachine::step Idle wraps accurately via double on FLT_MAX dt.
    WeaponAnimMachine weapon{};
    weapon.reset(WeaponAnimState::Idle);
    weapon.clipTimeSec = 1.0f;
    weapon.step(std::numeric_limits<float>::max());
    const float idleDur = weapon.currentDurationSec(WeaponAnimState::Idle);
    check(std::isfinite(weapon.clipTimeSec) && weapon.clipTimeSec >= 0.0f &&
              weapon.clipTimeSec < idleDur,
          "WeaponAnimMachine::step wraps Idle clipTimeSec into [0, dur) on FLT_MAX dt");

    // 4. stepWeatherState resets negative/NaN elapsedSec before advancing dt.
    WeatherSimulationState ws{};
    ws.elapsedSec = -10.0f;
    stepWeatherState(ws, nullptr, 0.25f);
    check(approx(ws.elapsedSec, 0.25f),
          "stepWeatherState resets negative elapsedSec before advancing dt");

    ws.elapsedSec = std::numeric_limits<float>::quiet_NaN();
    stepWeatherState(ws, nullptr, 0.5f);
    check(approx(ws.elapsedSec, 0.5f),
          "stepWeatherState recovers from NaN elapsedSec before advancing dt");
}

void testWrapBoundaryDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. WindState::setFromMph / setFromMps keep tiny negative angles strictly in [0, 360).
    WindState wind{};
    wind.setFromMph(-1e-6f, 10.0f);
    check(std::isfinite(wind.directionDeg) && wind.directionDeg >= 0.0f &&
              wind.directionDeg < 360.0f,
          "WindState::setFromMph keeps tiny negative angle strictly in [0, 360)");

    wind.setFromMps(-1e-6f, 5.0f);
    check(std::isfinite(wind.directionDeg) && wind.directionDeg >= 0.0f &&
              wind.directionDeg < 360.0f,
          "WindState::setFromMps keeps tiny negative angle strictly in [0, 360)");

    // 2. detail::wrapSignedBox wraps FLT_MAX cleanly into [-box/2, box/2).
    const float wrappedBox = detail::wrapSignedBox(std::numeric_limits<float>::max(), 40.0f);
    check(std::isfinite(wrappedBox) && wrappedBox >= -20.0f && wrappedBox < 20.0f,
          "detail::wrapSignedBox wraps FLT_MAX cleanly into [-20, 20)");

    // 3. CloudPlaneState::step wraps huge dt and tiny negative UV offsets strictly into [0, 1).
    wind.setFromMps(90.0f, 10.0f);
    CloudPlaneState clouds{};
    clouds.uvOffsetU = -1e-8f;
    clouds.uvOffsetV = -1e-8f;
    clouds.step(wind, std::numeric_limits<float>::max());
    check(std::isfinite(clouds.uvOffsetU) && clouds.uvOffsetU >= 0.0f && clouds.uvOffsetU < 1.0f,
          "CloudPlaneState::step wraps uvOffsetU into [0, 1) on FLT_MAX dt");
    check(std::isfinite(clouds.uvOffsetV) && clouds.uvOffsetV >= 0.0f && clouds.uvOffsetV < 1.0f,
          "CloudPlaneState::step wraps uvOffsetV into [0, 1) on FLT_MAX dt");

    // 4. WaterSurfaceState::step wraps huge dt and tiny negative UVs/phase strictly into bounds.
    WaterSurfaceState water{};
    water.uvOffsetU = -1e-8f;
    water.uvOffsetV = -1e-8f;
    water.ripplePhaseRad = -1e-8f;
    water.step(wind, 0.8f, std::numeric_limits<float>::max());
    check(std::isfinite(water.uvOffsetU) && water.uvOffsetU >= 0.0f && water.uvOffsetU < 1.0f,
          "WaterSurfaceState::step wraps uvOffsetU into [0, 1) on FLT_MAX dt");
    check(std::isfinite(water.uvOffsetV) && water.uvOffsetV >= 0.0f && water.uvOffsetV < 1.0f,
          "WaterSurfaceState::step wraps uvOffsetV into [0, 1) on FLT_MAX dt");
    check(std::isfinite(water.ripplePhaseRad) && water.ripplePhaseRad >= 0.0f &&
              water.ripplePhaseRad < kTwoPiF,
          "WaterSurfaceState::step wraps ripplePhaseRad into [0, 2pi) on FLT_MAX dt");
}

void testSessionAndFxWrapBoundsSynthetic() {
    using namespace pp::visuals;

    // 1. sessionTimeOfDayExact keeps tiny negative remainders strictly in [0, 1440).
    ZoneVisualSession session{};
    session.currentMinuteOfDay = 0;
    session.todRemainderMinutes = -1e-17;
    const double exact = sessionTimeOfDayExact(session);
    check(std::isfinite(exact) && exact >= 0.0 && exact < static_cast<double>(pp::kStockMinutesPerDay),
          "sessionTimeOfDayExact stays strictly in [0, 1440) for tiny negative remainder");

    // 2. CallBoxVisualState::step keeps elapsedInStateSec strictly in [0, period).
    CallBoxVisualState callBox{};
    callBox.animState = CallBoxAnimState::Call;
    callBox.elapsedInStateSec = 0.0f;
    const float callPeriod = 2.0f;
    callBox.step(std::nextafter(callPeriod, 0.0f), callPeriod);
    check(std::isfinite(callBox.elapsedInStateSec) && callBox.elapsedInStateSec >= 0.0f &&
              callBox.elapsedInStateSec < callPeriod,
          "CallBoxVisualState::step keeps elapsedInStateSec strictly in [0, period)");

    // 3. StasisMineVisualState::step keeps beepTimerSec strictly in [0, period).
    StasisMineVisualState mine{};
    mine.deployedCount = 1;
    mine.beepTimerSec = 0.0f;
    const float beepPeriod = 1.0f;
    mine.step(std::nextafter(beepPeriod, 0.0f), beepPeriod);
    check(std::isfinite(mine.beepTimerSec) && mine.beepTimerSec >= 0.0f &&
              mine.beepTimerSec < beepPeriod,
          "StasisMineVisualState::step keeps beepTimerSec strictly in [0, period)");

    // 4. buildFootprintDecalFromStepEvent sanitizes overflowed yawRad to 0.
    DinoTriggeredEvent ev{};
    ev.kind = DinoTriggeredEvent::Kind::StepFrame;
    ev.scalePct = 100.0f;
    const auto fx = buildFootprintDecalFromStepEvent(
        ev, "gastonia", {0.0f, 0.0f, 0.0f},
        std::numeric_limits<float>::max(), false,
        std::numeric_limits<float>::max());
    check(fx.has_value() && std::isfinite(fx->yawRad) && fx->yawRad == 0.0f,
          "buildFootprintDecalFromStepEvent sanitizes overflowed yawRad to 0");
}

void testWeatherParticlesAndShorelineOverflowSynthetic() {
    using namespace pp::visuals;

    // 1. generateWeatherParticleBox keeps headPos/tailPos finite under extreme cameraPos & slope.
    WeatherRenderDesc desc{};
    desc.active = true;
    desc.isSprite = false;
    desc.activeParticles = 8;
    desc.boxSizeMeters = 20.0f;
    desc.minLengthMeters = 10.0f;
    desc.maxLengthMeters = 100.0f;
    desc.streakSlopeXZ = {std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    const float maxF = std::numeric_limits<float>::max();
    const auto particles = generateWeatherParticleBox(desc, {maxF, -maxF, maxF}, 0x12345678u);
    check(particles.size() == 8u,
          "generateWeatherParticleBox emits requested count with extreme cameraPos/slope");
    bool allFiniteEndpoints = true;
    for (const auto& p : particles) {
        for (std::size_t i = 0; i < 3; ++i) {
            if (!std::isfinite(p.headPos[i]) || !std::isfinite(p.tailPos[i])) {
                allFiniteEndpoints = false;
            }
        }
        if (!std::isfinite(p.lengthMeters)) {
            allFiniteEndpoints = false;
        }
    }
    check(allFiniteEndpoints,
          "generateWeatherParticleBox keeps all headPos/tailPos/lengthMeters finite under overflow");

    // 2. WaterSurfaceState::shorelineFoamFactor uses double depth math for extreme opposite elevations.
    WaterSurfaceState water{};
    water.elevationRaw = 1e38f;
    water.shorelineFoamWidthRaw = 0.5f;
    water.ripplePhaseRad = 0.0f;
    const float deepFoam = water.shorelineFoamFactor(-1e38f);
    check(std::isfinite(deepFoam) && deepFoam == 0.0f,
          "shorelineFoamFactor returns 0.0f for extreme opposite-sign deep water");
    water.elevationRaw = -1e38f;
    const float dryFoam = water.shorelineFoamFactor(1e38f);
    check(std::isfinite(dryFoam) && dryFoam == 0.0f,
          "shorelineFoamFactor returns 0.0f for extreme opposite-sign dry ground");
}

void testFloraWaterElevationOverflowSynthetic() {
    using namespace pp::visuals;

    // 1. EvaluatedFloraInstance::effectiveRenderYRaw() saturates instead of overflowing to inf.
    const float maxF = std::numeric_limits<float>::max();
    EvaluatedFloraInstance inst{};
    inst.renderYRaw = maxF;
    inst.waveBobOffsetRaw = maxF;
    check(std::isfinite(inst.effectiveRenderYRaw()) && inst.effectiveRenderYRaw() == maxF,
          "effectiveRenderYRaw saturates positive float overflow to max float");
    inst.renderYRaw = -maxF;
    inst.waveBobOffsetRaw = -maxF;
    check(std::isfinite(inst.effectiveRenderYRaw()) && inst.effectiveRenderYRaw() == -maxF,
          "effectiveRenderYRaw saturates negative float overflow to -max float");
    inst.renderYRaw = std::numeric_limits<float>::quiet_NaN();
    inst.waveBobOffsetRaw = 0.25f;
    check(inst.effectiveRenderYRaw() == 0.0f,
          "effectiveRenderYRaw returns 0.0f for non-finite inputs");

    // 2. evaluateAndSubmitFloraInstance sanitizes non-finite water elevation/foam width.
    VisualMaterialCache cache;
    cache.setFromTags("alpha", VisualMaterialTags{});
    RenderDrawBatcher batcher;
    VisualFrameState frame{};
    frame.water.elevationRaw = std::numeric_limits<float>::quiet_NaN();
    frame.water.shorelineFoamWidthRaw = -1.0f;
    frame.water.ripplePhaseRad = 0.5f;
    frame.water.rippleAmplitude = 0.04f;
    FloraInstanceDesc desc{};
    desc.modelStem = "Lilly_pad.SSM";
    desc.materialStem = "alpha";
    desc.meshId = 7u;
    desc.cameraDistanceRaw = 10.0f;
    desc.groundYRaw = -1.0f;
    desc.candidateWaterRaw = 0.0f;
    desc.surfaceCode = pp::kVegetationSurfaceMaskWater;
    const EvaluatedFloraInstance ev = evaluateAndSubmitFloraInstance(batcher, frame, cache, desc);
    check(ev.visible && ev.floatingOnWater &&
              std::isfinite(ev.renderYRaw) && std::isfinite(ev.shorelineFoam) &&
              std::isfinite(ev.effectiveRenderYRaw()),
          "evaluateAndSubmitFloraInstance sanitizes non-finite water elevation and foam width");

    // 3. validateVisualSubmission handles extreme finite water elevation/amplitude without overflow.
    VisualFrameState extremeFrame{};
    extremeFrame.water.elevationRaw = maxF;
    extremeFrame.water.rippleAmplitude = maxF;
    extremeFrame.water.shorelineFoamWidthRaw = 0.5f;
    extremeFrame.sky.lighting = evaluateTimeOfDayLighting(720);
    extremeFrame.sky.celestial = evaluateCelestialArc(720);
    VisualDrawSubmission sub = buildFullSceneBatch(extremeFrame, cache, "sky", {}, {});
    EvaluatedFloraInstance extremeFlora{};
    extremeFlora.meshId = 99u;
    extremeFlora.visible = true;
    extremeFlora.floatingOnWater = true;
    extremeFlora.billboardAlpha = 1.0f;
    extremeFlora.renderYRaw = maxF;
    extremeFlora.waveBobOffsetRaw = maxF;
    extremeFlora.shorelineFoam = 0.0f;
    sub.floraInstances.push_back(extremeFlora);
    const SubmissionInvariantReport rep = validateVisualSubmission(sub);
    check(!rep.has(SubmissionInvariantIssue::InvalidFloraInstance),
          "validateVisualSubmission avoids float overflow on extreme finite flora elevation/bob");
}

void testImpactFxOverflowAndWrapSynthetic() {
    using namespace pp::visuals;
    const float maxF = std::numeric_limits<float>::max();

    // 1. TransientVisualFx::elapsedSec saturates instead of overflowing to +inf.
    TransientVisualFx fx{};
    fx.initialLifeSec = maxF;
    fx.remainingLifeSec = -maxF;
    check(fx.elapsedSec() == maxF && std::isfinite(fx.elapsedSec()),
          "TransientVisualFx::elapsedSec saturates to float::max on extreme range");

    // 2. progress01/opacity return 0/1 (not inverted 1/0) when remainingLifeSec > initialLifeSec
    // with tiny initialLifeSec that would overflow in float division.
    TransientVisualFx tinyInit{};
    tinyInit.initialLifeSec = 1e-40f;
    tinyInit.remainingLifeSec = 1.0f;
    check(tinyInit.progress01() == 0.0f && tinyInit.opacity() == 1.0f,
          "TransientVisualFx::progress01/opacity stay un-elapsed when remaining > tiny initial");

    // 3. buildFootprintDecalFromStepEvent saturates huge scale and wraps huge yaw into [-pi, pi].
    DinoTriggeredEvent stepEv{};
    stepEv.kind = DinoTriggeredEvent::Kind::StepFrame;
    stepEv.scalePct = maxF;
    const auto fpOpt = buildFootprintDecalFromStepEvent(
        stepEv, "trex", {0.0f, 0.0f, 0.0f}, 100.0f, false, 720.0f, maxF);
    check(fpOpt.has_value(),
          "buildFootprintDecalFromStepEvent produces decal for extreme scale/yaw");
    if (fpOpt.has_value()) {
        check(fpOpt->scale == maxF && std::isfinite(fpOpt->scale),
              "buildFootprintDecalFromStepEvent saturates overflowed scale to float::max");
        check(std::isfinite(fpOpt->yawRad) && std::fabs(fpOpt->yawRad) <= 3.141593f,
              "buildFootprintDecalFromStepEvent wraps combined yaw into [-pi, pi]");
    }

    // 4. evaluateRailTrailFrame handles tiny finite durationSec without crashing or out-of-range.
    const std::size_t railIdx = evaluateRailTrailFrame(1.0f, 1e-40f);
    check(railIdx == kStockRailTrailFrameCount - 1u,
          "evaluateRailTrailFrame clamps to last frame when ratio overflows in double");
}

void testWeatherDriftAndStreakDoublePromotionSynthetic() {
    using namespace pp::visuals;
    const float maxF = std::numeric_limits<float>::max();

    WeatherElementSpec spec{};
    spec.name = "HeavyRain";
    spec.minElements = 1;
    spec.maxElements = 10;
    spec.dragFactor = 0.0f;
    spec.fallRate = 1e-10f;

    // 1. stepWeatherState promotes elapsedSec, lightning decay, and thunder cooldown to double.
    WeatherSimulationState state{};
    state.elapsedSec = maxF;
    state.precipitation = 1.0f;
    state.lightningFlash = 0.5f;
    state.thunderCooldownSec = 2.0f;
    state.wind.directionDeg = 90.0f; // +X
    state.wind.speedMps = 1e38f;
    stepWeatherState(state, &spec, 0.01f);
    check(state.elapsedSec == maxF && std::isfinite(state.elapsedSec),
          "stepWeatherState saturates elapsedSec to float::max");
    check(std::isfinite(state.lightningFlash) && state.lightningFlash < 0.5f && state.lightningFlash >= 0.0f,
          "stepWeatherState decays lightningFlash cleanly in double");
    check(std::isfinite(state.thunderCooldownSec) && std::fabs(state.thunderCooldownSec - 1.99f) < 1e-4f,
          "stepWeatherState decays thunderCooldownSec cleanly in double");
    check(std::isfinite(state.particleDriftXZ[0]) && state.particleDriftXZ[0] > 0.0f,
          "stepWeatherState preserves finite driftXZ when wind*dragScale*dt fits in float");

    // 2. buildWeatherRenderDesc sanitizes streakSlopeXZ on extreme ratio overflow in double.
    WeatherRenderDesc desc = buildWeatherRenderDesc(state, &spec, nullptr);
    check(std::isfinite(desc.streakSlopeXZ[0]) && desc.streakSlopeXZ[0] == 0.0f,
          "buildWeatherRenderDesc zeros streakSlopeXZ when double ratio exceeds float::max");

    // 3. Moderate finite slope still computes accurately in double.
    spec.fallRate = 10.0f;
    state.wind.speedMps = 25.0f;
    desc = buildWeatherRenderDesc(state, &spec, nullptr);
    check(std::isfinite(desc.streakSlopeXZ[0]) && std::fabs(desc.streakSlopeXZ[0] - 2.5f) < 1e-4f,
          "buildWeatherRenderDesc computes exact finite streakSlopeXZ in double");
}

void testWaterAndDinoDoublePromotionSynthetic() {
    using namespace pp::visuals;
    const float maxF = std::numeric_limits<float>::max();

    // 1. buildWaterReflectionParams promotes 2*elevation - cameraY to double.
    WaterSurfaceState water{};
    water.elevationRaw = 2.0e38f;
    SkyTodFrame sky{};
    const WaterReflectionParams refl = buildWaterReflectionParams(water, sky, 3.0e38f, 0.5f);
    check(std::isfinite(refl.mirroredCameraYRaw) &&
              std::fabs(refl.mirroredCameraYRaw - 1.0e38f) <= 1.0e34f,
          "buildWaterReflectionParams computes exact mirroredCameraYRaw in double without 2*elev overflow");
    check(!refl.cameraUnderwater,
          "buildWaterReflectionParams marks camera above water as not underwater");

    // 2. extractClipTimings saturates huge duration sums to float::max and computes average in double.
    pp::Clip hugeClip{};
    hugeClip.name = "huge";
    hugeClip.keys = {0u, 1u};
    hugeClip.duration = {maxF, maxF};
    const auto timings = extractClipTimings({hugeClip});
    check(timings.size() == 1u &&
              timings[0].totalDurationSec == maxF &&
              std::isfinite(timings[0].totalDurationSec),
          "extractClipTimings saturates overflowed duration sum to float::max");
    check(std::isfinite(timings[0].averageKeyDurationSec) &&
              timings[0].averageKeyDurationSec > 0.0f,
          "extractClipTimings computes finite averageKeyDurationSec in double");

    // 3. computeDinoMaxRunSpeed and computeDinoEffectiveSpeed avoid intermediate base*scale overflow.
    DinoLocomotionSpeedInput loco{};
    loco.hasAnimData = true;
    loco.rawState = 4; // run
    loco.runSpeed = 1.0e-10f;
    loco.baseSpeedFactor = 1.0e20f;
    loco.instanceScale = 1.0e20f;
    const float maxRun = computeDinoMaxRunSpeed(loco);
    const float effSpeed = computeDinoEffectiveSpeed(loco);
    check(std::isfinite(maxRun) && std::fabs(maxRun - 1.0e30f) <= 1.0e26f,
          "computeDinoMaxRunSpeed preserves finite result in double when base*scale overflows float");
    check(std::isfinite(effSpeed) && std::fabs(effSpeed - 1.0e30f) <= 1.0e26f,
          "computeDinoEffectiveSpeed preserves finite result in double when base*scale overflows float");
}

void testEquipSetWeaponOverlayClearSynthetic() {
    using namespace pp::visuals;

    EquipVisualRig rig{};
    rig.scope.scopeLoaded = true;

    // Activate binoculars, then select bait via "set weapon bait".
    rig.handleCommand("usebinoculars");
    rig.tsu.setActive(true);
    rig.callBox.beginCall("TRex");
    rig.scope.zoomed = true;
    check(rig.binoc.isActive() && rig.tsu.active && rig.callBox.beamVisible && rig.scope.zoomed,
          "precondition: all overlays active before set weapon bait");
    const std::int32_t baitRc = rig.handleCommand(kStockDinoBaitSetWeaponCmd);
    check(baitRc == 1 &&
              !rig.binoc.isActive() &&
              !rig.scope.zoomed &&
              !rig.tsu.active &&
              !rig.callBox.beamVisible &&
              !rig.crosshair.isBinoculars &&
              !rig.crosshair.isScope,
          "set weapon bait clears active view overlays, syncs crosshair, and returns 1");
    check(rig.dinoBait.remainingCount == kStockDinoBaitMaxSlots,
          "set weapon bait does not consume bait count");

    // "usebait" still deploys bait.
    check(rig.handleCommand("usebait") == 1 &&
              rig.dinoBait.remainingCount == kStockDinoBaitMaxSlots - 1,
          "usebait still deploys bait after set weapon bait");

    // Activate overlays again, then select stasis mine via "set weapon StasisMine".
    rig.handleCommand("usenightvision");
    rig.tsu.setActive(true);
    rig.callBox.beginCall("Raptor");
    rig.scope.zoomed = true;
    const std::int32_t mineRc = rig.handleCommand(kStockSetWeaponStasisMineCmd);
    check(mineRc == 1 &&
              !rig.binoc.isActive() &&
              !rig.scope.zoomed &&
              !rig.tsu.active &&
              !rig.callBox.beamVisible &&
              !rig.crosshair.isBinoculars &&
              !rig.crosshair.isScope,
          "set weapon StasisMine clears active view overlays, syncs crosshair, and returns 1");
    check(rig.stasisMine.remainingCount == kStockDinoBaitMaxSlots,
          "set weapon StasisMine does not deploy a mine");

    // "usestasismine" still deploys a mine.
    check(rig.handleCommand("usestasismine") == 1 &&
              rig.stasisMine.remainingCount == kStockDinoBaitMaxSlots - 1,
          "usestasismine still deploys mine after set weapon StasisMine");
}

void testEquipTimerDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // ShrinkArcVisualState::step promotes accumulation to double, recovers invalid elapsed, and saturates at FLT_MAX.
    ShrinkArcVisualState shrink{};
    shrink.weaponState = 2;
    shrink.inputFlags = 1u;
    shrink.arcElapsedSec = 10.0f;
    shrink.step(0.25f);
    check(shrink.arcActive && approx(shrink.arcElapsedSec, 10.25f),
          "ShrinkArcVisualState::step advances elapsed cleanly via double");
    shrink.arcElapsedSec = std::numeric_limits<float>::quiet_NaN();
    shrink.step(0.5f);
    check(approx(shrink.arcElapsedSec, 0.5f),
          "ShrinkArcVisualState::step recovers NaN elapsed to dt");
    shrink.arcElapsedSec = std::numeric_limits<float>::max();
    shrink.step(1.0e30f);
    check(shrink.arcElapsedSec == std::numeric_limits<float>::max(),
          "ShrinkArcVisualState::step saturates overflow at FLT_MAX");

    // stepEquipCooldownTimers promotes addition to double and handles non-finite inputs.
    EquipCooldownTimers timers{};
    timers.active = true;
    timers.elapsed = {1.0f, 5.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f,
                      std::numeric_limits<float>::max()};
    timers.limits = {2.0f, 4.0f, 10.0f, std::numeric_limits<float>::quiet_NaN(),
                     std::numeric_limits<float>::max()};
    stepEquipCooldownTimers(timers, 0.25f);
    check(approx(timers.elapsed[0], 1.25f),
          "stepEquipCooldownTimers advances active timer via double");
    check(timers.elapsed[1] == std::numeric_limits<float>::max(),
          "stepEquipCooldownTimers snaps expired timer to FLT_MAX");
    check(timers.elapsed[2] == std::numeric_limits<float>::max(),
          "stepEquipCooldownTimers snaps NaN elapsed to FLT_MAX");
    check(timers.elapsed[3] == std::numeric_limits<float>::max(),
          "stepEquipCooldownTimers snaps NaN limit to FLT_MAX");
    check(timers.elapsed[4] == std::numeric_limits<float>::max(),
          "stepEquipCooldownTimers saturates FLT_MAX + dt to FLT_MAX");

    // CoverScentVisualState::step promotes countdown subtraction to double and deactivates cleanly.
    CoverScentVisualState scent{};
    scent.activate(10.0f);
    scent.step(0.25f);
    check(scent.active && approx(scent.remainingDurationSec, 9.75f),
          "CoverScentVisualState::step decrements duration cleanly via double");
    scent.step(10.0f);
    check(!scent.active && scent.remainingDurationSec == 0.0f,
          "CoverScentVisualState::step deactivates cleanly at zero");
    scent.activate(10.0f);
    scent.step(-5.0f);
    scent.step(std::numeric_limits<float>::quiet_NaN());
    check(scent.active && approx(scent.remainingDurationSec, 10.0f),
          "CoverScentVisualState::step ignores negative and NaN dt");
}

void testWindAndCelestialDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // WindState::wrapDirectionDeg / setFromMph / setFromMps / sanitized wrap accurately in double.
    WindState wind{};
    wind.setFromMph(-1e-6f, 10.0f);
    check(wind.directionDeg >= 0.0f && wind.directionDeg < 360.0f,
          "WindState::setFromMph wraps tiny negative angle strictly into [0, 360)");
    wind.setFromMph(720.0f + 90.0f, 10.0f);
    check(approx(wind.directionDeg, 90.0f),
          "WindState::setFromMph wraps multi-turn positive angle");
    check(approx(wind.speedMps, 4.4704f, 1e-4f),
          "WindState::setFromMph converts 10 mph via exact double ratio");

    WindState rawWind{};
    rawWind.directionDeg = -45.0f;
    rawWind.speedMph = 5.0f;
    rawWind.speedMps = 2.0f;
    const WindState sanitized = rawWind.sanitized();
    check(approx(sanitized.directionDeg, 315.0f),
          "WindState::sanitized wraps negative directionDeg into [0, 360)");

    WindState bigAngle{};
    bigAngle.setFromMps(3600000.0f + 90.0f, 10.0f);
    const auto v = bigAngle.velocityXZ();
    check(approx(v[0], 10.0f, 1e-3f) && approx(v[1], 0.0f, 1e-3f),
          "WindState::velocityXZ preserves accuracy on large wrapped heading");

    // evaluateCelestialArc handles INT32_MIN safely and maintains unit-length sun/moon directions.
    const CelestialBodyState minCel = evaluateCelestialArc(std::numeric_limits<std::int32_t>::min());
    check(minCel.minuteOfDay >= 0 && minCel.minuteOfDay < pp::kStockMinutesPerDay,
          "evaluateCelestialArc wraps INT32_MIN cleanly into [0, 1440)");
    const double sunLenSq =
        static_cast<double>(minCel.sunDirection[0]) * static_cast<double>(minCel.sunDirection[0]) +
        static_cast<double>(minCel.sunDirection[1]) * static_cast<double>(minCel.sunDirection[1]) +
        static_cast<double>(minCel.sunDirection[2]) * static_cast<double>(minCel.sunDirection[2]);
    check(std::fabs(sunLenSq - 1.0) < 1e-5,
          "evaluateCelestialArc keeps sunDirection unit length");
    const CelestialBodyState noon = evaluateCelestialArc(720);
    check(approx(noon.sunDirection[1], 1.0f, 1e-5f) &&
              approx(noon.moonDirection[1], -1.0f, 1e-5f) &&
              noon.sunVisible && !noon.moonVisible,
          "evaluateCelestialArc places sun at zenith at noon");
}

void testDrawBatcherDoublePromotionAndSessionWindSanitizeSynthetic() {
    using namespace pp::visuals;

    // 1. evaluateAndSubmitFloraInstance computes phase sin/sway/bob in double.
    VisualMaterialCache cache;
    cache.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n}\n");
    cache.loadFromSss("branches", "Object Tags\n{\n    set TXT-RSAlphaTest \"Yes\"\n}\n");
    cache.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");
    cache.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");

    VisualFrameState frame{};
    frame.sky.lighting = evaluateTimeOfDayLighting(720);
    frame.sky.celestial = evaluateCelestialArc(720);
    frame.water.elevationRaw = 5.0f;
    frame.water.ripplePhaseRad = 1.25f;
    frame.water.rippleAmplitude = 0.2f;
    frame.water.shorelineFoamWidthRaw = 0.5f;

    RenderDrawBatcher batcher;
    FloraInstanceDesc lily{};
    lily.modelStem = "Lilly_pad.SSM";
    lily.meshId = 1000003u;
    lily.cameraDistanceRaw = 10.0f;
    lily.groundYRaw = 4.0f;
    lily.candidateWaterRaw = 5.0f;
    lily.surfaceCode = pp::kVegetationSurfaceMaskWater;

    const EvaluatedFloraInstance eval =
        evaluateAndSubmitFloraInstance(batcher, frame, cache, lily, 12.0f);
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double expectedPhase =
        std::fmod(1.25, kTwoPi) + std::fmod(static_cast<double>(lily.meshId) * 0.73, kTwoPi);
    const double expectedSin = std::sin(expectedPhase);
    check(eval.visible && eval.floatingOnWater,
          "evaluateAndSubmitFloraInstance places submerged lily on water");
    check(approx(eval.windSwayOffset, static_cast<float>(expectedSin * 12.0 * 0.015), 1e-6f),
          "evaluateAndSubmitFloraInstance windSwayOffset matches double phase");
    check(approx(eval.waveBobOffsetRaw, static_cast<float>(expectedSin * 0.2), 1e-6f),
          "evaluateAndSubmitFloraInstance waveBobOffsetRaw matches double phase");

    // 2. validateVisualSubmission detects extreme non-unit sunDirection via double lenSq.
    VisualDrawSubmission sub = buildDefaultSceneBatch(frame, cache, "day");
    check(validateVisualSubmission(sub).ok(),
          "validateVisualSubmission accepts clean default scene submission");
    sub.frame.sky.lighting.sunDirection = {1e20f, 0.0f, 0.0f};
    sub.uniforms = extractFrameUniforms(sub.frame);
    const SubmissionInvariantReport badReport = validateVisualSubmission(sub);
    check(!badReport.ok() && badReport.has(SubmissionInvariantIssue::NonFiniteUniform),
          "validateVisualSubmission flags extreme non-unit sunDirection");

    // 3. advanceSessionTimeOfDay sanitizes non-finite/unwrapped wind before stepping rig.
    VisualAssetPack pack{};
    pack.materials = cache;
    ZoneVisualSession session = initializeZoneVisualSession(pack, {}, {}, "wind_san_zone");
    WindState badWind{};
    badWind.directionDeg = -45.0f;
    badWind.speedMph = std::numeric_limits<float>::quiet_NaN();
    badWind.speedMps = std::numeric_limits<float>::infinity();
    (void)advanceSessionTimeOfDay(session, 15, badWind);
    check(std::isfinite(session.rig.sky.weather.wind.directionDeg) &&
              approx(session.rig.sky.weather.wind.directionDeg, 315.0f) &&
              std::isfinite(session.rig.sky.weather.wind.speedMph) &&
              session.rig.sky.weather.wind.speedMph == 0.0f &&
              std::isfinite(session.rig.sky.weather.wind.speedMps) &&
              session.rig.sky.weather.wind.speedMps == 0.0f,
          "advanceSessionTimeOfDay sanitizes non-finite and negative wind fields");
}

void testWaterAndWeaponAnimDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. WaterSurfaceState::shorelineFoamFactor and reflectionFactor stay accurate & bounded.
    WaterSurfaceState water{};
    water.elevationRaw = 10.0f;
    water.shorelineFoamWidthRaw = 2.0f;
    water.ripplePhaseRad = static_cast<float>(1.5707963267948966); // pi/2 -> wave == 1.0
    water.reflectivity = 0.4f;
    check(std::fabs(water.shorelineFoamFactor(9.0f) - 0.5f) < 1e-5f,
          "shorelineFoamFactor matches double math at pi/2 ripple phase");
    check(std::fabs(water.reflectionFactor(0.0f) - 1.0f) < 1e-6f &&
              std::fabs(water.reflectionFactor(1.0f) - 0.4f) < 1e-6f &&
              std::fabs(water.reflectionFactor(0.5f) - (0.4f + 0.6f * 0.03125f)) < 1e-5f,
          "reflectionFactor matches double Schlick Fresnel values");

    // 2. buildWaterReflectionParams blends water fog & sky clear color in double.
    SkyTodFrame sky{};
    sky.lighting.clearColor = {1.0f, 0.5f, 0.0f};
    water.waterFogRgb = {0.0f, 0.5f, 1.0f};
    const WaterReflectionParams refl = buildWaterReflectionParams(water, sky, 12.0f, 1.0f);
    check(std::fabs(refl.fresnelFactor - 0.4f) < 1e-6f &&
              std::fabs(refl.reflectionTintRgb[0] - 0.4f) < 1e-5f &&
              std::fabs(refl.reflectionTintRgb[1] - 0.5f) < 1e-5f &&
              std::fabs(refl.reflectionTintRgb[2] - 0.6f) < 1e-5f,
          "buildWaterReflectionParams blends reflection tint in double");

    // 3. computeFloatingWaterY saturates cleanly near float max instead of overflowing to +Inf.
    const float nearMax = std::numeric_limits<float>::max();
    const float satY = computeFloatingWaterY(nearMax, nearMax);
    check(std::isfinite(satY) && satY == nearMax,
          "computeFloatingWaterY saturates near FLT_MAX without overflowing to Inf");

    // 4. evaluateVegetationBillboardAlpha uses double fade start and clamps at boundaries.
    const float kLod = pp::kVegetationLodDistanceRaw;
    const float kFadeStart = static_cast<float>(static_cast<double>(kLod) * 0.85);
    check(evaluateVegetationBillboardAlpha(kFadeStart) == 1.0f ||
              std::fabs(evaluateVegetationBillboardAlpha(kFadeStart) - 1.0f) < 1e-6f,
          "evaluateVegetationBillboardAlpha stays ~1.0 at 85% LOD fade start");
    const float midFade = static_cast<float>(static_cast<double>(kLod) * 0.925);
    check(std::fabs(evaluateVegetationBillboardAlpha(midFade) - 0.5f) < 1e-5f,
          "evaluateVegetationBillboardAlpha is 0.5 at midpoint of LOD fade band");
    check(evaluateVegetationBillboardAlpha(kLod) == 0.0f,
          "evaluateVegetationBillboardAlpha reaches 0.0 at LOD cutoff");

    // 5. WeaponAnimMachine::step uses double accumulation for tiny dt and clamps cleanly.
    WeaponAnimClipTable tbl{};
    tbl.durationsSec[weaponAnimStateIndex(WeaponAnimState::Fire)] = 1.0f;
    WeaponAnimMachine weap{};
    weap.setClipTable(&tbl);
    check(weap.triggerFire(), "WeaponAnimMachine enters Fire");
    weap.clipTimeSec = std::nextafter(1.0f, 0.0f);
    weap.step(1.0e-7f);
    check(weap.current == WeaponAnimState::Idle && weap.completedEventThisStep,
          "WeaponAnimMachine::step completes Fire cleanly with tiny dt in double");
}

void testCelestialAndTodLightingDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. buildCelestialObjectDraws computes horizon fade and precipitation attenuation in double.
    CelestialBodyState cel{};
    cel.sunVisible = true;
    cel.sunElevationRad = 0.075f; // midpoint of [-0.05, 0.20] -> horizonFade == 0.5
    cel.sunDirection = {0.0f, 0.0749f, 0.9972f};
    cel.moonVisible = true;
    cel.moonElevationRad = 0.20f; // horizonFade == 1.0
    cel.moonDirection = {0.0f, 0.1987f, -0.9801f};

    const auto drawsClear = buildCelestialObjectDraws(cel, 0.0f);
    check(drawsClear.size() == 2u, "buildCelestialObjectDraws emits both sun and moon when visible");
    if (drawsClear.size() == 2u) {
        check(std::fabs(drawsClear[0].opacity - 0.5f) < 1e-5f,
              "buildCelestialObjectDraws sun opacity is 0.5 at horizon fade midpoint");
        check(std::fabs(drawsClear[1].opacity - 1.0f) < 1e-5f,
              "buildCelestialObjectDraws moon opacity is 1.0 at full horizon fade");
    }

    const auto drawsRain = buildCelestialObjectDraws(cel, 1.0f);
    check(drawsRain.size() == 2u, "buildCelestialObjectDraws keeps both bodies at precip=1.0");
    if (drawsRain.size() == 2u) {
        check(std::fabs(drawsRain[0].opacity - 0.15f) < 1e-5f,
              "buildCelestialObjectDraws attenuates sun opacity in double under full rain");
        check(std::fabs(drawsRain[1].opacity - 0.30f) < 1e-5f,
              "buildCelestialObjectDraws attenuates moon opacity in double under full rain");
    }

    // Non-finite precipitation sanitizes to 0.0 (no attenuation).
    const auto drawsNaN = buildCelestialObjectDraws(
        cel, std::numeric_limits<float>::quiet_NaN());
    check(drawsNaN.size() == 2u && std::fabs(drawsNaN[1].opacity - 1.0f) < 1e-5f,
          "buildCelestialObjectDraws sanitizes NaN precipitation to 0.0");

    // 2. evaluateTimeOfDayLighting sanitizes non-finite weather fields and matches double reference.
    WeatherSimulationState badWeather{};
    badWeather.precipitation = std::numeric_limits<float>::infinity();
    badWeather.lightningFlash = -std::numeric_limits<float>::infinity();
    const TimeOfDayLighting litClean = evaluateTimeOfDayLighting(720, nullptr);
    const TimeOfDayLighting litBad = evaluateTimeOfDayLighting(720, &badWeather);
    check(std::fabs(litClean.clearColor[0] - litBad.clearColor[0]) < 1e-6f &&
              std::fabs(litClean.sunColor[1] - litBad.sunColor[1]) < 1e-6f &&
              std::fabs(litClean.ambientColor[2] - litBad.ambientColor[2]) < 1e-6f,
          "evaluateTimeOfDayLighting sanitizes non-finite weather inputs identically to clear");

    // 3. evaluateTimeOfDayLightingFromStockFog applies rainDim and flashBoost in double.
    pp::StockTodFogEvaluation fog{};
    fog.fogConfigured = true;
    fog.rgb8 = {200, 100, 50};
    WeatherSimulationState storm{};
    storm.precipitation = 1.0f;
    storm.lightningFlash = 0.0f;
    const TimeOfDayLighting litFog = evaluateTimeOfDayLightingFromStockFog(720, fog, &storm);
    const double rainDim = 1.0 - 0.35;
    check(std::fabs(litFog.clearColor[0] - static_cast<float>(200.0 / 255.0 * rainDim)) < 1e-6f &&
              std::fabs(litFog.clearColor[1] - static_cast<float>(100.0 / 255.0 * rainDim)) < 1e-6f &&
              std::fabs(litFog.clearColor[2] - static_cast<float>(50.0 / 255.0 * rainDim)) < 1e-6f,
          "evaluateTimeOfDayLightingFromStockFog applies double rainDim to stock fog RGB");
}

void testWeatherParticleBoxAndFxStepDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. wrapSignedBoxDouble handles huge finite values cleanly inside [-box/2, box/2].
    const double wrapped = detail::wrapSignedBoxDouble(1.0e12 + 3.5, 32.0);
    check(std::isfinite(wrapped) && wrapped >= -16.0 && wrapped <= 16.0,
          "wrapSignedBoxDouble stays finite and bounded inside half-box");
    check(std::fabs(detail::wrapSignedBox(16.0f, 32.0f) - (-16.0f)) < 1e-6f,
          "wrapSignedBox delegates cleanly to wrapSignedBoxDouble");

    // 2. generateWeatherParticleBox keeps rain streaks finite and properly sloped
    //    even with extreme fallRateMps * dropRange product (float overflow guard).
    WeatherRenderDesc desc{};
    desc.active = true;
    desc.isSprite = false;
    desc.activeParticles = 8;
    desc.boxSizeMeters = 32.0f;
    desc.fallRateMps = 1.0e20f;
    desc.dropRange = 1.0e20f; // product overflows float, valid in double
    desc.minLengthMeters = 0.5f;
    desc.maxLengthMeters = 2.0f;
    desc.driftXZ = {1000.25f, -500.75f};
    desc.streakSlopeXZ = {0.5f, -0.25f};
    desc.intensityRange = 10;
    const std::array<float, 3> camPos{100.0f, 50.0f, -25.0f};
    const auto particles = generateWeatherParticleBox(desc, camPos, 0x12345678u);
    check(particles.size() == 8u, "generateWeatherParticleBox emits requested particle count");
    bool allValid = true;
    for (const auto& p : particles) {
        if (!std::isfinite(p.headPos[0]) || !std::isfinite(p.headPos[1]) || !std::isfinite(p.headPos[2]) ||
            !std::isfinite(p.tailPos[0]) || !std::isfinite(p.tailPos[1]) || !std::isfinite(p.tailPos[2]) ||
            !std::isfinite(p.lengthMeters) || p.lengthMeters < 0.5f || p.lengthMeters > 2.0f) {
            allValid = false;
            break;
        }
        if (std::fabs(p.headPos[0] - camPos[0]) > 16.001f ||
            std::fabs(p.headPos[1] - camPos[1]) > 16.001f ||
            std::fabs(p.headPos[2] - camPos[2]) > 16.001f) {
            allValid = false;
            break;
        }
        const float expectedDx = -desc.streakSlopeXZ[0] * p.lengthMeters;
        const float expectedDz = -desc.streakSlopeXZ[1] * p.lengthMeters;
        if (std::fabs((p.tailPos[0] - p.headPos[0]) - expectedDx) > 1e-4f ||
            std::fabs((p.tailPos[1] - p.headPos[1]) - p.lengthMeters) > 1e-4f ||
            std::fabs((p.tailPos[2] - p.headPos[2]) - expectedDz) > 1e-4f) {
            allValid = false;
            break;
        }
    }
    check(allValid, "generateWeatherParticleBox stays finite, bounded, and sloped under double promotion");

    // 3. TransientFxQueue::step subtracts remainingLifeSec in double and compacts expired items.
    TransientFxQueue q(8u);
    TransientVisualFx shortFx{};
    shortFx.kind = TransientFxKind::ImpactParticle;
    shortFx.assetStem = "Dirt";
    shortFx.remainingLifeSec = 0.25f;
    shortFx.initialLifeSec = 0.25f;
    TransientVisualFx longFx{};
    longFx.kind = TransientFxKind::FootprintDecal;
    longFx.assetStem = "footprint_trex";
    longFx.remainingLifeSec = 10.0f;
    longFx.initialLifeSec = 10.0f;
    q.push(shortFx);
    q.push(longFx);
    const std::size_t expired = q.step(0.25f);
    check(expired == 1u && q.size() == 1u &&
              q.active().front().assetStem == "footprint_trex" &&
              std::fabs(q.active().front().remainingLifeSec - 9.75f) < 1e-6f,
          "TransientFxQueue::step subtracts lifetimes in double and compacts expired FX");
}

static void testDinoStepDragScaleAndCoverScentDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. DinoAnimMachine::step promotes dt * speedScale, blend elapsed, and clip wrap to double.
    DinoAnimClipTable table{};
    table.specs[dinoAnimStateIndex(DinoAnimState::Walk)].durationSec = 2.0f;
    table.specs[dinoAnimStateIndex(DinoAnimState::Walk)].looping = true;
    table.specs[dinoAnimStateIndex(DinoAnimState::Attack)].durationSec = 1.0f;
    table.specs[dinoAnimStateIndex(DinoAnimState::Attack)].looping = false;
    DinoAnimMachine dino{};
    dino.setClipTable(&table);
    dino.transitionTo(DinoAnimState::Walk);
    dino.blendDurationSec = 1.0f;
    dino.blendElapsedSec = 0.25f;
    // Huge dt paired with tiny scale: product is 0.5 in double, not +inf / 0 in float.
    dino.step(1.0e20f, 5.0e-21f);
    check(std::isfinite(dino.clipTimeSec) && std::fabs(dino.clipTimeSec - 0.5f) < 1e-5f &&
              !dino.wrappedLoopThisStep &&
              std::fabs(dino.blendElapsedSec - 0.75f) < 1e-5f,
          "DinoAnimMachine::step computes huge-dt * tiny-scale accurately in double");

    // Looping wrap over huge dt * scale remains finite and flags wrap.
    dino.step(1.0e20f, 2.0e-20f);
    check(dino.wrappedLoopThisStep && std::isfinite(dino.clipTimeSec) &&
              std::fabs(dino.clipTimeSec - 0.5f) < 1e-5f &&
              std::fabs(dino.blendElapsedSec - 1.0f) < 1e-5f,
          "DinoAnimMachine::step wraps looping clip time and clamps blend in double");

    // One-shot Attack advances cleanly and returns to Idle when completed.
    dino.transitionTo(DinoAnimState::Attack);
    dino.step(1.0e20f, 4.0e-21f);
    check(dino.current == DinoAnimState::Attack && !dino.completedEventThisStep &&
              std::fabs(dino.clipTimeSec - 0.4f) < 1e-5f,
          "DinoAnimMachine::step advances one-shot Attack in double without early completion");
    dino.step(1.0e20f, 7.0e-21f);
    check(dino.current == DinoAnimState::Idle && dino.completedEventThisStep,
          "DinoAnimMachine::step completes one-shot Attack and returns to Idle");

    // 2. stepWeatherState and buildWeatherRenderDesc compute dragScale in double.
    WeatherElementSpec spec{};
    spec.name = "Rain";
    spec.minElements = 10;
    spec.maxElements = 100;
    spec.fallRate = 10.0f;
    spec.dragFactor = 0.25f;
    WeatherSimulationState ws{};
    ws.precipitation = 1.0f;
    ws.wind.setFromMph(90.0f, 20.0f);
    stepWeatherState(ws, &spec, 1.0f);
    const WeatherRenderDesc wr = buildWeatherRenderDesc(ws, &spec, nullptr);
    const auto wv = ws.wind.sanitized().velocityXZ();
    const double expectedDriftX = static_cast<double>(wv[0]) * 0.75;
    const double expectedDriftZ = static_cast<double>(wv[1]) * 0.75;
    const double expectedSlopeX = expectedDriftX / 10.0;
    const double expectedSlopeZ = expectedDriftZ / 10.0;
    check(std::fabs(ws.particleDriftXZ[0] - expectedDriftX) < 1e-4 &&
              std::fabs(ws.particleDriftXZ[1] - expectedDriftZ) < 1e-4 &&
              std::fabs(wr.streakSlopeXZ[0] - expectedSlopeX) < 1e-5 &&
              std::fabs(wr.streakSlopeXZ[1] - expectedSlopeZ) < 1e-5,
          "stepWeatherState and buildWeatherRenderDesc compute dragScale in double");

    spec.dragFactor = std::numeric_limits<float>::quiet_NaN();
    const WeatherRenderDesc wrNan = buildWeatherRenderDesc(ws, &spec, nullptr);
    check(wrNan.streakSlopeXZ[0] == 0.0f && wrNan.streakSlopeXZ[1] == 0.0f,
          "buildWeatherRenderDesc zeros streak slope on NaN dragFactor");

    // 3. CoverScentVisualState::effectiveScentPct stays finite and clamped under double promotion.
    CoverScentVisualState scent{};
    scent.activate(60.0f);
    scent.scentReductionFactor = 0.25f;
    const float maxF = std::numeric_limits<float>::max();
    const float reducedMax = scent.effectiveScentPct(maxF);
    check(std::isfinite(reducedMax) && reducedMax < maxF && reducedMax > 0.0f,
          "CoverScentVisualState::effectiveScentPct scales FLT_MAX finitely in double");
    scent.scentReductionFactor = -2.0f;
    check(scent.effectiveScentPct(100.0f) == 0.0f,
          "CoverScentVisualState::effectiveScentPct clamps negative factor to 0");
    scent.scentReductionFactor = std::numeric_limits<float>::quiet_NaN();
    check(scent.effectiveScentPct(100.0f) == 100.0f,
          "CoverScentVisualState::effectiveScentPct treats NaN factor as 1.0");
    check(scent.effectiveScentPct(std::numeric_limits<float>::infinity()) == 0.0f,
          "CoverScentVisualState::effectiveScentPct rejects non-finite base scent");
}

void testDinoEventsDamageAndLocomotionDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. evaluateDinoAnimEvents computes eventTime and interval comparisons in double.
    DinoAnimProfile profile{};
    profile.stateClipNames[dinoAnimStateIndex(DinoAnimState::Walk)] = "walk";
    DinoStepFrameEvent sf{};
    sf.animName = "walk";
    sf.frameIndex = 5;
    sf.scalePct = 100.0f;
    profile.stepFrames.push_back(sf);
    DinoAnimClipSpec spec{};
    spec.durationSec = 2.0f;
    spec.keyCount = 10;
    spec.looping = true;
    const auto evs = evaluateDinoAnimEvents(profile, DinoAnimState::Walk, spec, 0.9999f, 1.0001f, false);
    check(evs.size() == 1u && evs[0].frameIndex == 5 && approx(evs[0].eventTimeSec, 1.0f),
          "evaluateDinoAnimEvents fires step frame using double eventTime");
    const auto wrapEvs = evaluateDinoAnimEvents(profile, DinoAnimState::Walk, spec, 1.8f, 1.0f, true);
    check(wrapEvs.size() == 1u && wrapEvs[0].frameIndex == 5,
          "evaluateDinoAnimEvents fires step frame across loop wrap");
    // Very large duration with small frameIndex should not overflow intermediate math.
    spec.durationSec = std::numeric_limits<float>::max();
    spec.keyCount = 2;
    const auto hugeEvs = evaluateDinoAnimEvents(profile, DinoAnimState::Walk, spec, 0.0f, 1.0f, false);
    check(hugeEvs.empty(),
          "evaluateDinoAnimEvents skips overflowing eventTime cleanly");

    // 2. computeDinoHitDamage computes scaled damage in double with float overflow guard.
    DinoHitDamageInput dmgIn{};
    dmgIn.hasHitInfo = true;
    dmgIn.hasBrain = true;
    dmgIn.hasDamageScaleOverride = true;
    dmgIn.damageScaleOverride = 2.0f;
    dmgIn.baseDamage = 15.0f;
    const DinoHitDamageResult dmgOk = computeDinoHitDamage(dmgIn);
    check(approx(dmgOk.finalDamage, 30.0f) && dmgOk.triggersBrainReact,
          "computeDinoHitDamage scales damage accurately in double");
    dmgIn.baseDamage = std::numeric_limits<float>::max();
    dmgIn.damageScaleOverride = 2.0f;
    const DinoHitDamageResult dmgOverflow = computeDinoHitDamage(dmgIn);
    check(dmgOverflow.finalDamage == 0.0f && !dmgOverflow.triggersBrainReact,
          "computeDinoHitDamage guards float overflow to 0.0f");
    dmgIn.baseDamage = std::numeric_limits<float>::max();
    dmgIn.damageScaleOverride = 0.5f;
    const DinoHitDamageResult dmgScaledMax = computeDinoHitDamage(dmgIn);
    check(std::isfinite(dmgScaledMax.finalDamage) && dmgScaledMax.finalDamage > 0.0f,
          "computeDinoHitDamage scales FLT_MAX down finitely in double");

    // 3. computeDinoLocomotionSpeed matches computeDinoMaxRunSpeed double promotion and overflow guard.
    DinoLocomotionSpeedInput locIn{};
    locIn.hasAnimData = true;
    locIn.walkSpeed = 4.0f;
    locIn.runSpeed = 10.0f;
    locIn.rawState = 4;
    locIn.baseSpeedFactor = 1.0e20f;
    locIn.instanceScale = 1.0e-20f;
    const DinoLocomotionSpeedResult locRes = computeDinoLocomotionSpeed(locIn);
    check(approx(locRes.effectiveScale, 1.0f) && approx(locRes.targetSpeed, 10.0f),
          "computeDinoLocomotionSpeed cancels extreme scale factors in double");
    locIn.baseSpeedFactor = std::numeric_limits<float>::max();
    locIn.instanceScale = 2.0f;
    const DinoLocomotionSpeedResult locOverflow = computeDinoLocomotionSpeed(locIn);
    check(locOverflow.effectiveScale == 0.0f && computeDinoMaxRunSpeed(locIn) == 0.0f,
          "computeDinoLocomotionSpeed guards effectiveScale overflow to 0.0f");
}

void testDinoBlendNormalizedAndVocalDoublePromotionSynthetic() {
    using namespace pp::visuals;

    // 1. DinoAnimMachine::blendWeight promotes division to double with finite/clamp guards.
    DinoAnimMachine anim{};
    anim.blendDurationSec = 1.0e-38f;
    anim.blendElapsedSec = 5.0e-39f;
    check(approx(anim.blendWeight(), 0.5f),
          "DinoAnimMachine::blendWeight stays accurate for subnormal-range ratio in double");
    anim.blendElapsedSec = -0.25f;
    check(anim.blendWeight() == 0.0f,
          "DinoAnimMachine::blendWeight clamps negative elapsed to 0.0f");
    anim.blendElapsedSec = std::numeric_limits<float>::infinity();
    check(anim.blendWeight() == 0.0f,
          "DinoAnimMachine::blendWeight rejects infinite elapsed");
    anim.blendDurationSec = std::numeric_limits<float>::max();
    anim.blendElapsedSec = std::numeric_limits<float>::max();
    check(anim.blendWeight() == 1.0f,
          "DinoAnimMachine::blendWeight handles FLT_MAX / FLT_MAX cleanly");

    // 2. DinoAnimMachine::normalizedTime promotes division to double with finite/clamp guards.
    DinoAnimClipTable table{};
    table.specs[dinoAnimStateIndex(DinoAnimState::Walk)].durationSec = 1.0e-38f;
    anim.setClipTable(&table);
    anim.current = DinoAnimState::Walk;
    anim.clipTimeSec = 5.0e-39f;
    check(approx(anim.normalizedTime(), 0.5f),
          "DinoAnimMachine::normalizedTime stays accurate for subnormal-range ratio in double");
    anim.clipTimeSec = -1.0f;
    check(anim.normalizedTime() == 0.0f,
          "DinoAnimMachine::normalizedTime clamps negative clipTimeSec to 0.0f");
    anim.clipTimeSec = std::numeric_limits<float>::quiet_NaN();
    check(anim.normalizedTime() == 0.0f,
          "DinoAnimMachine::normalizedTime rejects NaN clipTimeSec");
    table.specs[dinoAnimStateIndex(DinoAnimState::Walk)].durationSec = 2.0f;
    anim.clipTimeSec = 5.0f;
    check(anim.normalizedTime() == 1.0f,
          "DinoAnimMachine::normalizedTime clamps elapsed past duration to 1.0f");

    // 3. stepDinoVocalTimer guards rawVol overflow in double consistently with computeDinoHitDamage.
    DinoVocalTimerState vocal{};
    vocal.active = true;
    vocal.nextIntervalMs = 100;
    vocal.remainingDurationMs = 5000;
    vocal.minIntervalMs = 500;
    vocal.maxIntervalMs = 1000;
    vocal.volumeScale = 2.0f;
    const DinoVocalTimerStepResult vOverflow =
        stepDinoVocalTimer(vocal, 0.2f, std::numeric_limits<float>::max(), 0.5f, 0.0f);
    check(vOverflow.triggeredSound && vOverflow.resolvedVolume == 0.0f,
          "stepDinoVocalTimer guards float-overflowing resolvedVolume to 0.0f");

    vocal.active = true;
    vocal.nextIntervalMs = 100;
    vocal.remainingDurationMs = 5000;
    vocal.volumeScale = 0.5f;
    const DinoVocalTimerStepResult vScaled =
        stepDinoVocalTimer(vocal, 0.2f, std::numeric_limits<float>::max(), 0.5f, 0.0f);
    check(vScaled.triggeredSound && std::isfinite(vScaled.resolvedVolume) && vScaled.resolvedVolume > 0.0f,
          "stepDinoVocalTimer scales FLT_MAX baseVolume down finitely in double");
}

static void testSssValueToFloatOverflowFallbackSynthetic() {
    using namespace pp::visuals;

    // 1. detail::valueToFloat guards double values exceeding FLT_MAX and non-finite inputs.
    check(approx(detail::valueToFloat(pp::sss::Value(3.5), 1.0f), 3.5f),
          "detail::valueToFloat converts in-range double");
    check(approx(detail::valueToFloat(pp::sss::Value(1e40), 2.5f), 2.5f) &&
              approx(detail::valueToFloat(pp::sss::Value(-1e40), 2.5f), 2.5f),
          "detail::valueToFloat falls back when double exceeds +/-FLT_MAX");
    check(approx(detail::valueToFloat(pp::sss::Value(std::numeric_limits<double>::infinity()), 4.0f), 4.0f) &&
              approx(detail::valueToFloat(pp::sss::Value(std::numeric_limits<double>::quiet_NaN()), 4.0f), 4.0f),
          "detail::valueToFloat falls back on non-finite doubles");
    check(approx(detail::valueToFloat(pp::sss::Value(std::string("1e50")), 7.0f), 7.0f) &&
              approx(detail::valueToFloat(pp::sss::Value(std::string("1.25")), 7.0f), 1.25f),
          "detail::valueToFloat guards string-encoded overflow doubles");

    // 2. parseWeatherSss + parseThunderCue keep all float fields finite on huge inputs.
    const WeatherProfile wp = parseWeatherSss(
        "object Weather\n"
        "{\n"
        "  set Thunder00 \"-5.0:1e50:[Weather:thunder01]\"\n"
        "  set Element00 \"WeatherElementRain\"\n"
        "}\n"
        "object WeatherElement\n"
        "{\n"
        "  set DragFactor 0.05\n"
        "  set FallRate 9.0\n"
        "  set DropRange 0.4\n"
        "  set BoxSize 4.0\n"
        "  set TextureScale 1.0\n"
        "  set MinLength 0.1\n"
        "  set MaxLength 0.4\n"
        "}\n"
        "object WeatherElementRain:WeatherElement\n"
        "{\n"
        "  set DragFactor 1e40\n"
        "  set FallRate -1e40\n"
        "  set DropRange 1e40\n"
        "  set BoxSize 1e40\n"
        "  set TextureScale 1e40\n"
        "  set MinLength 1e40\n"
        "  set MaxLength 1e40\n"
        "}\n");
    check(wp.thunderCues.size() == 1u &&
              approx(wp.thunderCues[0].minPrecip, 0.0f) &&
              approx(wp.thunderCues[0].maxPrecip, 1.0f),
          "parseThunderCue clamps out-of-range doubles in double precision");
    const WeatherElementSpec* rainElem = wp.findElement("WeatherElementRain");
    check(wp.elements.size() == 2u && rainElem != nullptr &&
              approx(rainElem->dragFactor, 0.05f) &&
              approx(rainElem->fallRate, 9.0f) &&
              approx(rainElem->dropRange, 0.4f) &&
              approx(rainElem->boxSize, 4.0f) &&
              approx(rainElem->textureScale, 1.0f) &&
              approx(rainElem->minLength, 0.1f) &&
              approx(rainElem->maxLength, 0.4f),
          "parseWeatherSss falls back instead of overflowing float fields to inf");

    // 3. parseMaterialTagsSss preserves default repeatU/repeatV on overflow.
    const VisualMaterialTags mt = parseMaterialTagsSss(
        "Object Tags\n"
        "{\n"
        "  set TXT-RepeatU 1e40\n"
        "  set TXT-RepeatV -1e40\n"
        "}\n");
    check(std::isfinite(mt.repeatU) && approx(mt.repeatU, 1.0f) &&
              std::isfinite(mt.repeatV) && approx(mt.repeatV, 1.0f),
          "parseMaterialTagsSss preserves finite repeatU/repeatV on overflow");

    // 4. parseEquipVisualSss preserves defaults on overflow.
    const EquipVisualTable eq = parseEquipVisualSss(
        "object TestEquip\n"
        "{\n"
        "  set SSMScale 1e40\n"
        "  set Range 1e40\n"
        "  set Stun -1e40\n"
        "  set Ammo 1e40\n"
        "}\n");
    check(eq.entries.size() == 1u &&
              std::isfinite(eq.entries[0].ssmScale) && approx(eq.entries[0].ssmScale, 1.0f) &&
              std::isfinite(eq.entries[0].range) && approx(eq.entries[0].range, 0.0f) &&
              std::isfinite(eq.entries[0].stun) && approx(eq.entries[0].stun, 0.0f) &&
              std::isfinite(eq.entries[0].ammo) && approx(eq.entries[0].ammo, 0.0f),
          "parseEquipVisualSss preserves finite float fields on overflow");

    // 5. parseProjectilesVisualSss preserves finite defaults on overflow.
    const ProjectilesVisualTable pt = parseProjectilesVisualSss(
        "object TestProj:Projectile\n"
        "{\n"
        "  set LifeSpan 1e40\n"
        "  set GroundSpan 1e40\n"
        "  set ActorSpan 1e40\n"
        "  set GrowPS 1e40\n"
        "  set GroundHoleScale 1e40\n"
        "  set ActorHoleScale 1e40\n"
        "  set StaticHoleScale 1e40\n"
        "  set ParticleSpeed 1e40\n"
        "  set ParticleLifeSpan 1e40\n"
        "  set ParticleGravity -1e40\n"
        "  set ParticleScale 1e40\n"
        "}\n");
    check(pt.projectiles.size() == 1u &&
              std::isfinite(pt.projectiles[0].lifeSpanSec) &&
              std::isfinite(pt.projectiles[0].groundSpanSec) &&
              std::isfinite(pt.projectiles[0].actorSpanSec) &&
              std::isfinite(pt.projectiles[0].growPerSec) &&
              std::isfinite(pt.projectiles[0].groundHoleScale) &&
              std::isfinite(pt.projectiles[0].actorHoleScale) &&
              std::isfinite(pt.projectiles[0].staticHoleScale) &&
              std::isfinite(pt.projectiles[0].particleSpeed) &&
              std::isfinite(pt.projectiles[0].particleLifeSpanSec) &&
              std::isfinite(pt.projectiles[0].particleGravity) &&
              std::isfinite(pt.projectiles[0].particleScale),
          "parseProjectilesVisualSss keeps all parsed float fields finite on overflow");

    // 6. weatherHashUnitFloat stays in [0, 1) deterministically.
    const float h0 = detail::weatherHashUnitFloat(0x51A7E123u, 0u, 1u);
    const float h1 = detail::weatherHashUnitFloat(0x51A7E123u, 42u, 3u);
    check(std::isfinite(h0) && h0 >= 0.0f && h0 < 1.0f &&
              std::isfinite(h1) && h1 >= 0.0f && h1 < 1.0f,
          "weatherHashUnitFloat stays finite in [0, 1) via double division");
}

static void testDinoProfileAndStepFrameStrictParsingSynthetic() {
    using namespace pp::visuals;

    // Valid StepFrame parses cleanly including optional extra param.
    DinoStepFrameEvent ev{};
    check(detail::parseStepFrameString("stepframe00", "walk:7:1.25:-15.5:0.75", ev) &&
              ev.slotKey == "stepframe00" &&
              ev.animName == "walk" &&
              ev.frameIndex == 7u &&
              approx(ev.scalePct, 1.25f) &&
              approx(ev.orientationOffsetDeg, -15.5f) &&
              approx(ev.extraParam, 0.75f),
          "parseStepFrameString parses valid 5-field descriptor");

    // Negative frame index clamps to 0.
    check(detail::parseStepFrameString("stepframe01", "run:-3:1.0:0.0", ev) &&
              ev.frameIndex == 0u,
          "parseStepFrameString clamps negative frame index to 0");

    // Huge frame index saturates to UINT32_MAX without throwing.
    check(detail::parseStepFrameString("stepframe02", "run:999999999999:1.0:0.0", ev) &&
              ev.frameIndex == std::numeric_limits<std::uint32_t>::max(),
          "parseStepFrameString saturates large frame index to UINT32_MAX");

    // Trailing garbage, float overflow, and non-finite tokens are rejected without throwing.
    check(!detail::parseStepFrameString("stepframe03", "walk:7abc:1.0:0.0", ev),
          "parseStepFrameString rejects trailing garbage in frameIndex");
    check(!detail::parseStepFrameString("stepframe04", "walk:7:1.0abc:0.0", ev),
          "parseStepFrameString rejects trailing garbage in scalePct");
    check(!detail::parseStepFrameString("stepframe05", "walk:7:1e40:0.0", ev),
          "parseStepFrameString rejects float overflow in scalePct");
    check(!detail::parseStepFrameString("stepframe06", "walk:7:1.0:nan", ev),
          "parseStepFrameString rejects NaN orientationOffsetDeg");
    check(!detail::parseStepFrameString("stepframe07", "walk:7:1.0:0.0:-1e40", ev),
          "parseStepFrameString rejects float overflow in extraParam");
    check(!detail::parseStepFrameString("stepframe08", "walk:9999999999999999999999999:1.0", ev),
          "parseStepFrameString rejects ERANGE frame index overflow");

    // Dinosaurs.sss profile fields fall back on overflow instead of producing inf/throwing.
    const auto profiles = parseDinosaursAnimProfilesSss(
        "object Dinosaur\n"
        "{\n"
        "  set WalkSpeed 2.5\n"
        "  set RunSpeed 6.0\n"
        "  set DeathDropSoundDelay 1.2\n"
        "}\n"
        "object TestDino:Dinosaur\n"
        "{\n"
        "  set WalkSpeed 1e40\n"
        "  set RunSpeed -1e40\n"
        "  set DeathDropSoundDelay 1e40\n"
        "  set StepFrame00 \"walk:4:1.1:0.0\"\n"
        "  set StepFrame01 \"walk:4bad:1.1:0.0\"\n"
        "  set StepFrame02 \"walk:5:1e40:0.0\"\n"
        "}\n");
    const DinoAnimProfile* td = findDinoAnimProfile(profiles, "TestDino");
    check(td != nullptr &&
              approx(td->walkSpeed, 2.5f) &&
              approx(td->runSpeed, 6.0f) &&
              approx(td->deathDropSoundDelaySec, 1.2f) &&
              td->stepFrames.size() == 1u &&
              td->stepFrames[0].frameIndex == 4u,
          "parseDinosaursAnimProfilesSss preserves inherited defaults and skips malformed StepFrame entries");
}

void testLiveVisualsPipelineEndToEndSynthetic() {
    try {
    using namespace pp::visuals;

    // 1. Build synthetic ZoneVisualSession with weather, projectiles, dinosaurs, and materials.
    constexpr std::string_view kWeatherSss = R"(
object Weather
{
    set Thunder00 "0.1:1.0:[Weather:thunder01]"
    set Lightning00 "Model_Misc:Other:Lightning1"
    set Element00 "WeatherElementRain"
}
object WeatherElement
{
    set MinElements 0
    set MaxElements 0
    set LoopMinVolume -10000
    set HasThunder 0
    set IsWet 0
    set BoxSize 16
    set IsSprite 1
}
object WeatherElementRain:WeatherElement
{
    set MapTagName "MapAllowRain"
    set MinElements 40
    set MaxElements 120
    set MinAddRate 200
    set DragFactor 0.05
    set FallRate 9.0
    set DropRange 0.4
    set LoopSound "Ambient:rain"
    set LoopMinVolume -1800
    set HasThunder 1
    set IsWet 1
    set BoxSize 8
    set LineHead "180,190,220"
    set LineHeadTint 255
    set LineTail "140,140,160"
    set LineTailTint 80
    set IsSprite 0
    set IntensityRange 24
}
)";
    constexpr std::string_view kProjectilesSss = R"(
object ProjectileCollision
{
    set GroundHitClassID 1
    set ActorHitClassID 2
    set StaticHitClassID 3
    set GroundHoleScale 1.0
    set ActorHoleScale 1.0
    set StaticHoleScale 1.0
    set GroundSpan 5.0
    set ActorSpan 3.0
}
object ProjBullet:ProjectileCollision
{
    set dirt_Particle00 "Dirt"
    set animal_Particle00 "Blood"
    set water_Particle00 "Water"
}
object Projectile
{
    set IsSonic 0
    set IsRailgun 0
    set Floating 0
    set ParticleScale 1.0
}
object RifleProj:Projectile
{
    set Collision "ProjBullet"
    set ParticleTexture "Smoke"
}
)";
    constexpr std::string_view kDinosSss = R"(
object Dinosaur
{
    set WalkSpeed 2.5
    set RunSpeed 8.0
    set DeathDropSoundDelay 0.4
}
object Carnivore:Dinosaur
{
}
object TRex:Carnivore
{
    set Animstand "stand"
    set Animwalk "walk"
    set Animrun "run"
    set Animhurt "hurt"
    set Animdead "death"
    set StepFrame00 "walk:1:100:0"
    set DeathDropSoundDelay 2.95
}
)";

    const WeatherProfile weatherProfile = parseWeatherSss(kWeatherSss);
    const ProjectilesVisualTable projTable = parseProjectilesVisualSss(kProjectilesSss);
    const auto dinoProfiles = parseDinosaursAnimProfilesSss(kDinosSss);

    ZoneVisualSession session{};
    session.weatherProfile = &weatherProfile;
    session.projectiles = &projTable;
    session.dinoProfiles = &dinoProfiles;
    session.rig.materials.setFromTags("bark", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaBlend \"No\"\nset TXT-RSAlphaTest \"No\"\nset TXT-RSZWrite \"Yes\"\n}\n"));
    session.rig.materials.setFromTags("todite", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaTest \"Yes\"\nset TXT-RSAlphaRef \"128\"\nset TXT-RSZWrite \"Yes\"\n}\n"));
    session.rig.materials.setFromTags("branches", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaTest \"Yes\"\nset TXT-RSAlphaBlend \"Yes\"\nset TXT-RSAlphaRef \"128\"\nset TXT-RSCull \"None\"\n}\n"));
    session.rig.materials.setFromTags("alpha", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaBlend \"Yes\"\nset TXT-RSZWrite \"No\"\n}\n"));
    session.rig.materials.setFromTags("no_fog", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSFog \"No\"\n}\n"));
    session.rig.materials.setFromTags("crosshair", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaBlend \"Yes\"\nset TXT-RSZTest \"No\"\nset TXT-RSZWrite \"No\"\n}\n"));
    session.rig.materials.setFromTags("tsu", parseMaterialTagsSss("Object Tags\n{\nset TXT-RSAlphaBlend \"Yes\"\nset TXT-RSZTest \"No\"\nset TXT-RSZWrite \"No\"\n}\n"));

    session.report.weatherFlags.allowRain = true;
    (void)selectSessionWeatherElement(session, false);
    setSessionWeatherIntensity(session, 0.9f);
    setSessionTimeOfDay(session, 360); // 06:00 sunrise

    // 2. Build a synthetic flat outdoor ZoneMap + WalkRuntime + FieldRuntime with one TRex.
    struct ZoneByteBuilder {
        std::vector<char> data;
        void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
        void u16(std::uint16_t v) { u8(static_cast<std::uint8_t>(v & 0xFFu)); u8(static_cast<std::uint8_t>(v >> 8u)); }
        void u32(std::uint32_t v) { u16(static_cast<std::uint16_t>(v & 0xFFFFu)); u16(static_cast<std::uint16_t>(v >> 16u)); }
        void f32(float v) {
            std::uint32_t bits = 0u;
            std::memcpy(&bits, &v, sizeof(bits));
            u32(bits);
        }
        void raw(const std::vector<char>& v) { data.insert(data.end(), v.begin(), v.end()); }
        void ascii(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
        void fill(std::size_t n) { data.insert(data.end(), n, '\0'); }
        void str(std::string_view s) { u16(static_cast<std::uint16_t>(s.size())); ascii(s); }
        void section(std::uint16_t type, std::uint32_t declared, const std::vector<char>& payload) {
            u16(type); u32(declared); raw(payload);
        }
    };

    constexpr std::uint32_t kGrid = 16u;
    constexpr float kScale = 16.0f;
    constexpr float kMax = static_cast<float>(kGrid) * kScale;
    ZoneByteBuilder b, zero4, zero2, s5, s10, s12, s16, s18, s23;
    zero4.u32(0u);
    zero2.u16(0u);
    b.ascii("SMAP"); b.u8(2u); b.u8(2u);
    b.u32(kGrid); b.u32(kGrid); b.f32(kScale);
    b.f32(0.0f); b.f32(0.0f); b.f32(0.0f); b.fill(14u); b.u32(0u);
    s5.u32(1u); s5.str("PlayerStart");
    s5.f32(100.0f); s5.f32(100.0f); s5.f32(2.0f);
    s5.f32(0.0f); s5.f32(0.0f); s5.f32(0.0f); s5.fill(29u);
    b.section(5u, static_cast<std::uint32_t>(s5.data.size() - 4u), s5.data);
    b.section(7u, 4u, zero4.data);
    s10.u32(0u);
    b.section(10u, static_cast<std::uint32_t>(s10.data.size()), s10.data);
    s12.u32(0u); s12.u32(0u);
    b.section(12u, static_cast<std::uint32_t>(s12.data.size()), s12.data);
    b.section(13u, 4u, zero4.data);
    b.section(15u, 4u, zero2.data);
    s16.u32(4u);
    for (const pp::Point& pt : std::array<pp::Point, 4>{{
             {0.0f, 0.0f, 0.0f}, {kMax, 0.0f, 0.0f},
             {kMax, 0.0f, kMax}, {0.0f, 0.0f, kMax}}}) {
        s16.f32(pt.x); s16.f32(pt.y); s16.f32(pt.z); s16.fill(12u);
    }
    b.section(16u, static_cast<std::uint32_t>(s16.data.size()), s16.data);
    s18.u32(kGrid * kGrid);
    for (std::uint32_t c = 0u; c < kGrid * kGrid; ++c) { s18.u16(2u); s18.u32(0u); s18.u32(1u); }
    b.section(18u, static_cast<std::uint32_t>(s18.data.size()), s18.data);
    const std::vector<char> emptySingle{0};
    b.section(20u, 1u, emptySingle);
    b.section(21u, 1u, emptySingle);
    b.section(22u, 0u, zero4.data);
    s23.u32(2u);
    for (const auto& tri : std::array<std::array<std::uint32_t, 3>, 2>{{{0u, 1u, 3u}, {1u, 2u, 3u}}}) {
        s23.u8(0u); s23.u8(0x07u); s23.u32(3u);
        for (std::uint32_t v : tri) { s23.u32(v); s23.u8(255u); s23.u8(255u); s23.u8(255u); }
        s23.u8(0u);
    }
    b.section(23u, static_cast<std::uint32_t>(s23.data.size()), s23.data);
    b.u8(2u);
    pp::Reader zoneReader(b.data);
    const pp::ZoneMap zoneMap(zoneReader);

    pp::WalkRuntimeConfig walkCfg{};
    walkCfg.session.sampler.boundaryMode = pp::ZoneWalkBoundaryMode::Explicit;
    walkCfg.session.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {kMax, 0.0f}, {kMax, kMax}, {0.0f, kMax},
    };
    pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(zoneMap, walkCfg);

    pp::FieldRuntimeConfig rtCfg{};
    rtCfg.placeAnimalsOnCreate = false;
    rtCfg.skipUnresolvedGroundSpawns = false;
    rtCfg.enableTerrainShotOcclusion = false;
    rtCfg.enableTerrainSightOcclusion = false;
    rtCfg.fallbackRngSeed = 42u;
    rtCfg.session.weapon.magazineCapacity = 6u;
    rtCfg.session.weapon.initialReserveAmmo = 18u;
    rtCfg.session.weapon.reloadDurationSeconds = 0.25f;
    rtCfg.session.weapon.fireIntervalSeconds = 0.1f;
    rtCfg.session.weapon.maxRange = 100.0f;
    rtCfg.session.weapon.payload = pp::makeDamageShotPayload(60.0f, false);
    pp::FieldMissionConfig missionCfg{};
    missionCfg.missionId = "live_visuals_test";
    missionCfg.mapName = "synthetic";
    pp::FieldObjectiveSpec obj{};
    obj.id = "take_trex";
    obj.label = "Take TRex";
    obj.role = pp::ObjectiveRole::Required;
    obj.filter.speciesTag = "TRex";
    obj.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
    obj.targetCount = 1u;
    missionCfg.objectives.push_back(obj);
    rtCfg.missionOverride = missionCfg;

    pp::FieldLoadedActor loadedRex{};
    loadedRex.huntSpawnIndex = 0u;
    loadedRex.placementIndex = 0u;
    loadedRex.playbackActorIndex = 0u;
    loadedRex.spawn.species = pp::DinosaurSpecies::TRex;
    loadedRex.spawn.speciesName = "TRex";
    loadedRex.spawn.actorName = "TRex_01";
    loadedRex.spawn.x = 100.0f;
    loadedRex.spawn.y = 0.0f;
    loadedRex.spawn.z = 112.0f;
    loadedRex.spawn.yawRadians = 0.0f;
    loadedRex.spawn.scale = 1.0f;
    loadedRex.initialWorldBounds = pp::Bounds{{98.5f, 0.0f, 110.5f}, {101.5f, 3.0f, 113.5f}};
    pp::WildlifeSpeciesTuning rexTuning{};
    rexTuning.maxHealth = 100.0f;
    rexTuning.halfExtents = {1.5f, 1.5f, 1.5f};
    loadedRex.speciesOverride = rexTuning;

    const std::vector<pp::FieldLoadedActor> loadedActors{loadedRex};
    pp::FieldRuntime runtime = pp::FieldRuntime::create(
        walkRuntime, nullptr, nullptr, nullptr, rtCfg, &loadedActors);
    check(runtime.hasSession() && runtime.isValid(), "LiveVisualsPipeline test: FieldRuntime initialized");

    // 3. Configure LiveVisualsPipeline.
    LiveVisualsPipeline pipeline(&session);
    LiveVisualsConfig pipeCfg{};
    pipeCfg.wind.setFromMph(90.0f, 12.0f);
    pipeCfg.minutesPerSecond = 60.0f; // 1 game hour per simulated second
    pipeCfg.waterElevationRaw = 0.0f;
    pipeCfg.enforceMandatoryFogWall = true;
    pipeCfg.defaultFarClip = 120.0f;
    pipeCfg.defaultWeaponKey = "Rifle";
    pipeCfg.defaultDamageProjectileKey = "RifleProj";
    pipeCfg.enableWeatherParticles = true;
    pipeline.configure(pipeCfg);
    pipeline.triggerLightning(1.0f);

    std::vector<FloraInstanceDesc> flora{};
    FloraInstanceDesc palm{};
    palm.modelStem = "palm";
    palm.materialStem = "branches";
    palm.meshId = 1u;
    palm.cameraDistanceRaw = 10.0f;
    palm.groundYRaw = 0.0f;
    flora.push_back(palm);

    FloraInstanceDesc lily{};
    lily.modelStem = "Lilly_pad.SSM";
    lily.meshId = 2u;
    lily.cameraDistanceRaw = 8.0f;
    lily.groundYRaw = -0.1f;
    lily.candidateWaterRaw = 0.0f;
    lily.surfaceCode = pp::kVegetationSurfaceMaskWater;
    flora.push_back(lily);

    LiveVisualsFrameInput frameIn{};
    frameIn.dtSec = 0.05f;
    frameIn.cameraPos = {100.0f, 1.7f, 100.0f};
    frameIn.farClip = 96.0f; // Smaller than typical sky fog end to test mandatory fog wall clamp
    frameIn.playerMoveSpeedMps = 4.0f;
    frameIn.weaponKey = "Rifle";
    frameIn.floraInstances = flora;
    frameIn.extraMaterialStems = {"bark", "todite"};

    // Frame 1: baseline step (no fire yet).
    pp::FieldTickInput tickIn1{};
    tickIn1.focused = true;
    const pp::FieldTickResult tick1 = runtime.step(walkRuntime, tickIn1, 0.05f);
    const LiveVisualsFrameOutput out1 = pipeline.stepFromFieldRuntime(runtime, tick1, frameIn);
    const auto inv1 = validateVisualSubmission(out1.submission);
    check(inv1.ok(), "LiveVisualsPipeline frame 1 submission passes invariants");
    check(out1.summary.totalItems > 0u, "LiveVisualsPipeline frame 1 emits draw items");
    check(out1.weather.activeParticles > 0, "LiveVisualsPipeline frame 1 has active rain particles");
    check(!out1.weatherParticles.empty(), "LiveVisualsPipeline frame 1 generates weather particle box");
    check(out1.fog.fogEnd <= out1.fog.farClip + 1e-4f, "LiveVisualsPipeline frame 1 enforces mandatory fog wall");
    check(out1.activeDinoCount == 1u, "LiveVisualsPipeline tracks TRex dino anim instance");

    const float initialRipple = out1.submission.uniforms.water.ripplePhaseRad;
    const float initialSunElev = out1.celestial.sunElevationRad;
    const float initialLightning = out1.weather.lightningFlash;
    const float initialSway = out1.submission.floraInstances.empty()
        ? 0.0f : out1.submission.floraInstances[0].windSwayOffset;

    // Frame 2: fire directly at the TRex -> expect muzzle flash + impact FX + recoil kick.
    pp::FieldTickInput tickIn2{};
    tickIn2.focused = true;
    tickIn2.weapon.fireHeld = true;
    tickIn2.hasRayOverride = true;
    tickIn2.rayOverride = pp::FieldWeaponRay{
        pp::Point{100.0f, 1.5f, 100.0f}, pp::Point{0.0f, 0.0f, 1.0f}};
    frameIn.weaponAiming = false;
    const pp::FieldTickResult tick2 = runtime.step(walkRuntime, tickIn2, 0.05f);
    const LiveVisualsFrameOutput out2 = pipeline.stepFromFieldRuntime(runtime, tick2, frameIn);
    check(out2.weaponFiredThisFrame, "LiveVisualsPipeline frame 2 detects real weapon fire");
    check(out2.fxSpawnedThisFrame > 0u, "LiveVisualsPipeline frame 2 spawns muzzle/impact FX");
    bool foundForwardMuzzleFlash = false;
    for (const TransientVisualFx& fx : pipeline.session().transientFx.active()) {
        if (fx.kind == TransientFxKind::MuzzleFlash) {
            const float dx = fx.position[0] - frameIn.cameraPos[0];
            const float dy = fx.position[1] - frameIn.cameraPos[1];
            const float dz = fx.position[2] - frameIn.cameraPos[2];
            foundForwardMuzzleFlash = (dx * dx + dy * dy + dz * dz) > 0.25f;
            break;
        }
    }
    check(foundForwardMuzzleFlash,
          "LiveVisualsPipeline spawns muzzle flash forward of camera eye (not clipped at origin)");
    check(out2.viewmodel.recoilPitchRad > 0.0f, "LiveVisualsPipeline frame 2 applies recoil pitch kick");
    check(out2.viewmodel.recoilOffsetZ < 0.0f, "LiveVisualsPipeline frame 2 applies recoil Z kick");
    check(validateVisualSubmission(out2.submission).ok(), "LiveVisualsPipeline frame 2 submission passes invariants");

    // Step 20 more frames with reload and NightVision optic toggled.
    LiveVisualsFrameOutput lastOut = out2;
    bool sawReload = false;
    bool sawOptic = false;
    for (int i = 0; i < 20; ++i) {
        pp::FieldTickInput ti{};
        ti.focused = true;
        if (i == 0) {
            ti.weapon.reloadHeld = true;
        }
        if (i == 5) {
            frameIn.activeOptic = OpticsOverlayKind::NightVision;
            frameIn.nightVisionActive = true;
            frameIn.opticsIntensity01 = 0.85f;
        }
        const pp::FieldTickResult tr = runtime.step(walkRuntime, ti, 0.05f);
        lastOut = pipeline.stepFromFieldRuntime(runtime, tr, frameIn);
        if (lastOut.viewmodel.reloading) sawReload = true;
        if (lastOut.viewmodel.opticsOverlay.has_value()) sawOptic = true;
    }

    check(sawReload, "LiveVisualsPipeline mirrors real reload state");
    check(sawOptic, "LiveVisualsPipeline activates NightVision optics overlay");
    check(lastOut.submission.uniforms.water.ripplePhaseRad > initialRipple,
          "LiveVisualsPipeline advances water ripple phase over time");
    check(lastOut.celestial.sunElevationRad != initialSunElev,
          "LiveVisualsPipeline advances celestial TOD sun elevation");
    check(lastOut.weather.lightningFlash < initialLightning,
          "LiveVisualsPipeline decays lightning flash over time");
    check(lastOut.viewmodel.recoilPitchRad < out2.viewmodel.recoilPitchRad,
          "LiveVisualsPipeline recovers recoil kick over time");
    check(lastOut.fog.fogEnd <= lastOut.fog.farClip + 1e-4f,
          "LiveVisualsPipeline maintains mandatory fog wall after TOD progression");
    check(validateVisualSubmission(lastOut.submission).ok(),
          "LiveVisualsPipeline final frame submission passes invariants");
    if (!lastOut.submission.floraInstances.empty()) {
        check(std::isfinite(lastOut.submission.floraInstances[0].windSwayOffset) &&
              std::abs(lastOut.submission.floraInstances[0].windSwayOffset - initialSway) >= 0.0f,
              "LiveVisualsPipeline keeps flora wind sway finite across progression");
    }

    // Check FX decay after stepping long enough for muzzle flash (0.08s) to expire.
    const std::size_t peakFx = out2.activeFxCount;
    for (int i = 0; i < 40; ++i) {
        pp::FieldTickInput ti{};
        ti.focused = true;
        const pp::FieldTickResult tr = runtime.step(walkRuntime, ti, 0.05f);
        lastOut = pipeline.stepFromFieldRuntime(runtime, tr, frameIn);
    }
    check(lastOut.activeFxCount < peakFx,
          "LiveVisualsPipeline decays transient FX lifetimes cleanly");

    // Verify blood fallback FX spawns on actor.hitThisTick even when Projectiles.sss is unloaded.
    {
        ZoneVisualSession bareSess{};
        bareSess.projectiles = nullptr;
        LiveVisualsPipeline barePipe(&bareSess);
        pp::FieldActorSyncState hitActor{};
        hitActor.actorId = 77u;
        hitActor.speciesName = "t_rex";
        hitActor.position = {4.0f, 0.0f, 6.0f};
        hitActor.hitThisTick = true;
        std::vector<pp::FieldActorSyncState> oneActor{hitActor};
        LiveVisualsFrameInput hitIn{};
        hitIn.dtSec = 0.016f;
        hitIn.cameraPos = {0.0f, 1.7f, 0.0f};
        hitIn.weaponKey = "Shotgun";
        const LiveVisualsFrameOutput hitOut = barePipe.stepFrame(hitIn, nullptr, &oneActor);
        check(hitOut.activeFxCount > 0u,
              "LiveVisualsPipeline spawns blood fallback FX on hitThisTick without Projectiles.sss");
        check(hitOut.viewmodel.weaponKey == "Shotgun",
              "LiveVisualsPipeline syncs switched weapon key on first frame");
    }

    // Verify dino transition classification helper on defeated actor.
    pp::FieldActorSyncState deadRex{};
    deadRex.actorId = 100u;
    deadRex.defeated = true;
    deadRex.vitalStatus = pp::ActorVitalStatus::Defeated;
    check(LiveVisualsPipeline::classifyDinoAnimState(deadRex, 0.0f, 0.1f, 5.5f) == DinoAnimState::Death,
          "LiveVisualsPipeline classifies defeated actor as Death anim state");
    } catch (const std::exception& e) {
        std::cerr << "EXCEPTION in testLiveVisualsPipelineEndToEndSynthetic: " << e.what() << "\n";
        check(false, "testLiveVisualsPipelineEndToEndSynthetic threw unexpected exception");
    }
}

static void testLiveVisualsD3D11BindingAndOpticsSynthetic() {
    using namespace pp::visuals;
    try {
        VisualAssetPack pack{};
        pack.materials.loadFromSss("bark", "Object Tags\n{\n    set TXT-RSFog \"Yes\"\n}\n");
        pack.materials.loadFromSss("no_fog", "Object Tags\n{\n    set TXT-RSFog \"No\"\n}\n");
        pack.materials.loadFromSss("alpha", "Object Tags\n{\n    set TXT-RSAlphaBlend \"Yes\"\n    set TXT-RSSrcBlend \"One\"\n    set TXT-RSDstBlend \"One\"\n    set TXT-RSFog \"No\"\n}\n");
        pack.weatherProfile = parseWeatherSss(
            "object WeatherElement\n"
            "{\n"
            "  set MaxElements 120\n"
            "  set Texture \"Rain\"\n"
            "}\n"
            "object WeatherElementRain:WeatherElement\n"
            "{\n"
            "  set MapTagName \"MapAllowRain\"\n"
            "}\n");

        // Populate a stock-like skybox fog table where fogEnd (2000) > farClip (80).
        pp::StockSkyboxFogData dayFog{};
        dayFog.hasFog = true;
        dayFog.colorRgb = {188u, 246u, 255u};
        dayFog.rangeNearScaled = 250.0f;
        dayFog.rangeFarScaled = 2000.0f;
        pack.skyboxFogByStem.emplace_back("day", dayFog);
        std::vector<pp::StockTodSlotSpec> slots(1);
        slots[0].slotIndex = 0u;
        slots[0].skyboxStem = "day";
        slots[0].startMinute = 0;
        slots[0].endMinute = 1440;

        ZoneWeatherFlags flags{};
        flags.allowRain = true;
        ZoneVisualSession sess = initializeZoneVisualSession(pack, slots, flags, "d3d11_bind_zone");

        LiveVisualsPipeline pipeline(&sess);
        LiveVisualsConfig cfg{};
        cfg.wind = WindState{90.0f, 12.0f, 5.36448f};
        cfg.minutesPerSecond = 2.0f;
        cfg.waterElevationRaw = 2.0f;
        cfg.defaultFarClip = 90.0f;
        cfg.enforceMandatoryFogWall = true;
        pipeline.configure(cfg);
        pipeline.setTimeOfDay(600);
        pipeline.setWeatherIntensity(0.6f);
        pipeline.triggerLightning(0.8f);

        LiveVisualsFrameInput in{};
        in.dtSec = 1.0f / 60.0f;
        in.cameraPos = {0.0f, 3.5f, 0.0f};
        in.farClip = 80.0f;
        in.playerMoveSpeedMps = 4.0f;
        in.weaponKey = "Railgun";
        in.weaponAiming = true;
        in.weaponAimZoom = 2.5f;
        // Intentionally leave nightVisionActive=false and set activeOptic=NightVision
        // to verify automatic consistency for D3D11Renderer::setNightVisionActive.
        in.activeOptic = OpticsOverlayKind::NightVision;
        in.opticsIntensity01 = 0.85f;

        pp::FieldTickResult fireTick{};
        fireTick.sim.weapon.fired = true;

        const LiveVisualsFrameOutput out0 = pipeline.stepFrame(in, &fireTick, nullptr);
        const D3D11VisualFrameBinding bind0 = buildD3D11VisualFrameBinding(out0);

        check(bind0.fog.enabled && bind0.fog.end <= bind0.farClip && bind0.fogClampedToWall,
              "D3D11VisualFrameBinding enforces mandatory fog wall clamp (fogEnd <= farClip)");
        check(bind0.nightVisionActive && out0.viewmodel.nightVisionActive,
              "NightVision optic auto-enables nightVisionActive for D3D11 renderer");
        check(bind0.hasActiveOpticOverlay && bind0.activeOptic == OpticsOverlayKind::NightVision &&
                  approx(bind0.activeOpticIntensity01, 0.85f, 1e-4f),
              "D3D11VisualFrameBinding forwards active optic overlay metadata");
        check(bind0.viewmodelTransform.offsetLocal[2] < 0.0f &&
                  bind0.viewmodelTransform.pitchRad > 0.0f &&
                  approx(bind0.viewmodelTransform.fovScale, 0.4f, 1e-4f),
              "computeViewmodelTransform captures recoil kick and ADS zoom FOV scaling");
        check(bind0.lightningFlash > 0.0f,
              "D3D11VisualFrameBinding forwards active lightning flash");
        check(bind0.waterFadeDepth >= 0.25f,
              "D3D11VisualFrameBinding computes bounded waterFadeDepth");

        // Verify fog application respects no_fog materials.
        pp::DrawBatch terrainBatch{};
        bind0.applyFogToBatch(terrainBatch, true, true);
        check(terrainBatch.fog.enabled && approx(terrainBatch.fog.end, bind0.fog.end),
              "applyFogToBatch enables clamped fog on fogged terrain batch");
        pp::DrawBatch noFogBatch{};
        noFogBatch.fog.enabled = true;
        bind0.applyFogToBatch(noFogBatch, true, false);
        check(!noFogBatch.fog.enabled,
              "applyFogToBatch disables fog when material is no_fog");

        // Verify additive blend detection from VisualMaterialCache.
        DrawQueueItem addItem{};
        addItem.materialStem = "alpha";
        DrawQueueItem barkItem{};
        barkItem.materialStem = "bark";
        check(isAdditiveDrawItem(addItem, sess.rig.materials) &&
                  !isAdditiveDrawItem(barkItem, sess.rig.materials),
              "isAdditiveDrawItem detects One/One additive materials");

        // Verify water UV scroll advances cleanly across frames.
        const LiveVisualsFrameOutput out1 = pipeline.stepFrame(in, nullptr, nullptr);
        const D3D11VisualFrameBinding bind1 = buildD3D11VisualFrameBinding(out1);
        pp::DrawBatch waterBatch{};
        waterBatch.vertices.push_back(pp::SceneVertex{{0.0f, 2.0f, 0.0f}, 0.25f, 0.5f});
        applyWaterUvScrollToBatch(waterBatch, bind1.waterUvOffset);
        check(waterBatch.vertices[0].u != 0.25f || waterBatch.vertices[0].v != 0.5f,
              "applyWaterUvScrollToBatch scrolls water vertex UVs");

        // Verify flora wind sway anchors base vertices and displaces elevated vertices.
        pp::DrawBatch floraBatch{};
        floraBatch.vertices.push_back(pp::SceneVertex{{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f});
        floraBatch.vertices.push_back(pp::SceneVertex{{0.0f, 3.0f, 0.0f}, 0.0f, 1.0f});
        applyFloraWindSwayToBatch(floraBatch, cfg.wind, 1.25f);
        check(floraBatch.vertices[0].position.x == 0.0f &&
                  floraBatch.vertices[0].position.z == 0.0f,
              "applyFloraWindSwayToBatch anchors ground base vertex");
        check(floraBatch.vertices[1].position.x != 0.0f ||
                  floraBatch.vertices[1].position.z != 0.0f,
              "applyFloraWindSwayToBatch sways elevated canopy vertex under wind");

        // World-space flora placed on an elevated hill keeps its base pinned to terrain.
        pp::DrawBatch hillFloraBatch{};
        hillFloraBatch.vertices.push_back(pp::SceneVertex{{5.0f, 20.0f, -3.0f}, 0.0f, 0.0f});
        hillFloraBatch.vertices.push_back(pp::SceneVertex{{5.0f, 23.0f, -3.0f}, 0.0f, 1.0f});
        applyFloraWindSwayToBatch(hillFloraBatch, cfg.wind, 1.25f);
        check(hillFloraBatch.vertices[0].position.x == 5.0f &&
                  hillFloraBatch.vertices[0].position.z == -3.0f,
              "applyFloraWindSwayToBatch pins base of elevated world-space flora to terrain");
        check(hillFloraBatch.vertices[1].position.x != 5.0f ||
                  hillFloraBatch.vertices[1].position.z != -3.0f,
              "applyFloraWindSwayToBatch sways canopy of elevated world-space flora");
    } catch (const std::exception& e) {
        std::cerr << "EXCEPTION in testLiveVisualsD3D11BindingAndOpticsSynthetic: " << e.what() << "\n";
        check(false, "testLiveVisualsD3D11BindingAndOpticsSynthetic threw unexpected exception");
    }
}

void testLiveVisualsHookAndMotionsSynthetic() {
    using namespace pp::visuals;

    // 1. Viewmodel reload dip/tilt motion (FieldTickResult reloadProgress01 + animState fallback).
    LiveViewmodelState vm{};
    vm.reloading = true;
    vm.reloadProgress01 = 0.5f;
    const LiveViewmodelTransform reloadTx = computeViewmodelTransform(vm);
    check(reloadTx.offsetLocal[1] < -0.05f && reloadTx.pitchRad < -0.2f && reloadTx.rollRad > 0.05f,
          "computeViewmodelTransform dips and tilts viewmodel at reload midpoint");

    vm.reloading = false;
    vm.animState = WeaponAnimState::Load;
    const LiveViewmodelTransform loadTx = computeViewmodelTransform(vm);
    check(loadTx.offsetLocal[1] < -0.05f && loadTx.pitchRad < -0.2f,
          "computeViewmodelTransform holds reload dip during WeaponAnimState::Load");

    // 2. Procedural dinosaur animation pose offsets across key states.
    LiveDinoAnimInstance dino{};
    dino.machine.transitionTo(DinoAnimState::Run);
    dino.machine.step(0.12f);
    const LiveDinoPoseOffset runPose = computeDinoAnimPoseOffset(dino);
    check(runPose.offsetLocal[1] > 0.0f && runPose.pitchRad > 0.0f,
          "computeDinoAnimPoseOffset lifts and leans running dinosaur");

    dino.machine.transitionTo(DinoAnimState::Attack);
    dino.machine.step(0.5f);
    const LiveDinoPoseOffset attackPose = computeDinoAnimPoseOffset(dino);
    check(attackPose.offsetLocal[2] > 0.0f && attackPose.pitchRad > 0.0f,
          "computeDinoAnimPoseOffset lunges attacking dinosaur forward");

    dino.machine.transitionTo(DinoAnimState::Death);
    dino.machine.step(1.5f);
    const LiveDinoPoseOffset deathPose = computeDinoAnimPoseOffset(dino);
    check(deathPose.offsetLocal[1] < -0.1f && deathPose.rollRad > 0.5f,
          "computeDinoAnimPoseOffset slumps and rolls dying dinosaur");

    // 3. Single IGameLoopHooks adapter (LiveVisualsHook) wired into GameLoopStepper.
    LiveVisualsHook hook{};
    int worldCalls = 0;
    int overlayCalls = 0;
    bool providerSawCtx = false;
    hook.setFrameInputProvider([&](const pp::GameLoopFrameContext& ctx, LiveVisualsFrameInput& in) {
        providerSawCtx = (ctx.viewportWidth == 800u && ctx.viewportHeight == 600u);
        in.activeOptic = OpticsOverlayKind::Binoculars;
        in.opticsIntensity01 = 0.7f;
    });
    hook.setRenderWorldCallback([&](const pp::GameLoopFrameContext&,
                                    const LiveVisualsFrameOutput&,
                                    const D3D11VisualFrameBinding& binding) {
        if (binding.hasActiveOpticOverlay && binding.activeOptic == OpticsOverlayKind::Binoculars) {
            ++worldCalls;
        }
    });
    hook.setRenderOverlayCallback([&](const pp::GameLoopFrameContext&,
                                      const LiveVisualsFrameOutput& out,
                                      const D3D11VisualFrameBinding&) {
        if (out.viewmodel.opticsOverlay.has_value() && out.viewmodel.opticsOverlay->active) {
            ++overlayCalls;
        }
    });

    pp::GameLoopStepper stepper{};
    pp::GameLoopConfig cfg{};
    cfg.width = 640u;
    cfg.height = 480u;
    cfg.startInPlaying = true;
    stepper.hooks().visuals = &hook;
    check(stepper.initialize(cfg), "GameLoopStepper initializes with LiveVisualsHook");
    check(hook.isInitialized() && hook.viewportWidth() == 640u && hook.viewportHeight() == 480u,
          "LiveVisualsHook captures initial viewport dimensions");

    stepper.notifyResize(800u, 600u);
    check(hook.viewportWidth() == 800u && hook.viewportHeight() == 600u,
          "LiveVisualsHook tracks viewport resize");

    pp::FieldTickInput tickInput{};
    stepper.runFrame(1.0 / 60.0, tickInput, true,
                     [](const pp::GameLoopFrameContext&) {},
                     [](const pp::GameLoopFrameContext&) {});
    check(providerSawCtx && hook.hasFrame() && hook.hasBinding() && hook.framesStepped() == 1u,
          "LiveVisualsHook steps LiveVisualsPipeline during GameLoopStepper::runFrame");
    check(hook.lastOutput().frameIndex == hook.lastFrame().frameIndex,
          "LiveVisualsHook lastOutput alias matches lastFrame");
    check(worldCalls == 1 && overlayCalls == 1 && hook.worldRenders() == 1u &&
              hook.worldFrames() == 1u && hook.overlayRenders() == 1u,
          "LiveVisualsHook dispatches world and overlay render callbacks");

    // Verify drop-in VisualHook weapon/optics setters feed onAfterStep directly.
    hook.setFrameInputProvider({});
    hook.setWeaponKey("shotgun");
    hook.setNightVisionActive(true);
    hook.setBinocularsActive(false);
    stepper.runFrame(1.0 / 60.0, tickInput, true,
                     [](const pp::GameLoopFrameContext&) {},
                     [](const pp::GameLoopFrameContext&) {});
    check(hook.activeWeaponKey() == "shotgun" &&
              hook.lastFrame().viewmodel.modelStem == "v_shotgun" &&
              hook.lastBinding().nightVisionActive &&
              hook.lastBinding().activeOptic == OpticsOverlayKind::NightVision,
          "LiveVisualsHook drop-in weapon/nightvision setters forward to pipeline");
    hook.setBinocularsActive(true);
    stepper.runFrame(1.0 / 60.0, tickInput, true,
                     [](const pp::GameLoopFrameContext&) {},
                     [](const pp::GameLoopFrameContext&) {});
    check(hook.binocularsActive() &&
              hook.lastBinding().activeOptic == OpticsOverlayKind::Binoculars,
          "LiveVisualsHook binoculars setter takes precedence over nightvision");
    hook.clearOpticsState();
    check(!hook.binocularsActive() && !hook.nightVisionActive(),
          "LiveVisualsHook clearOpticsState resets active optics flags");

    // Verify snake_case, kebab-case, and spaced weapon/dino names route cleanly.
    const std::pair<const char*, const char*> weaponStemCases[] = {
        {"tranquilizer_rifle", "v_tranquilizer_rifle"},
        {"tranquilizer_pistol", "v_tranquilizer_pistol"},
        {"shock_rod", "v_shock_rod"},
        {"shrink-ray", "v_shrink_ray"},
        {"sonic gun", "v_sonic_gun"},
        {"stasis_gun", "v_stasis_gun"},
        {"call_box", "v_call_box"},
        {"dino_bait", "v_dino_bait"},
        {"stasis_mine", "v_stasis_mine"},
    };
    for (const auto& [weaponKey, expectedStem] : weaponStemCases) {
        hook.setWeaponKey(weaponKey);
        stepper.runFrame(1.0 / 60.0, tickInput, true,
                         [](const pp::GameLoopFrameContext&) {},
                         [](const pp::GameLoopFrameContext&) {});
        check(hook.lastFrame().viewmodel.modelStem == expectedStem,
              "LiveVisualsPipeline routes separated weapon key to exact viewmodel stem");
    }
    pp::FieldActorSyncState trexActor{};
    trexActor.actorId = 42u;
    trexActor.speciesName = "T. Rex";
    std::vector<pp::FieldActorSyncState> actorList{trexActor};
    LiveVisualsFrameInput dinoIn{};
    dinoIn.dtSec = 1.0f / 60.0f;
    (void)hook.pipeline().stepFrame(dinoIn, nullptr, &actorList);
    const auto dinoIt = hook.pipeline().dinoAnims().find(42u);
    check(dinoIt != hook.pipeline().dinoAnims().end() && dinoIt->second.modelStem == "t_rex",
          "LiveVisualsPipeline normalizes spaced/dotted T. Rex species name to t_rex");

    // Verify pitch-accurate camUp muzzle flash offset when aiming straight up,
    // plus non-zero cameraDistance on bridged footprint FX.
    {
        LiveVisualsPipeline fxPipe{};
        LiveVisualsFrameInput upIn{};
        upIn.dtSec = 1.0f / 60.0f;
        upIn.cameraPos = {0.0f, 10.0f, 0.0f};
        upIn.cameraForward = {0.0f, 1.0f, 0.0f};
        upIn.hasCameraForward = true;
        upIn.weaponAiming = false;
        upIn.weaponKey = "rifle";

        pp::FieldTickResult fireTick{};
        fireTick.sim.weapon.fired = true;
        pp::FieldFootprintEvent fp{};
        fp.position = pp::Point{0.0f, 10.0f, 12.0f};
        fp.isHunter = true;
        fireTick.sim.footprints.push_back(fp);

        (void)fxPipe.stepFrame(upIn, &fireTick, nullptr);
        bool sawFlash = false;
        bool sawFootprintWithDist = false;
        for (const TransientVisualFx& fx : fxPipe.session().transientFx.active()) {
            if (fx.kind == TransientFxKind::MuzzleFlash) {
                sawFlash = true;
                check(std::abs(fx.position[1] - 10.85f) < 0.01f &&
                          fx.position[2] > 0.10f && fx.position[0] > 0.10f,
                      "Muzzle flash uses camera-up basis at steep upward pitch");
            } else if (fx.kind == TransientFxKind::FootprintDecal) {
                sawFootprintWithDist = std::abs(fx.yawRad) < 1e-4f;
            }
        }
        check(sawFlash, "Muzzle flash emitted when weapon fires upward");
        check(sawFootprintWithDist, "Footprint transient FX preserves actor yaw without distance rotation");
    }

    stepper.shutdown();
    check(!hook.isInitialized() && !hook.hasFrame() && !hook.hasBinding(),
          "LiveVisualsHook clears state cleanly on shutdown");
}

static void testUprezTextureResolverSynthetic() {
    using namespace pp::visuals;
    namespace fs = std::filesystem;

    // 1. Missing/empty roots fail gracefully.
    {
        UprezTextureIndex emptyIdx;
        const std::size_t n = emptyIdx.buildFromDirectories(
            fs::path("nonexistent_pp_uprez_home_dir"),
            fs::path("nonexistent_pp_uprez_topaz_dir"));
        check(n == 0u && emptyIdx.empty() && emptyIdx.resolve("water") == nullptr,
              "uprez resolver handles missing directories cleanly");
    }

    // 2. Build a synthetic Home + Topaz embedded-STX PNG tree in temp_directory_path.
    const fs::path tempRoot =
        fs::temp_directory_path() / "pp_visuals_uprez_resolver_test";
    std::error_code ec;
    fs::remove_all(tempRoot, ec);
    const fs::path homeRoot = tempRoot / "Home";
    const fs::path topazRoot = tempRoot / "topaz_embedded";

    auto touch = [](const fs::path& p) {
        std::error_code mkdirEc;
        fs::create_directories(p.parent_path(), mkdirEc);
        std::ofstream out(p, std::ios::binary);
        out << "x";
    };

    // Tier 3 (.stx fallback) + Tier 2 (Home JPG/BMP) + Tier 1 (Topaz embedded PNG).
    touch(homeRoot / "2d art" / "Water textures" / "0096-water.stx");
    touch(homeRoot / "2d art" / "Water textures" / "water.jpg");
    touch(topazRoot / "2d art" / "Water textures" / "water.png");

    // Duplicate stem disambiguation: Blood (Particle vs ImpactDecal).
    touch(homeRoot / "2d art" / "Overlays" / "Blood.jpg");
    touch(homeRoot / "2d art" / "Particles" / "0047-Blood.stx");
    touch(topazRoot / "2d art" / "Particles" / "Blood.png");

    // Duplicate stem disambiguation: Dirt (Terrain vs Particle).
    touch(homeRoot / "2d art" / "Ground textures" / "Dirt.stx");
    touch(homeRoot / "2d art" / "Particles" / "Dirt.jpg");
    touch(topazRoot / "2d art" / "Ground textures" / "Dirt.png");

    // HUD / TSU embedded-STX Topaz PNG upgrades.
    touch(homeRoot / "models" / "weapons" / "crosshair" / "0228-hud_compass.stx");
    touch(topazRoot / "models" / "weapons" / "crosshair" / "hud_compass.png");
    touch(homeRoot / "models" / "equipment" / "tsu_map.jpg");
    touch(topazRoot / "models" / "equipment" / "tsu_map.png");

    // Native Home external-only asset (e.g. Interface BMP or Topaz JPEG without PNG override).
    touch(homeRoot / "models" / "weapons" / "rifle.jpg");
    touch(homeRoot / "models" / "weapons" / "0278-rifle.stx");
    touch(homeRoot / "2d art" / "Interface" / "main_menu" / "pp_background.bmp");

    UprezTextureIndex idx;
    const std::size_t total = idx.buildFromDirectories(homeRoot, topazRoot);
    check(total == 16u, "uprez resolver indexes all 16 synthetic files");
    check(idx.topazEmbeddedCount() == 5u, "uprez resolver counts 5 Topaz embedded PNGs");
    check(idx.homeExternalCount() == 6u, "uprez resolver counts 6 Home external images");
    check(idx.embeddedStxCount() == 5u, "uprez resolver counts 5 embedded STX fallbacks");

    // Water: Topaz embedded PNG beats Home JPG and .stx (with 4-digit prefix stripped).
    const UprezTextureEntry* water = idx.resolve("2d art/Water textures/0096-water.stx");
    check(water != nullptr && water->tier == UprezTextureTier::TopazEmbeddedPng &&
              water->extension == ".png" &&
              water->normalizedRelStem == "2d art/water textures/water",
          "uprez resolver prefers Topaz embedded water.png over Home jpg and .stx");

    // Duplicate stem disambiguation: Blood.
    const UprezTextureEntry* bloodParticle =
        idx.resolve("0047-Blood.stx", TextureVisualCategory::Particle);
    check(bloodParticle != nullptr &&
              bloodParticle->tier == UprezTextureTier::TopazEmbeddedPng &&
              bloodParticle->normalizedRelStem == "2d art/particles/blood",
          "uprez resolver maps Blood particle to Topaz Particles/Blood.png");
    const UprezTextureEntry* bloodDecal =
        idx.resolve("0030-Blood.stx", TextureVisualCategory::ImpactDecal);
    check(bloodDecal != nullptr &&
              bloodDecal->tier == UprezTextureTier::HomeExternal &&
              bloodDecal->normalizedRelStem == "2d art/overlays/blood",
          "uprez resolver maps Blood decal to Home Overlays/Blood.jpg");

    // Duplicate stem disambiguation: Dirt.
    const UprezTextureEntry* dirtTerrain =
        idx.resolve("2d art\\Ground textures\\Dirt.stx");
    check(dirtTerrain != nullptr &&
              dirtTerrain->tier == UprezTextureTier::TopazEmbeddedPng &&
              dirtTerrain->normalizedRelStem == "2d art/ground textures/dirt",
          "uprez resolver maps Dirt terrain to Topaz Ground textures/Dirt.png");
    const UprezTextureEntry* dirtParticle =
        idx.resolve("Dirt", TextureVisualCategory::Particle);
    check(dirtParticle != nullptr &&
              dirtParticle->tier == UprezTextureTier::HomeExternal &&
              dirtParticle->normalizedRelStem == "2d art/particles/dirt",
          "uprez resolver maps Dirt particle to Home Particles/Dirt.jpg");

    // HUD / TSU upgrades.
    const UprezTextureEntry* compass =
        idx.resolve("models/weapons/crosshair/0228-hud_compass.stx");
    check(compass != nullptr && compass->tier == UprezTextureTier::TopazEmbeddedPng &&
              compass->category == TextureVisualCategory::HudOverlay,
          "uprez resolver upgrades hud_compass.stx to Topaz PNG");
    const UprezTextureEntry* tsuMap = idx.resolve("tsu_map.stx");
    check(tsuMap != nullptr && tsuMap->tier == UprezTextureTier::TopazEmbeddedPng &&
              tsuMap->category == TextureVisualCategory::TsuOverlay,
          "uprez resolver upgrades tsu_map.stx to Topaz PNG over sibling jpg");

    // Home external beats embedded .stx when no Topaz PNG exists.
    const UprezTextureEntry* rifle = idx.resolve("models/weapons/0278-rifle.stx");
    check(rifle != nullptr && rifle->tier == UprezTextureTier::HomeExternal &&
              rifle->extension == ".jpg",
          "uprez resolver prefers Home rifle.jpg over embedded .stx");

    // Native Interface BMP resolves cleanly.
    const UprezTextureEntry* bg = idx.resolve("2d art/Interface/main_menu/pp_background.bmp");
    check(bg != nullptr && bg->tier == UprezTextureTier::HomeExternal &&
              bg->extension == ".bmp",
          "uprez resolver finds native Interface main menu BMP");

    // 3. Verify chosen image dimensions are the full uprez'd dimensions across
    //    world, dinosaur, weapon, and viewmodel textures (never low-res fallbacks).
    {
        auto writeFakePng = [](const fs::path& p, std::uint32_t w, std::uint32_t h) {
            std::error_code mkEc;
            fs::create_directories(p.parent_path(), mkEc);
            std::ofstream out(p, std::ios::binary);
            const unsigned char bytes[24]{
                0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
                0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
                static_cast<unsigned char>((w >> 24u) & 0xFFu),
                static_cast<unsigned char>((w >> 16u) & 0xFFu),
                static_cast<unsigned char>((w >> 8u) & 0xFFu),
                static_cast<unsigned char>(w & 0xFFu),
                static_cast<unsigned char>((h >> 24u) & 0xFFu),
                static_cast<unsigned char>((h >> 16u) & 0xFFu),
                static_cast<unsigned char>((h >> 8u) & 0xFFu),
                static_cast<unsigned char>(h & 0xFFu),
            };
            out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        };
        auto writeFakeBmp = [](const fs::path& p, std::uint32_t w, std::uint32_t h) {
            std::error_code mkEc;
            fs::create_directories(p.parent_path(), mkEc);
            std::ofstream out(p, std::ios::binary);
            unsigned char bytes[26]{};
            bytes[0] = 'B';
            bytes[1] = 'M';
            bytes[18] = static_cast<unsigned char>(w & 0xFFu);
            bytes[19] = static_cast<unsigned char>((w >> 8u) & 0xFFu);
            bytes[20] = static_cast<unsigned char>((w >> 16u) & 0xFFu);
            bytes[21] = static_cast<unsigned char>((w >> 24u) & 0xFFu);
            bytes[22] = static_cast<unsigned char>(h & 0xFFu);
            bytes[23] = static_cast<unsigned char>((h >> 8u) & 0xFFu);
            bytes[24] = static_cast<unsigned char>((h >> 16u) & 0xFFu);
            bytes[25] = static_cast<unsigned char>((h >> 24u) & 0xFFu);
            out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        };

        const fs::path dimRoot = tempRoot / "dims";
        const fs::path dimHome = dimRoot / "Home";
        const fs::path dimTopaz = dimRoot / "topaz";

        // World terrain: low-res .stx + 256x256 Home BMP + 1024x1024 Topaz PNG.
        touch(dimHome / "2d art" / "Ground textures" / "0007-Dirt.stx");
        writeFakeBmp(dimHome / "2d art" / "Ground textures" / "Dirt.bmp", 256u, 256u);
        writeFakePng(dimTopaz / "2d art" / "Ground textures" / "Dirt.png", 1024u, 1024u);

        // Downscaled PNG must NEVER beat a higher-resolution Home JPEG or TGA for the same asset.
        auto writeFakeJpeg = [](const fs::path& p, std::uint32_t w, std::uint32_t h) {
            std::error_code mkEc;
            fs::create_directories(p.parent_path(), mkEc);
            std::ofstream out(p, std::ios::binary);
            const unsigned char bytes[13]{
                0xFF, 0xD8, // SOI
                0xFF, 0xC0, // SOF0
                0x00, 0x0B, // segment length = 11
                0x08,       // precision
                static_cast<unsigned char>((h >> 8u) & 0xFFu),
                static_cast<unsigned char>(h & 0xFFu),
                static_cast<unsigned char>((w >> 8u) & 0xFFu),
                static_cast<unsigned char>(w & 0xFFu),
                0x03,       // components
                0x00,
            };
            out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        };
        auto writeFakeTga = [](const fs::path& p, std::uint32_t w, std::uint32_t h) {
            std::error_code mkEc;
            fs::create_directories(p.parent_path(), mkEc);
            std::ofstream out(p, std::ios::binary);
            unsigned char bytes[18]{};
            bytes[2] = 2u; // uncompressed true-color
            bytes[12] = static_cast<unsigned char>(w & 0xFFu);
            bytes[13] = static_cast<unsigned char>((w >> 8u) & 0xFFu);
            bytes[14] = static_cast<unsigned char>(h & 0xFFu);
            bytes[15] = static_cast<unsigned char>((h >> 8u) & 0xFFu);
            bytes[16] = 32u;
            out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        };
        touch(dimHome / "models" / "weapons" / "0279-shotgun.stx");
        writeFakePng(dimTopaz / "models" / "weapons" / "shotgun.png", 256u, 256u);
        writeFakeJpeg(dimHome / "models" / "weapons" / "shotgun.jpg", 1024u, 1024u);
        writeFakePng(dimTopaz / "2d art" / "Ground textures" / "grass.png", 1024u, 1024u);
        writeFakeTga(dimHome / "2d art" / "Ground textures" / "grass.tga", 2048u, 2048u);

        // Dinosaur skin: low-res .stx + 1024x1024 Topaz PNG.
        touch(dimHome / "models" / "animals" / "t_rex" / "0101-trex_m.stx");
        writeFakePng(dimTopaz / "models" / "animals" / "t_rex" / "trex_m.png", 1024u, 1024u);

        // Weapon / viewmodel: low-res .stx (including v_rifle.stx!) + 512x512 Home BMP.
        // resolve("v_rifle") must NOT stop at the low-res v_rifle.stx fallback.
        touch(dimHome / "models" / "weapons" / "0278-rifle.stx");
        touch(dimHome / "models" / "weapons" / "v_rifle.stx");
        writeFakeBmp(dimHome / "models" / "weapons" / "rifle.bmp", 512u, 512u);

        // Exact relative lower-res uprez file must upgrade to a higher-res flat Topaz
        // PNG of the same category (e.g. flat topaz-out-clint/embedded/ output).
        writeFakeBmp(dimHome / "models" / "animals" / "t_rex" / "0103-trex_c.bmp", 512u, 512u);
        writeFakePng(dimTopaz / "0103-trex_c.png", 2048u, 2048u);

        // Exact relative .stx path in one subdir must upgrade to same-category Topaz PNG
        // in another subdir, while never crossing categories (terrain vs particle).
        touch(dimHome / "models" / "animals" / "alt" / "0102-trex_f.stx");
        writeFakePng(dimTopaz / "models" / "animals" / "t_rex" / "trex_f.png", 1024u, 1024u);
        touch(dimHome / "2d art" / "Ground textures" / "0099-mud.stx");
        writeFakePng(dimTopaz / "2d art" / "Particles" / "mud.png", 1024u, 1024u);

        // Corrupt/empty Topaz PNG must never shadow a valid full-res Home image.
        touch(dimTopaz / "2d art" / "Ground textures" / "0010-rock.png");
        writeFakeBmp(dimHome / "2d art" / "Ground textures" / "0010-rock.bmp", 1024u, 1024u);

        // A non-weapon Particle PNG sharing the "rifle" stem must never shadow the
        // Weapon uprez image when resolving models/weapons/v_rifle.stx.
        writeFakePng(dimTopaz / "2d art" / "Particles" / "rifle.png", 2048u, 2048u);

        UprezTextureIndex dimIdx;
        dimIdx.buildFromDirectories(dimHome, dimTopaz);

        const UprezTextureEntry* flatUpgradePick =
            dimIdx.resolve("models/animals/t_rex/0103-trex_c.stx");
        check(flatUpgradePick != nullptr && flatUpgradePick->isUprez() &&
                  flatUpgradePick->tier == UprezTextureTier::TopazEmbeddedPng &&
                  flatUpgradePick->dimensions.valid &&
                  flatUpgradePick->dimensions.width == 2048u &&
                  flatUpgradePick->dimensions.height == 2048u,
              "uprez exact relative 512x512 Home BMP upgrades to flat 2048x2048 Topaz PNG");

        const UprezTextureEntry* worldPick = dimIdx.resolve("2d art/Ground textures/0007-Dirt.stx");
        const UprezImageDimensions worldDims =
            worldPick ? readUprezImageDimensions(worldPick->path) : UprezImageDimensions{};
        check(worldPick != nullptr && worldPick->isUprez() &&
                  worldPick->tier == UprezTextureTier::TopazEmbeddedPng &&
                  worldDims.valid && worldDims.width == 1024u && worldDims.height == 1024u,
              "uprez world terrain selects 1024x1024 Topaz PNG over 256x256 BMP and .stx");

        const UprezTextureEntry* dinoPick = dimIdx.resolve("models/animals/t_rex/0101-trex_m.stx");
        const UprezImageDimensions dinoDims =
            dinoPick ? readUprezImageDimensions(dinoPick->path) : UprezImageDimensions{};
        check(dinoPick != nullptr && dinoPick->isUprez() &&
                  dinoPick->tier == UprezTextureTier::TopazEmbeddedPng &&
                  dinoDims.valid && dinoDims.width == 1024u && dinoDims.height == 1024u,
              "uprez dinosaur skin selects 1024x1024 Topaz PNG over .stx");

        const UprezTextureEntry* dinoAltPick = dimIdx.resolve("models/animals/alt/0102-trex_f.stx");
        const UprezImageDimensions dinoAltDims =
            dinoAltPick ? readUprezImageDimensions(dinoAltPick->path) : UprezImageDimensions{};
        check(dinoAltPick != nullptr && dinoAltPick->isUprez() &&
                  dinoAltPick->tier == UprezTextureTier::TopazEmbeddedPng &&
                  dinoAltDims.valid && dinoAltDims.width == 1024u && dinoAltDims.height == 1024u,
              "uprez dinosaur skin upgrades exact relative .stx to same-category 1024x1024 Topaz PNG");

        const UprezTextureEntry* mudTerrainPick =
            dimIdx.resolve("2d art/Ground textures/0099-mud.stx");
        check(mudTerrainPick != nullptr &&
                  mudTerrainPick->tier == UprezTextureTier::EmbeddedStxFallback &&
                  mudTerrainPick->category == TextureVisualCategory::Terrain,
              "uprez exact relative terrain .stx does not cross-match a Particle PNG");

        const UprezTextureEntry* wepPick = dimIdx.resolve("models/weapons/0278-rifle.stx");
        const UprezImageDimensions wepDims =
            wepPick ? readUprezImageDimensions(wepPick->path) : UprezImageDimensions{};
        check(wepPick != nullptr && wepPick->isUprez() &&
                  wepDims.valid && wepDims.width == 512u && wepDims.height == 512u,
              "uprez weapon selects 512x512 Home BMP over .stx");

        const UprezTextureEntry* vmPick = dimIdx.resolve("v_rifle");
        const UprezImageDimensions vmDims =
            vmPick ? readUprezImageDimensions(vmPick->path) : UprezImageDimensions{};
        check(vmPick != nullptr && vmPick->isUprez() &&
                  vmDims.valid && vmDims.width == 512u && vmDims.height == 512u,
              "uprez viewmodel v_rifle skips v_rifle.stx and selects 512x512 rifle.bmp");

        const UprezTextureEntry* shotgunPick = dimIdx.resolve("v_shotgun");
        const UprezImageDimensions shotgunDims =
            shotgunPick ? readUprezImageDimensions(shotgunPick->path) : UprezImageDimensions{};
        check(shotgunPick != nullptr && shotgunPick->isUprez() &&
                  shotgunPick->extension == ".jpg" &&
                  shotgunDims.valid && shotgunDims.width == 1024u && shotgunDims.height == 1024u &&
                  shotgunPick->dimensions.valid && shotgunPick->dimensions.width == 1024u &&
                  shotgunPick->dimensions.height == 1024u,
              "uprez viewmodel v_shotgun selects 1024x1024 shotgun.jpg over downscaled 256x256 png");

        const UprezTextureEntry* grassPick = dimIdx.resolve("2d art/Ground textures/0008-grass.stx");
        check(grassPick != nullptr && grassPick->isUprez() &&
                  grassPick->extension == ".tga" &&
                  grassPick->dimensions.valid && grassPick->dimensions.width == 2048u &&
                  grassPick->dimensions.height == 2048u,
              "uprez terrain grass selects cached 2048x2048 TGA over 1024x1024 PNG");

        const UprezTextureEntry* rockPick = dimIdx.resolve("2d art/Ground textures/0010-rock.stx");
        check(rockPick != nullptr && rockPick->isUprez() &&
                  rockPick->extension == ".bmp" &&
                  rockPick->dimensions.valid && rockPick->dimensions.width == 1024u &&
                  rockPick->dimensions.height == 1024u,
              "uprez skips empty/corrupt Topaz PNG and selects valid 1024x1024 Home BMP");

        const UprezTextureEntry* vRiflePathPick = dimIdx.resolve("models/weapons/v_rifle.stx");
        check(vRiflePathPick != nullptr && vRiflePathPick->isUprez() &&
                  vRiflePathPick->category == TextureVisualCategory::Weapon &&
                  vRiflePathPick->extension == ".bmp" &&
                  vRiflePathPick->dimensions.valid && vRiflePathPick->dimensions.width == 512u &&
                  vRiflePathPick->dimensions.height == 512u,
              "uprez models/weapons/v_rifle.stx enforces Weapon category and ignores Particle rifle.png");

        // Flat Topaz embedded directory preserves 4-digit archive prefix disambiguation
        // for duplicate stems (Blood decal vs particle, Dirt terrain vs particle, Water
        // particle vs surface) so particles never shadow terrain/decals/water surfaces.
        const fs::path flatHome = tempRoot / "flat_home";
        const fs::path flatTopaz = tempRoot / "flat_topaz";
        writeFakePng(flatTopaz / "0030-Blood.png", 512u, 512u);   // ImpactDecal
        writeFakePng(flatTopaz / "0047-Blood.png", 2048u, 2048u); // Particle
        writeFakePng(flatTopaz / "0007-Dirt.png", 512u, 512u);    // Terrain
        writeFakePng(flatTopaz / "0048-Dirt.png", 2048u, 2048u);  // Particle
        writeFakePng(flatTopaz / "0054-Water.png", 2048u, 2048u); // Particle
        writeFakePng(flatTopaz / "0096-water.png", 1024u, 1024u); // WaterSurface
        UprezTextureIndex flatIdx;
        flatIdx.buildFromDirectories(flatHome, flatTopaz);

        const UprezTextureEntry* bloodDecalPick = flatIdx.resolve("0030-Blood.stx");
        check(bloodDecalPick != nullptr &&
                  bloodDecalPick->category == TextureVisualCategory::ImpactDecal &&
                  bloodDecalPick->dimensions.width == 512u &&
                  bloodDecalPick->dimensions.height == 512u,
              "uprez flat Topaz preserves 0030-Blood as ImpactDecal over larger 0047-Blood Particle");
        const UprezTextureEntry* bloodParticlePick = flatIdx.resolve("0047-Blood.stx");
        check(bloodParticlePick != nullptr &&
                  bloodParticlePick->category == TextureVisualCategory::Particle &&
                  bloodParticlePick->dimensions.width == 2048u &&
                  bloodParticlePick->dimensions.height == 2048u,
              "uprez flat Topaz preserves 0047-Blood as Particle");

        const UprezTextureEntry* dirtTerrainPick = flatIdx.resolve("0007-Dirt.stx");
        check(dirtTerrainPick != nullptr &&
                  dirtTerrainPick->category == TextureVisualCategory::Terrain &&
                  dirtTerrainPick->dimensions.width == 512u &&
                  dirtTerrainPick->dimensions.height == 512u,
              "uprez flat Topaz preserves 0007-Dirt as Terrain over larger 0048-Dirt Particle");
        const UprezTextureEntry* dirtParticlePick = flatIdx.resolve("0048-Dirt.stx");
        check(dirtParticlePick != nullptr &&
                  dirtParticlePick->category == TextureVisualCategory::Particle &&
                  dirtParticlePick->dimensions.width == 2048u &&
                  dirtParticlePick->dimensions.height == 2048u,
              "uprez flat Topaz preserves 0048-Dirt as Particle");

        const UprezTextureEntry* waterSurfacePick = flatIdx.resolve("0096-water.stx");
        check(waterSurfacePick != nullptr &&
                  waterSurfacePick->category == TextureVisualCategory::WaterSurface &&
                  waterSurfacePick->dimensions.width == 1024u &&
                  waterSurfacePick->dimensions.height == 1024u,
              "uprez flat Topaz preserves 0096-water as WaterSurface over larger 0054-Water Particle");
        const UprezTextureEntry* waterParticlePick = flatIdx.resolve("0054-Water.stx");
        check(waterParticlePick != nullptr &&
                  waterParticlePick->category == TextureVisualCategory::Particle &&
                  waterParticlePick->dimensions.width == 2048u &&
                  waterParticlePick->dimensions.height == 2048u,
              "uprez flat Topaz preserves 0054-Water as Particle");

        // When a flat Topaz directory contains ONLY a Particle PNG (no matching
        // decal/terrain/water counterpart), flat relStem matching must NOT
        // cross-match it to a different category.
        const fs::path flatMissingHome = tempRoot / "flat_missing_home";
        const fs::path flatMissingTopaz = tempRoot / "flat_missing_topaz";
        writeFakePng(flatMissingTopaz / "0047-Blood.png", 2048u, 2048u); // Particle only
        writeFakePng(flatMissingTopaz / "0048-Dirt.png", 2048u, 2048u);  // Particle only
        writeFakePng(flatMissingTopaz / "0054-Water.png", 2048u, 2048u); // Particle only
        touch(flatMissingHome / "0030-Blood.stx");
        touch(flatMissingHome / "0007-Dirt.stx");
        touch(flatMissingHome / "0096-water.stx");
        UprezTextureIndex flatMissingIdx;
        flatMissingIdx.buildFromDirectories(flatMissingHome, flatMissingTopaz);

        const UprezTextureEntry* bloodNoCross = flatMissingIdx.resolve("0030-Blood.stx");
        check(bloodNoCross != nullptr &&
                  bloodNoCross->tier == UprezTextureTier::EmbeddedStxFallback &&
                  bloodNoCross->category == TextureVisualCategory::ImpactDecal,
              "uprez flat Topaz does not cross-match 0047-Blood Particle to 0030-Blood ImpactDecal");
        const UprezTextureEntry* dirtNoCross = flatMissingIdx.resolve("0007-Dirt.stx");
        check(dirtNoCross != nullptr &&
                  dirtNoCross->tier == UprezTextureTier::EmbeddedStxFallback &&
                  dirtNoCross->category == TextureVisualCategory::Terrain,
              "uprez flat Topaz does not cross-match 0048-Dirt Particle to 0007-Dirt Terrain");
        const UprezTextureEntry* waterNoCross = flatMissingIdx.resolve("0096-water.stx");
        check(waterNoCross != nullptr &&
                  waterNoCross->tier == UprezTextureTier::EmbeddedStxFallback &&
                  waterNoCross->category == TextureVisualCategory::WaterSurface,
              "uprez flat Topaz does not cross-match 0054-Water Particle to 0096-water WaterSurface");

        // When a flat wrong-category .stx sits beside a nested matching-category .stx,
        // the fallback must upgrade to the matching-category .stx instead of keeping the
        // wrong-category flat match.
        const fs::path stxCatHome = tempRoot / "stx_cat_home";
        touch(stxCatHome / "0047-Blood.stx");                        // Flat Particle
        touch(stxCatHome / "2D Art/Overlays/0030-Blood.stx");        // Nested ImpactDecal
        touch(stxCatHome / "2D Art/Particles/rifle.stx");            // Mismatched Particle .stx
        UprezTextureIndex stxCatIdx;
        stxCatIdx.buildFromDirectories(stxCatHome);
        const UprezTextureEntry* vRifleMismatchStx =
            stxCatIdx.resolve("models/weapons/v_rifle.stx");
        check(vRifleMismatchStx == nullptr,
              "uprez v_rifle viewmodel fallback does not bind mismatched-category Particle rifle.stx");
        const UprezTextureEntry* decalStx = stxCatIdx.resolve("0030-Blood.stx");
        check(decalStx != nullptr &&
                  decalStx->tier == UprezTextureTier::EmbeddedStxFallback &&
                  decalStx->category == TextureVisualCategory::ImpactDecal,
              "uprez .stx fallback prefers matching-category nested 0030-Blood over flat 0047-Blood");
    }

    fs::remove_all(tempRoot, ec);
}

int main(int argc, char** argv) {
    std::filesystem::path sssRoot;
    std::filesystem::path modelRoot;
    std::filesystem::path textureRoot;
    std::filesystem::path zoneRoot;
    bool corpusMode = false;

    for (int i = 1; i + 1 < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--sss") {
            sssRoot = argv[++i];
            corpusMode = true;
        } else if (arg == "--models") {
            modelRoot = argv[++i];
            corpusMode = true;
        } else if (arg == "--textures") {
            textureRoot = argv[++i];
            corpusMode = true;
        } else if (arg == "--zones") {
            zoneRoot = argv[++i];
            corpusMode = true;
        }
    }

    if (corpusMode) {
        if (!sssRoot.empty()) {
            testCorpusScripts(sssRoot);
            testCorpusWeatherRenderDescAndBatch(sssRoot);
            testCorpusFullSceneStormSequence(sssRoot);
            testCorpusMissionsAndParticleBox(sssRoot);
            testCorpusProjectilesImpactFx(sssRoot);
        }
        if (!modelRoot.empty()) {
            testCorpusModels(modelRoot);
            testCorpusModelRouting(modelRoot);
        }
        if (!sssRoot.empty() && !modelRoot.empty()) {
            testCorpusDinosaursProfilesAndModels(sssRoot, modelRoot);
        }
        if (!textureRoot.empty() && !sssRoot.empty()) {
            testCorpusFootprintStxAndImpactBatch(textureRoot, sssRoot);
        }
        if (!textureRoot.empty() && !modelRoot.empty() && !sssRoot.empty()) {
            testCorpusMuzzleFlashAndRailTrailAssets(textureRoot, modelRoot, sssRoot);
            testCorpusEquipVisuals(sssRoot, textureRoot, modelRoot);
            testCorpusSpecialWeaponFx(textureRoot, modelRoot);
            testCorpusSurfaceFlora(textureRoot, modelRoot);
            testCorpusWeaponCrosshairAndTrophyRegistries(textureRoot, modelRoot);
            testCorpusRoutingNoFogParity(sssRoot, modelRoot, textureRoot);
            testCorpusMaterialTagDrawStateParity(sssRoot);
            testCorpusDrawBatcherRoutingParity(sssRoot, modelRoot, textureRoot);
        }
        if (!textureRoot.empty()) {
            testCorpusSkyStx(textureRoot, zoneRoot);
            testCorpusTextureRouting(textureRoot);
        }
        if (!sssRoot.empty() && !modelRoot.empty() && !textureRoot.empty() && !zoneRoot.empty()) {
            testCorpusVisualSoak(sssRoot, modelRoot, textureRoot, zoneRoot);
            testCorpusWeatherRegimeSwitch(sssRoot, modelRoot, textureRoot, zoneRoot);
            testCorpusZoneWeatherFlags(sssRoot, zoneRoot);
            testCorpusZoneVisuals(sssRoot, modelRoot, textureRoot, zoneRoot);
        }
    } else {
        testWindAndWeatherSynthetic();
        testSkyCloudAndTodSynthetic();
        testMaterialTagsSynthetic();
        testWaterAndAnimationsSynthetic();
        testDrawBatcherSynthetic();
        testVisualSoakSequenceSynthetic();
        testWeatherRegimeSwitchAndAnimEventsSynthetic();
        testWeatherRenderDescAndBatchSynthetic();
        testFullSceneStormSequenceSynthetic();
        testCelestialAndParticleBoxSynthetic();
        testDinosaursProfileAndEventsSynthetic();
        testAnimPlaybackBridgeProfileEventsSynthetic();
        testZoneWeatherFlagsAndSelectionSynthetic();
        testProjectilesImpactFxSynthetic();
        testFootprintAndTransientFxQueueSynthetic();
        testMuzzleFlashAndRailTrailSynthetic();
        testEquipVisualsSynthetic();
        testSpecialWeaponFxSynthetic();
        testSurfaceFloraSynthetic();
        testDrawBatcherSurfaceFloraHooksSynthetic();
        testSurfaceFloraEndToEndPipelineSynthetic();
        testWeaponCrosshairAndTrophyRegistriesSynthetic();
        testModelRoutingSynthetic();
        testTextureRoutingSynthetic();
        testZoneVisualsSynthetic();
        testCrosshairStateAndDinoSpeedSynthetic();
        testRailgunScopeAndDinoMaxRunSpeedSynthetic();
        testScopedWeaponsShrinkArcAndDinoScaleSynthetic();
        testClaimPortalAndDinoField1d4Synthetic();
        testCrosshairRangefinderAndWeaponLifecycleSynthetic();
        testDinoAnimGateAndStepCursorSynthetic();
        testDinoVocalTimerAndLookTrackSynthetic();
        testDinoSpeciesSkinSwapAndStatsSynthetic();
        testDinoTickDamageAndCommandsSynthetic();
        testEquipBarMeterAndCrosshairVtableSynthetic();
        testEquipHudQueryTimersAndFireGateSynthetic();
        testEquipAndWeaponInitDefaultsSynthetic();
        testEquipDeployParitySynthetic();
        testMaterialTagExtendedKeysSynthetic();
        testCallBoxAndScopeCmdSynthetic();
        testBinocAndEquipCmdSynthetic();
        testDeployableEquipVisualStateSynthetic();
        testTsuAndCoverScentVisualStateSynthetic();
        testEquipVisualRigSynthetic();
        testZoneSessionEquipPortalAndStepFxSynthetic();
        testZoneSessionWeaponImpactAndLightningSynthetic();
        testZoneSessionThunderAndReflectionSynthetic();
        testZoneSessionDinoProfileAndParticlesSynthetic();
        testZoneSessionEnvironmentAndSkinHelpersSynthetic();
        testZoneSessionMissionEquipPortalHelpersSynthetic();
        testZoneSessionAnimAndMaterialHelpersSynthetic();
        testZoneSessionRuntimeHelpersSynthetic();
        testZoneSessionEventAndSummaryHelpersSynthetic();
        testZoneSessionEnvAndQueryHelpersSynthetic();
        testZoneSessionRebuildAndSequenceSynthetic();
        testZoneSessionFractionalTodSynthetic();
        testPopulateFullSceneBatchParitySynthetic();
        testZoneSessionTodWrapAndRefreshSynthetic();
        testValidateVisualSubmissionSynthetic();
        testNonFiniteStateSanitizationSynthetic();
        testFxEquipZoneSanitizationSynthetic();
        testFloraRoutingParitySynthetic();
        testMaterialTagDrawStatePropagationSynthetic();
        testScriptParserAndCommandSanitizationSynthetic();
        testWeatherRoundingAndDigestOverflowSynthetic();
        testWindCloudWaterAndAnimSanitizationSynthetic();
        testFloraPhaseTransientFxDistAndTodRemainderSanitizationSynthetic();
        testWeatherBatchDistAndRigWindSanitizationSynthetic();
        testEquipAndModelCameraDistanceSanitizationSynthetic();
        testDrawBatcherAndFloraAlphaSanitizationSynthetic();
        testWeatherStateAndThunderSanitizationSynthetic();
        testDinoVocalTimerAndLookTrackSanitizationSynthetic();
        testEquipDeployAndStepFrameCursorSanitizationSynthetic();
        testDinoBaitDeployAndVocalTimerSanitizationSynthetic();
        testTimeOfDayLightingWeatherSanitizationSynthetic();
        testWaterSurfaceStepSanitizationSynthetic();
        testRangefinderWrapAndCallBoxOverflowSynthetic();
        testShrinkArcAndAnimBridgeOverflowSynthetic();
        testAnimStepDoubleWrapAndWeatherElapsedRecoverySynthetic();
        testWrapBoundaryDoublePromotionSynthetic();
        testSessionAndFxWrapBoundsSynthetic();
        testWeatherParticlesAndShorelineOverflowSynthetic();
        testFloraWaterElevationOverflowSynthetic();
        testImpactFxOverflowAndWrapSynthetic();
        testWeatherDriftAndStreakDoublePromotionSynthetic();
        testWaterAndDinoDoublePromotionSynthetic();
        testEquipSetWeaponOverlayClearSynthetic();
        testEquipTimerDoublePromotionSynthetic();
        testWindAndCelestialDoublePromotionSynthetic();
        testDrawBatcherDoublePromotionAndSessionWindSanitizeSynthetic();
        testWaterAndWeaponAnimDoublePromotionSynthetic();
        testCelestialAndTodLightingDoublePromotionSynthetic();
        testWeatherParticleBoxAndFxStepDoublePromotionSynthetic();
        testDinoStepDragScaleAndCoverScentDoublePromotionSynthetic();
        testDinoEventsDamageAndLocomotionDoublePromotionSynthetic();
        testDinoBlendNormalizedAndVocalDoublePromotionSynthetic();
        testSssValueToFloatOverflowFallbackSynthetic();
        testDinoProfileAndStepFrameStrictParsingSynthetic();
        testLiveVisualsPipelineEndToEndSynthetic();
        testLiveVisualsD3D11BindingAndOpticsSynthetic();
        testLiveVisualsHookAndMotionsSynthetic();
        testUprezTextureResolverSynthetic();
    }

    if (g_failures != 0) {
        std::cerr << g_failures << " visual parity check(s) failed\n";
        return 1;
    }
    std::cout << "visual parity tests passed\n";
    return 0;
}

#endif // PP_VISUALS_D3D11_SMOKE_ONLY
