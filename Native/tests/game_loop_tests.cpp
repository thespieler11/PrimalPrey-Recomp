#ifdef DrawState
#undef DrawState
#endif

#include "core/boundary_fog.hpp"
#include "core/scene.hpp"
#include "renderer/field_runtime.hpp"
#include "renderer/game_loop.hpp"
#include "renderer/live_subsystem_hooks.hpp"
#include "renderer/walk_runtime.hpp"

#if defined(_WIN32) && defined(_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#ifdef DrawState
#undef DrawState
#endif
#include "renderer/actor_playback.hpp"
#include "renderer/d3d11.hpp"
#include "renderer/placed_models.hpp"
#include "visuals/d3d11_visuals_adapter.hpp"
#endif

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void requireCond(bool cond, const char* expr, int line) {
    if (!cond) {
        std::ostringstream oss;
        oss << "game_loop_tests failed at line " << line << ": " << expr;
        throw std::runtime_error(oss.str());
    }
}

#define GL_REQUIRE(cond) requireCond((cond), #cond, __LINE__)

struct SmapBytes {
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
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(const char* s, std::size_t n) {
        u16(static_cast<std::uint16_t>(n));
        raw(s, n);
    }
};

pp::ZoneMap makeSyntheticTerrainMap() {
    SmapBytes b;
    b.raw("SMAP", 4u);
    b.u16(0x0202u);
    b.u32(1u);
    b.u32(1u);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14u);
    b.u32(0u);
    b.u16(5u);
    b.u32(66u);
    b.u32(1u);
    b.str("PlayerStart", 11u);
    b.f32(40.0f);
    b.f32(40.0f);
    b.f32(1.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(29u);
    b.u16(7u); b.u32(4u); b.u32(0u);
    b.u16(10u); b.u32(4u); b.u32(0u);
    b.u16(12u); b.u32(8u); b.u32(0u); b.u32(0u);
    b.u16(13u); b.u32(4u); b.u32(0u);
    b.u16(15u); b.u32(4u); b.u16(0u);
    b.u16(16u); b.u32(4u); b.u32(0u);
    b.u16(18u); b.u32(6u); b.u32(1u); b.u16(0u);
    b.u16(20u); b.u32(1u); b.u8(0u);
    b.u16(21u); b.u32(1u); b.u8(0u);
    b.u16(22u); b.u32(0u); b.u32(0u);
    b.u16(23u); b.u32(4u); b.u32(0u);
    b.u8(2u);

    pp::Reader reader(b.data);
    pp::ZoneMap map(reader);
    map.header.width = 12;
    map.header.height = 12;
    map.header.scale = 8.0f;
    map.vertices.clear();
    map.triangles.clear();
    map.cells.assign(12u * 12u, {});
    for (int z = 0; z < 12; ++z) {
        for (int x = 0; x < 12; ++x) {
            pp::ZoneMap::Vertex v{};
            v.position = pp::Point{
                static_cast<float>(x) * map.header.scale,
                0.0f,
                static_cast<float>(z) * map.header.scale,
            };
            map.vertices.push_back(v);
        }
    }
    for (unsigned z = 0u; z < 11u; ++z) {
        for (unsigned x = 0u; x < 11u; ++x) {
            const unsigned i0 = z * 12u + x;
            const unsigned i1 = i0 + 1u;
            const unsigned i2 = i0 + 12u;
            const unsigned i3 = i2 + 1u;
            const unsigned t0 = static_cast<unsigned>(map.triangles.size());
            pp::ZoneMap::Triangle tri0{};
            tri0.code = 0x07u;
            tri0.vertices = {i0, i2, i1};
            map.triangles.push_back(tri0);
            const unsigned t1 = static_cast<unsigned>(map.triangles.size());
            pp::ZoneMap::Triangle tri1{};
            tri1.code = 0x07u;
            tri1.vertices = {i1, i2, i3};
            map.triangles.push_back(tri1);
            map.cells[z * 12u + x] = {t0, t1};
        }
    }
    return map;
}

pp::BoundaryFogPolicy makeSyntheticBoundaryFog() {
    const std::vector<pp::BoundaryPoint2D> poly{
        {0.0f, 0.0f},
        {88.0f, 0.0f},
        {88.0f, 88.0f},
        {0.0f, 88.0f},
    };
    pp::BoundaryViewFogConfig cfg{};
    cfg.original = {40.0f, 120.0f, 130.0f};
    cfg.custom = {100.0f, 300.0f, 340.0f};
    cfg.color = {0.5f, 0.65f, 0.85f};
    cfg.blendWidth = 20.0f;
    cfg.farClipConstraint = pp::BoundaryFarClipConstraint::AtLeastFogEnd;
    return pp::BoundaryFogPolicy(pp::BoundaryZonePolygon(poly), cfg, 15.0f);
}

struct RecordingHook final : pp::IGameLoopHooks {
    RecordingHook(std::string t, std::vector<std::string>* l) : tag(std::move(t)), log(l) {}
    std::string tag;
    std::vector<std::string>* log = nullptr;
    std::uint32_t lastResizeW = 0u;
    std::uint32_t lastResizeH = 0u;
    int initCount = 0;
    int beforeStepCount = 0;
    int afterStepCount = 0;
    int renderWorldCount = 0;
    int renderOverlayCount = 0;
    int presentCount = 0;
    int shutdownCount = 0;

    bool onInit(const pp::GameLoopFrameContext&) override {
        ++initCount;
        if (log) log->push_back("init:" + tag);
        return true;
    }
    void onResize(std::uint32_t w, std::uint32_t h) override {
        lastResizeW = w;
        lastResizeH = h;
        if (log) log->push_back("resize:" + tag);
    }
    void onBeforeStep(pp::GameLoopFrameContext&, pp::FieldTickInput&) override {
        ++beforeStepCount;
        if (log) log->push_back("before:" + tag);
    }
    void onAfterStep(const pp::GameLoopFrameContext&) override {
        ++afterStepCount;
        if (log) log->push_back("after:" + tag);
    }
    void onRenderWorld(const pp::GameLoopFrameContext&) override {
        ++renderWorldCount;
        if (log) log->push_back("world:" + tag);
    }
    void onRenderOverlay(const pp::GameLoopFrameContext&) override {
        ++renderOverlayCount;
        if (log) log->push_back("overlay:" + tag);
    }
    void onPresent(const pp::GameLoopFrameContext&) override {
        ++presentCount;
        if (log) log->push_back("present:" + tag);
    }
    void onShutdown() override {
        ++shutdownCount;
        if (log) log->push_back("shutdown:" + tag);
    }
};

void testCliParser() {
    auto def = pp::parseGameLoopCli({});
    GL_REQUIRE(def.mode == pp::GameLoopMode::Interactive);
    GL_REQUIRE(def.width == 1280u && def.height == 720u);

    auto ver = pp::parseGameLoopCli({L"--verify"});
    GL_REQUIRE(ver.mode == pp::GameLoopMode::Verify);

    auto smoke = pp::parseGameLoopCli({L"--smoke", L"--width", L"800", L"--height", L"600"});
    GL_REQUIRE(smoke.mode == pp::GameLoopMode::Headless);
    GL_REQUIRE(smoke.smoke);
    GL_REQUIRE(smoke.headlessFrames >= 1u);
    GL_REQUIRE(smoke.width == 800u && smoke.height == 600u);

    auto hl = pp::parseGameLoopCli(
        {L"--headless-frames", L"12", L"--zone", L"cretaceous24.zon",
         L"--mission", L"T-Rex", L"--seed", L"42", L"--no-warp"});
    GL_REQUIRE(hl.mode == pp::GameLoopMode::Headless);
    GL_REQUIRE(hl.headlessFrames == 12u);
    GL_REQUIRE(hl.zoneName == L"cretaceous24.zon");
    GL_REQUIRE(hl.missionName == L"T-Rex");
    GL_REQUIRE(hl.huntSeed == 42u);
    GL_REQUIRE(hl.noWarp);

    auto prep = pp::parseGameLoopCli(
        {L"--prepare-source", L"Primal-Prey-V100.iso",
         L"--data-dir", L"prepared",
         L"--uprez-dir", L"uprez"});
    GL_REQUIRE(prep.mode == pp::GameLoopMode::PrepareSource);
    GL_REQUIRE(prep.prepareSource == L"Primal-Prey-V100.iso");
    GL_REQUIRE(prep.dataDir == L"prepared");
    GL_REQUIRE(prep.uprezDir == L"uprez");

    auto play = pp::parseGameLoopCli({L"--game-dir", L"game_root", L"--play"});
    GL_REQUIRE(play.mode == pp::GameLoopMode::Interactive);
    GL_REQUIRE(play.gameDir == L"game_root");

    auto playHome = pp::parseGameLoopCli({L"--home", L"game_root/Home", L"--play"});
    GL_REQUIRE(playHome.mode == pp::GameLoopMode::Interactive);
    GL_REQUIRE(playHome.homeOverride == L"game_root/Home");
}

void testHookOrderAndLiveStepper() {
    pp::ZoneMap map = makeSyntheticTerrainMap();
    map.textures = {"synthetic_terrain.stx"};
    map.layerAttributes.clear();
    const std::array<std::uint8_t, 3> white{255u, 255u, 255u};
    for (pp::ZoneMap::Triangle& tri : map.triangles) {
        tri.layers = {0u};
        tri.colors = {white, white, white};
        tri.firstLayer = map.layerAttributes.size();
        pp::ZoneMap::LayerAttributes attrs{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const auto& p = map.vertices[tri.vertices[c]].position;
            attrs.corners[c] = {p.x * 0.05f, p.z * 0.05f, 255u};
        }
        map.layerAttributes.push_back(attrs);
    }
    const pp::BoundaryFogPolicy fog = makeSyntheticBoundaryFog();

    pp::WalkRuntimeConfig walkCfg{};
    walkCfg.session.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {88.0f, 0.0f}, {88.0f, 88.0f}, {0.0f, 88.0f},
    };
    pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map, walkCfg);
    pp::FieldRuntime fieldRuntime = pp::FieldRuntime::create(walkRuntime);

    std::vector<std::string> log;
    RecordingHook appShell{"W5", &log};
    RecordingHook menusSaves{"W3", &log};
    RecordingHook visuals{"W4", &log};
    RecordingHook audioHud{"W2", &log};

    pp::GameLoopStepper stepper;
    stepper.hooks().appShell = &appShell;
    stepper.hooks().menusSaves = &menusSaves;
    stepper.hooks().visuals = &visuals;
    stepper.hooks().audioHud = &audioHud;

    pp::GameLoopConfig cfg{};
    cfg.width = 640u;
    cfg.height = 360u;
    cfg.fixedDtSeconds = 1.0 / 60.0;
    cfg.maxFrameDtSeconds = 0.10;
    cfg.maxSubstepsPerFrame = 4u;

    GL_REQUIRE(stepper.initialize(cfg, &fieldRuntime, &walkRuntime, &fog));
    GL_REQUIRE(log.size() == 4u);
    GL_REQUIRE(log[0] == "init:W5");
    GL_REQUIRE(log[1] == "init:W3");
    GL_REQUIRE(log[2] == "init:W4");
    GL_REQUIRE(log[3] == "init:W2");

    // Step 1/30s => exactly 2 fixed 60 Hz substeps.
    log.clear();
    int coreDrawCount = 0;
    int presentCbCount = 0;
    pp::FieldTickInput moveIn{};
    moveIn.focused = true;
    moveIn.walk.forward = true;
    const auto ctx1 = stepper.runFrame(
        1.0 / 30.0,
        moveIn,
        true,
        [&](const pp::GameLoopFrameContext&) { ++coreDrawCount; },
        [&](const pp::GameLoopFrameContext&) { ++presentCbCount; });

    GL_REQUIRE(ctx1.simStepsThisFrame == 2u);
    GL_REQUIRE(coreDrawCount == 1);
    GL_REQUIRE(presentCbCount == 1);
    GL_REQUIRE(stepper.stats().simStepsTotal == 2u);
    GL_REQUIRE(stepper.stats().framesRendered == 1u);
    GL_REQUIRE(stepper.stats().presentCount == 1u);
    GL_REQUIRE(appShell.renderWorldCount == 1 && audioHud.renderOverlayCount == 1);

    // Pause freezes simulation steps while still rendering overlay & presenting.
    stepper.setPaused(true);
    const auto ctxPaused = stepper.runFrame(
        0.05,
        moveIn,
        true,
        [&](const pp::GameLoopFrameContext&) { ++coreDrawCount; },
        [&](const pp::GameLoopFrameContext&) { ++presentCbCount; });
    GL_REQUIRE(ctxPaused.paused);
    GL_REQUIRE(ctxPaused.simStepsThisFrame == 0u);
    GL_REQUIRE(stepper.stats().simStepsTotal == 2u);
    GL_REQUIRE(coreDrawCount == 2 && presentCbCount == 2);

    // Resume and verify huge dt is clamped to maxSubstepsPerFrame (4).
    stepper.setPaused(false);
    const auto ctxClamped = stepper.runFrame(
        5.0,
        moveIn,
        true,
        [&](const pp::GameLoopFrameContext&) { ++coreDrawCount; },
        [&](const pp::GameLoopFrameContext&) { ++presentCbCount; });
    GL_REQUIRE(ctxClamped.simStepsThisFrame == 4u);
    GL_REQUIRE(stepper.stats().simStepsTotal == 6u);

    // Zero-size resize is ignored; valid resize updates all hooks.
    stepper.notifyResize(0u, 0u);
    GL_REQUIRE(stepper.stats().resizeCount == 0u);
    stepper.notifyResize(800u, 600u);
    GL_REQUIRE(stepper.stats().resizeCount == 1u);
    GL_REQUIRE(appShell.lastResizeW == 800u && appShell.lastResizeH == 600u);
    GL_REQUIRE(audioHud.lastResizeW == 800u && audioHud.lastResizeH == 600u);

    // Shutdown runs in reverse slot order.
    log.clear();
    stepper.shutdown();
    GL_REQUIRE(log.size() == 4u);
    GL_REQUIRE(log[0] == "shutdown:W2");
    GL_REQUIRE(log[1] == "shutdown:W4");
    GL_REQUIRE(log[2] == "shutdown:W3");
    GL_REQUIRE(log[3] == "shutdown:W5");
}

#if defined(_WIN32) && defined(_WIN64)
void testSwapChainOffscreenAndFramePipeline() {
    using namespace pp::d3d11;
    ComRef<ID3D11Device> device;
    ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
    std::string err;
    GL_REQUIRE(SUCCEEDED(createD3D11Device(device, context, level, true, &err)));
    GL_REQUIRE(level >= D3D_FEATURE_LEVEL_11_0);

    SwapChainTarget target;
    GL_REQUIRE(SUCCEEDED(target.initializeOffscreen(device.get(), context.get(), 320u, 240u)));
    GL_REQUIRE(target.isInitialized() && target.isOffscreen());
    GL_REQUIRE(target.width() == 320u && target.height() == 240u);
    GL_REQUIRE(target.rtv() != nullptr && target.dsv() != nullptr);

    ProductionD3D11Submitter submitter;
    GL_REQUIRE(SUCCEEDED(submitter.initialize(device.get(), context.get())));

    pp::ZoneMap map = makeSyntheticTerrainMap();
    map.textures = {"synthetic_terrain.stx"};
    map.layerAttributes.clear();
    const std::array<std::uint8_t, 3> white{255u, 255u, 255u};
    for (pp::ZoneMap::Triangle& tri : map.triangles) {
        tri.layers = {0u};
        tri.colors = {white, white, white};
        tri.firstLayer = map.layerAttributes.size();
        pp::ZoneMap::LayerAttributes attrs{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const auto& p = map.vertices[tri.vertices[c]].position;
            attrs.corners[c] = {p.x * 0.05f, p.z * 0.05f, 255u};
        }
        map.layerAttributes.push_back(attrs);
    }
    const pp::BoundaryFogPolicy fog = makeSyntheticBoundaryFog();

    pp::WalkRuntimeConfig walkCfg{};
    walkCfg.session.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {88.0f, 0.0f}, {88.0f, 88.0f}, {0.0f, 88.0f},
    };
    pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map, walkCfg);
    pp::FieldRuntime fieldRuntime = pp::FieldRuntime::create(walkRuntime);

    // 1x1 texture SRV for terrain submission.
    const std::uint32_t texel = 0xFF447744u;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = 1u;
    td.Height = 1u;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initData{&texel, sizeof(texel), 0u};
    ComRef<ID3D11Texture2D> tex;
    ComRef<ID3D11ShaderResourceView> srv;
    GL_REQUIRE(SUCCEEDED(device->CreateTexture2D(&td, &initData, tex.put())));
    GL_REQUIRE(SUCCEEDED(device->CreateShaderResourceView(tex.get(), nullptr, srv.put())));

    pp::DrawState baseState{};
    baseState.depth = pp::DepthMode::ReadWrite;
    baseState.alpha = pp::AlphaMode::Opaque;
    baseState.cull = pp::CullMode::None;
    baseState.vertexColor = pp::VertexColorMode::ModulateRgb;

    pp::ZoneSceneOptions sceneOpts{};
    sceneOpts.defaultState = baseState;
    sceneOpts.missingMaterial = pp::MissingMaterialPolicy::AllowUnbound;
    sceneOpts.grouping = pp::BatchGrouping::ByLayerAndMaterial;
    sceneOpts.textureBindings.push_back(pp::MaterialBinding{
        pp::TextureRef{0u, true, map.textures[0]},
        baseState,
    });
    pp::SceneBatchList scene = pp::buildZoneScene(map, sceneOpts);
    GL_REQUIRE(!scene.batches.empty());

    pp::GameLoopStepper stepper;
    pp::GameLoopConfig cfg{};
    cfg.width = 320u;
    cfg.height = 240u;

    struct DiagCaptureHook final : pp::IGameLoopHooks {
        bool sawInit = false;
        std::string zoneName;
        std::size_t batchCount = 0u;
        std::size_t skyboxFaces = 0u;
        std::size_t placedInstances = 0u;
        std::size_t placedBatches = 0u;
        std::size_t modelTextures = 0u;
        std::size_t actorInstances = 0u;
        std::size_t actorBatches = 0u;
        std::string skyStem;
        bool onInit(const pp::GameLoopFrameContext& ctx) override {
            sawInit = true;
            zoneName = ctx.activeZoneName;
            batchCount = ctx.terrainBatchCount;
            skyboxFaces = ctx.loadedSkyboxFaces;
            placedInstances = ctx.placedModelInstances;
            placedBatches = ctx.placedModelBatches;
            modelTextures = ctx.loadedModelTextures;
            actorInstances = ctx.actorInstances;
            actorBatches = ctx.actorBatches;
            skyStem = ctx.skyboxStem;
            return true;
        }
    } diagHook;
    stepper.hooks().visuals = &diagHook;

    pp::PlacedModelScene emptyPlacedScene{};
    pp::ActorPlaybackScene emptyActors{};
    pp::d3d11::PlacedModelGpuCache placedCache{};

    pp::GameLoopFrameContext initCtx{};
    initCtx.activeZoneName = "synthetic_terrain";
    initCtx.terrainBatchCount = scene.batches.size();
    initCtx.realBoundaryLoop = false;
    initCtx.loadedRealTextures = 0u;
    initCtx.loadedSkyboxFaces = pp::kSkyFaceCount;
    initCtx.placedModelInstances = emptyPlacedScene.stats.assembledPlacements;
    initCtx.placedModelBatches = emptyPlacedScene.batches.size();
    initCtx.loadedModelTextures = 0u;
    initCtx.actorInstances = emptyActors.actorCount();
    initCtx.actorBatches = emptyActors.totalBatchCount();
    initCtx.skyboxStem = "day";
    GL_REQUIRE(stepper.initialize(cfg, &fieldRuntime, &walkRuntime, &fog, initCtx));
    GL_REQUIRE(diagHook.sawInit);
    GL_REQUIRE(diagHook.zoneName == "synthetic_terrain");
    GL_REQUIRE(diagHook.batchCount == scene.batches.size());
    GL_REQUIRE(diagHook.skyboxFaces == pp::kSkyFaceCount);
    GL_REQUIRE(diagHook.placedInstances == 0u);
    GL_REQUIRE(diagHook.placedBatches == 0u);
    GL_REQUIRE(diagHook.modelTextures == 0u);
    GL_REQUIRE(diagHook.actorInstances == 0u);
    GL_REQUIRE(diagHook.actorBatches == 0u);
    GL_REQUIRE(diagHook.skyStem == "day");

    const std::array<float, 4> clearColor{0.50f, 0.67f, 0.84f, 1.0f};
    const std::array<float, 3> zenith{0.22f, 0.42f, 0.72f};

    auto renderOnce = [&]() {
        pp::FieldTickInput in{};
        in.focused = true;
        stepper.runFrame(
            1.0 / 60.0,
            in,
            true,
            [&](const pp::GameLoopFrameContext&) {
                GL_REQUIRE(SUCCEEDED(target.beginFrame(clearColor)));
                const pp::ZoneWalkFrame wf = walkRuntime.currentFrame();
                const auto pt = target.passTarget(
                    &fog,
                    pp::BoundaryPoint2D{wf.cameraPose.eye.x, wf.cameraPose.eye.z},
                    BoundaryFogRangePolicy::EnforceMandatoryClamp);
                const pp::SkyVec3 lookDir{
                    wf.cameraPose.lookDirection.x,
                    wf.cameraPose.lookDirection.y,
                    wf.cameraPose.lookDirection.z,
                };
                const auto skyBasis = pp::makeSkyCameraBasis(
                    lookDir,
                    pp::SkyVec3{wf.cameraPose.up.x, wf.cameraPose.up.y, wf.cameraPose.up.z});
                GL_REQUIRE(skyBasis.has_value());
                pp::d3d11::BoundarySkyboxParams skyParams{};
                for (std::size_t fi = 0u; fi < pp::kSkyFaceCount; ++fi) {
                    skyParams.faceSrvs[fi] = srv.get();
                }
                skyParams.cameraBasis = *skyBasis;
                skyParams.verticalFovRadians = 0.959931f;
                skyParams.aspectRatio =
                    static_cast<float>(target.width()) / static_cast<float>(target.height());
                skyParams.fallbackZenith = zenith;
                skyParams.uvBounds = pp::kSkyUvUnit;
                const HRESULT skyHr = submitter.drawBoundarySkybox(pt, skyParams);
                if (FAILED(skyHr)) {
                    std::cerr << "drawBoundarySkybox hr=0x" << std::hex << skyHr
                              << " err=" << submitter.lastError() << "\n";
                }
                GL_REQUIRE(SUCCEEDED(skyHr));
                const pp::WalkFrameView view = fieldRuntime.buildFrameView(
                    wf, fog, target.width(), target.height(), 55.0, 1.0);
                for (pp::DrawBatch& batch : scene.batches) {
                    batch.viewProjection = view.matrices.viewProjection;
                    const HRESULT batchHr = submitter.submitBatch(pt, batch, srv.get());
                    if (FAILED(batchHr)) {
                        std::cerr << "submitBatch hr=0x" << std::hex << batchHr
                                  << " err=" << submitter.lastError() << "\n";
                    }
                    GL_REQUIRE(SUCCEEDED(batchHr));
                }
                pp::d3d11::PlacedModelSubmitStats pmStats{};
                GL_REQUIRE(SUCCEEDED(pp::d3d11::submitPlacedModelPass(
                    submitter, pt, emptyPlacedScene, placedCache,
                    pp::ModelPassFilter::OpaqueAndAlphaTest, &pmStats, true)));
                GL_REQUIRE(pmStats.batchesSubmitted == 0u);

                pp::d3d11::PlacedModelSubmitStats actorStats{};
                emptyActors.advance(1.0 / 60.0);
                emptyActors.updateFrame(view.matrices.viewProjection, wf.cameraPose.eye, nullptr);
                GL_REQUIRE(SUCCEEDED(pp::d3d11::submitAnimatedActorPass(
                    submitter, pt, emptyActors, placedCache,
                    pp::ModelPassFilter::OpaqueAndAlphaTest, &actorStats, true)));
                GL_REQUIRE(actorStats.batchesSubmitted == 0u);
            },
            [&](const pp::GameLoopFrameContext&) {
                GL_REQUIRE(SUCCEEDED(target.present(0u, 0u)));
            },
            device.get(),
            context.get(),
            target.rtv(),
            target.dsv(),
            &submitter);
    };

    renderOnce();
    GL_REQUIRE(target.frameCount() == 1u);

    // Resize to 640x360 and render again.
    GL_REQUIRE(SUCCEEDED(target.resize(640u, 360u)));
    stepper.notifyResize(640u, 360u);
    GL_REQUIRE(target.width() == 640u && target.height() == 360u);
    renderOnce();
    GL_REQUIRE(target.frameCount() == 2u);

    // Minimized 0x0 resize returns S_FALSE and preserves active 640x360 views.
    GL_REQUIRE(target.resize(0u, 0u) == S_FALSE);
    GL_REQUIRE(target.width() == 640u && target.height() == 360u);
    GL_REQUIRE(target.rtv() != nullptr && target.dsv() != nullptr);

    stepper.shutdown();
    submitter.reset();
    target.reset();
    GL_REQUIRE(!target.isInitialized());
}
#endif

} // namespace

void glFidelityEquipStarterWeapon(pp::ui::LiveMenuIntegration* m);

void testLiveSubsystemHooksFullRoute() {
    pp::ZoneMap map = makeSyntheticTerrainMap();
    map.textures = {"synthetic_terrain.stx"};
    map.layerAttributes.clear();
    const std::array<std::uint8_t, 3> white{255u, 255u, 255u};
    for (pp::ZoneMap::Triangle& tri : map.triangles) {
        tri.layers = {0u};
        tri.colors = {white, white, white};
        tri.firstLayer = map.layerAttributes.size();
        pp::ZoneMap::LayerAttributes attrs{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const auto& p = map.vertices[tri.vertices[c]].position;
            attrs.corners[c] = {p.x * 0.05f, p.z * 0.05f, 255u};
        }
        map.layerAttributes.push_back(attrs);
    }
    const pp::BoundaryFogPolicy fog = makeSyntheticBoundaryFog();

    pp::WalkRuntimeConfig walkCfg{};
    walkCfg.session.sampler.explicitBoundaryPolygon = {
        {0.0f, 0.0f}, {88.0f, 0.0f}, {88.0f, 88.0f}, {0.0f, 88.0f},
    };
    pp::WalkRuntime walkRuntime = pp::WalkRuntime::create(map, walkCfg);
    pp::FieldRuntime fieldRuntime = pp::FieldRuntime::create(walkRuntime);

    pp::AppShellHook appShellHook;
    pp::MenusSavesHook menusSavesHook;
    pp::VisualsHook visualsHook;
    pp::AudioHudHook audioHudHook;
    appShellHook.setHeadless(true);
    appShellHook.setEnableXInput(false);
    audioHudHook.setUseWasapiIfAvailable(false);

    pp::GameLoopStepper stepper;
    stepper.hooks().appShell = &appShellHook;
    stepper.hooks().menusSaves = &menusSavesHook;
    stepper.hooks().visuals = &visualsHook;
    stepper.hooks().audioHud = &audioHudHook;

    pp::GameLoopConfig cfg{};
    cfg.width = 640u;
    cfg.height = 360u;
    cfg.fixedDtSeconds = 1.0 / 60.0;
    cfg.maxFrameDtSeconds = 0.10;
    cfg.startInPlaying = false; // Boot straight to Main Menu.

#if defined(_WIN32) && defined(_WIN64)
    pp::d3d11::ComRef<ID3D11Device> device;
    pp::d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    GL_REQUIRE(SUCCEEDED(pp::d3d11::createD3D11Device(device, context, level, true, nullptr)));
    pp::d3d11::SwapChainTarget target;
    GL_REQUIRE(SUCCEEDED(target.initializeOffscreen(device.get(), context.get(), cfg.width, cfg.height)));
    pp::d3d11::ProductionD3D11Submitter submitter;
    GL_REQUIRE(SUCCEEDED(submitter.initialize(device.get(), context.get())));
    pp::GameLoopFrameContext initCtx{};
    initCtx.d3dDevice = device.get();
    initCtx.d3dContext = context.get();
    initCtx.backBufferRtv = target.rtv();
    initCtx.depthDsv = target.dsv();
    initCtx.rendererSubmitter = &submitter;
    GL_REQUIRE(stepper.initialize(cfg, &fieldRuntime, &walkRuntime, &fog, initCtx));
    GL_REQUIRE(audioHudHook.isOverlayInitialized());
#else
    GL_REQUIRE(stepper.initialize(cfg, &fieldRuntime, &walkRuntime, &fog));
#endif

    GL_REQUIRE(appShellHook.isInitialized());
    GL_REQUIRE(menusSavesHook.isInitialized());
    GL_REQUIRE(visualsHook.isInitialized());
    GL_REQUIRE(audioHudHook.isInitialized());
    GL_REQUIRE(stepper.phase() == pp::GameLoopPhase::Menu);

    auto runOne = [&](double dt, const pp::FieldTickInput& in) {
        return stepper.runFrame(
            dt,
            in,
            true,
            [&](const pp::GameLoopFrameContext&) {
#if defined(_WIN32) && defined(_WIN64)
                GL_REQUIRE(SUCCEEDED(target.beginFrame(cfg.clearColor)));
#endif
            },
            [&](const pp::GameLoopFrameContext&) {
#if defined(_WIN32) && defined(_WIN64)
                GL_REQUIRE(SUCCEEDED(target.present(0u, 0u)));
#endif
            }
#if defined(_WIN32) && defined(_WIN64)
            , device.get(), context.get(), target.rtv(), target.dsv(), &submitter
#endif
        );
    };

    // 1. Main Menu
    pp::FieldTickInput idleIn{};
    idleIn.focused = true;
    (void)runOne(1.0 / 60.0, idleIn);
    GL_REQUIRE(menusSavesHook.currentScreen() == pp::ui::ScreenId::MainMenu);
    GL_REQUIRE(menusSavesHook.lastPrimitiveCount() > 0u);
#if defined(_WIN32) && defined(_WIN64)
    GL_REQUIRE(menusSavesHook.isMenuOverlayInitialized());
    GL_REQUIRE(menusSavesHook.lastMenuQuadCount() > 0u);
    GL_REQUIRE(menusSavesHook.menuDrawsSubmitted() >= 1u);
    {
        const pp::hud::HudOverlayDrawList menuHudDl =
            pp::detail::buildHudDrawListFromUi(menusSavesHook.lastDrawList());
        bool foundTranslucentBackdrop = false;
        for (const auto& q : menuHudDl.quads) {
            if (q.width >= menuHudDl.viewportWidth * 0.98f &&
                q.height >= menuHudDl.viewportHeight * 0.98f &&
                q.color.a < 0.95f) {
                foundTranslucentBackdrop = true;
                break;
            }
        }
        GL_REQUIRE(foundTranslucentBackdrop);
    }
    const std::uint64_t drawsAfterMainMenu = menusSavesHook.menuDrawsSubmitted();
#endif

    // 2. Profile -> Mission/Contract -> Loadout -> Briefing -> Load -> Live Hunt
    auto* menu = menusSavesHook.menu();
    GL_REQUIRE(menu != nullptr);
    GL_REQUIRE(menu->openProfileSelect());
    GL_REQUIRE(menu->createAndSelectProfile("RouteHunter"));
    GL_REQUIRE(menu->openContractSelect());
    GL_REQUIRE(menu->selectContract("Hunt_TRex_01"));
    GL_REQUIRE(menu->openLoadoutStore());
    GL_REQUIRE(menu->openHuntBriefing());
    glFidelityEquipStarterWeapon(menu);
    GL_REQUIRE(menu->beginHuntLoad());
    GL_REQUIRE(menu->finishHuntLoad());
    GL_REQUIRE(menu->isInLiveHunt());

    // 3. Live Hunt with injected controller movement + fire trigger.
    const auto startPos = walkRuntime.currentFrame().cameraPose.eye;
    pp::app::RawFrameInput pad{};
    pad.padConnected = true;
    pad.moveStickY = 1.0f;
    appShellHook.setExternalControllerInput(pad);
    stepper.setPhase(pp::GameLoopPhase::Playing);
    visualsHook.setWeaponKey("shotgunproj");
    visualsHook.setBinocularsActive(true);
    visualsHook.setNightVisionActive(true);

    pp::FieldTickInput huntIn{};
    huntIn.focused = true;
    huntIn.weapon.fireHeld = true;
    for (int i = 0; i < 6; ++i) {
        if (visualsHook.hasBinding()) {
            audioHudHook.setViewmodelState(
                visualsHook.lastBinding().viewmodelTransform,
                visualsHook.lastOutput().viewmodel.aiming);
        }
        (void)runOne(1.0 / 60.0, huntIn);
        huntIn.weapon.fireHeld = false;
    }
    appShellHook.clearExternalControllerInput();

    const auto movedPos = walkRuntime.currentFrame().cameraPose.eye;
    const float dx = movedPos.x - startPos.x;
    const float dz = movedPos.z - startPos.z;
    GL_REQUIRE(std::sqrt(dx * dx + dz * dz) > 0.05f);
    GL_REQUIRE(appShellHook.inputMergedFrames() >= 1u);
    GL_REQUIRE(visualsHook.hasBinding());
    GL_REQUIRE(visualsHook.framesStepped() >= 6u);
    GL_REQUIRE(visualsHook.activeWeaponKey() == "shotgunproj");
    GL_REQUIRE(visualsHook.lastOutput().viewmodel.modelStem == "v_shotgun");
    GL_REQUIRE(visualsHook.binocularsActive() && visualsHook.nightVisionActive());
    GL_REQUIRE(visualsHook.lastOutput().viewmodel.nightVisionActive);
    GL_REQUIRE(visualsHook.lastOutput().viewmodel.opticsOverlay.has_value());
    visualsHook.clearOpticsState();
    visualsHook.setWeaponKey("rifleproj");
    (void)runOne(1.0 / 60.0, pp::FieldTickInput{});
    GL_REQUIRE(visualsHook.lastOutput().viewmodel.modelStem == "v_rifle");
    GL_REQUIRE(!visualsHook.lastOutput().viewmodel.nightVisionActive);
    GL_REQUIRE(!visualsHook.lastOutput().viewmodel.opticsOverlay.has_value());
    GL_REQUIRE(audioHudHook.framesStepped() >= 6u);
    GL_REQUIRE(audioHudHook.overlayQuadsEmitted() > 0u);
#if defined(_WIN32) && defined(_WIN64)
    GL_REQUIRE(audioHudHook.overlayDrawsSubmitted() >= 1u);
    GL_REQUIRE(audioHudHook.viewmodelDrawsSubmitted() >= 1u);
    {
        const std::uint64_t hudBeforeSuppress = audioHudHook.overlayDrawsSubmitted();
        const std::uint64_t vmBeforeSuppress = audioHudHook.viewmodelDrawsSubmitted();
        audioHudHook.setSuppressOverlay(true);
        (void)runOne(1.0 / 60.0, pp::FieldTickInput{});
        GL_REQUIRE(audioHudHook.overlayDrawsSubmitted() == hudBeforeSuppress);
        GL_REQUIRE(audioHudHook.viewmodelDrawsSubmitted() == vmBeforeSuppress);
        audioHudHook.setSuppressOverlay(false);
        (void)runOne(1.0 / 60.0, pp::FieldTickInput{});
        GL_REQUIRE(audioHudHook.overlayDrawsSubmitted() > hudBeforeSuppress);
        GL_REQUIRE(audioHudHook.viewmodelDrawsSubmitted() > vmBeforeSuppress);
    }
#endif

    // 4. Pause -> Settings guard -> Resume
    stepper.setPaused(true);
    (void)runOne(1.0 / 60.0, idleIn);
    GL_REQUIRE(menu->isPauseMenuOpen());
    GL_REQUIRE(menusSavesHook.lastPrimitiveCount() > 0u);
#if defined(_WIN32) && defined(_WIN64)
    GL_REQUIRE(menusSavesHook.menuDrawsSubmitted() > drawsAfterMainMenu);
    const std::uint64_t drawsAfterPause = menusSavesHook.menuDrawsSubmitted();
#endif
    GL_REQUIRE(menu->openSettings());
    GL_REQUIRE(menu->isSettingsOpen());
    menusSavesHook.syncPhaseToMenu(pp::GameLoopPhase::Paused);
    GL_REQUIRE(menu->isSettingsOpen());
    menusSavesHook.syncPhaseToMenu(pp::GameLoopPhase::Playing);
    GL_REQUIRE(menu->isSettingsOpen());
    GL_REQUIRE(menu->closeSettings(false));
    GL_REQUIRE(!menu->isSettingsOpen());
    GL_REQUIRE(menu->isPauseMenuOpen());
    stepper.setPaused(false);
    (void)runOne(1.0 / 60.0, idleIn);
    GL_REQUIRE(!menu->isPauseMenuOpen());

    // 5. Post-Hunt Summary -> Trophy Room
    const auto completeRes = menu->completeHuntFromFieldRuntime(fieldRuntime);
    GL_REQUIRE(completeRes.stateChanged || menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary);
    GL_REQUIRE(menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary);
    GL_REQUIRE(menu->openTrophyRoom());
    (void)runOne(1.0 / 60.0, idleIn);
    GL_REQUIRE(menusSavesHook.currentScreen() == pp::ui::ScreenId::TrophyRoom);
    GL_REQUIRE(menusSavesHook.lastPrimitiveCount() > 0u);
#if defined(_WIN32) && defined(_WIN64)
    GL_REQUIRE(menusSavesHook.menuDrawsSubmitted() > drawsAfterPause);
#endif

    // 6. Clean shutdown
    stepper.shutdown();
#if defined(_WIN32) && defined(_WIN64)
    submitter.reset();
    target.reset();
#endif
}

#if defined(_WIN32) && defined(_WIN64)
void testDirectPlaySuppressesMenuOverlay() {
    pp::d3d11::ComRef<ID3D11Device> device;
    pp::d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(pp::d3d11::createD3D11Device(device, context, level, true, nullptr))) {
        return;
    }

    pp::GameLoopConfig cfg{};
    cfg.width = 320u;
    cfg.height = 180u;
    cfg.startInPlaying = true; // Matches bare --headless-frames launch mode.

    pp::d3d11::SwapChainTarget target;
    GL_REQUIRE(SUCCEEDED(target.initializeOffscreen(device.get(), context.get(), cfg.width, cfg.height)));
    pp::d3d11::ProductionD3D11Submitter submitter;
    GL_REQUIRE(SUCCEEDED(submitter.initialize(device.get(), context.get())));

    pp::MenusSavesHook menusSavesHook;
    menusSavesHook.setSuppressMenuWhenDirectPlay(true);
    pp::GameLoopStepper stepper;
    stepper.hooks().menusSaves = &menusSavesHook;

    pp::GameLoopFrameContext initCtx{};
    initCtx.viewportWidth = cfg.width;
    initCtx.viewportHeight = cfg.height;
    initCtx.d3dDevice = device.get();
    initCtx.d3dContext = context.get();
    initCtx.backBufferRtv = target.rtv();
    initCtx.depthDsv = target.dsv();
    initCtx.rendererSubmitter = &submitter;

    GL_REQUIRE(stepper.initialize(cfg, nullptr, nullptr, nullptr, initCtx));
    GL_REQUIRE(menusSavesHook.isInitialized());
    GL_REQUIRE(menusSavesHook.isMenuOverlayInitialized());
    GL_REQUIRE(menusSavesHook.menu() != nullptr);
    GL_REQUIRE(!menusSavesHook.menu()->isInLiveHunt());

    const pp::FieldTickInput idleIn{};
    stepper.runFrame(
        1.0 / 60.0,
        idleIn,
        true,
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.beginFrame(cfg.clearColor)));
        },
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.present(0u, 0u)));
        },
        device.get(), context.get(), target.rtv(), target.dsv(), &submitter);

    GL_REQUIRE(stepper.phase() == pp::GameLoopPhase::Playing);
    GL_REQUIRE(menusSavesHook.menuDrawsSubmitted() == 0u);

    stepper.shutdown();
}

void writeSyntheticBmp24(const std::filesystem::path& path,
                         std::uint32_t w,
                         std::uint32_t h,
                         std::uint8_t r,
                         std::uint8_t g,
                         std::uint8_t b) {
    std::filesystem::create_directories(path.parent_path());
    const std::uint32_t rowStride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t imgSize = rowStride * h;
    const std::uint32_t fileSize = 54u + imgSize;
    std::uint8_t hdr[54]{};
    hdr[0] = 'B';
    hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileSize, 4);
    const std::uint32_t offset = 54u;
    std::memcpy(hdr + 10, &offset, 4);
    const std::uint32_t infoSize = 40u;
    std::memcpy(hdr + 14, &infoSize, 4);
    const std::int32_t biW = static_cast<std::int32_t>(w);
    const std::int32_t biH = static_cast<std::int32_t>(h);
    std::memcpy(hdr + 18, &biW, 4);
    std::memcpy(hdr + 22, &biH, 4);
    const std::uint16_t planes = 1u;
    const std::uint16_t bpp = 24u;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &imgSize, 4);

    std::vector<std::uint8_t> pixels(imgSize, 0u);
    for (std::uint32_t y = 0u; y < h; ++y) {
        std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * rowStride;
        for (std::uint32_t x = 0u; x < w; ++x) {
            row[x * 3u + 0u] = b;
            row[x * 3u + 1u] = g;
            row[x * 3u + 2u] = r;
        }
    }
    std::ofstream out(path, std::ios::binary);
    GL_REQUIRE(static_cast<bool>(out));
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
    GL_REQUIRE(static_cast<bool>(out));
}

void testAuthenticUiRendererPixels() {
    pp::d3d11::ComRef<ID3D11Device> device;
    pp::d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(pp::d3d11::createD3D11Device(device, context, level, true, nullptr))) {
        return;
    }

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path tempHome =
        std::filesystem::temp_directory_path() / ("pp_auth_ui_test_" + std::to_string(stamp));
    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    } cleanup{tempHome};

    // Synthetic 640x480 main menu background (distinct green-gold color, no game data).
    constexpr std::uint8_t kBgR = 44u;
    constexpr std::uint8_t kBgG = 148u;
    constexpr std::uint8_t kBgB = 82u;
    writeSyntheticBmp24(
        tempHome / "2d art" / "Interface" / "main_menu" / "pp_background.bmp",
        640u, 480u, kBgR, kBgG, kBgB);

    pp::GameLoopConfig cfg{};
    cfg.width = 320u;
    cfg.height = 240u;
    cfg.startInPlaying = false;
    cfg.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};

    pp::d3d11::SwapChainTarget target;
    GL_REQUIRE(SUCCEEDED(target.initializeOffscreen(device.get(), context.get(), cfg.width, cfg.height)));
    pp::d3d11::ProductionD3D11Submitter submitter;
    GL_REQUIRE(SUCCEEDED(submitter.initialize(device.get(), context.get())));

    pp::MenusSavesHook menusSavesHook;
    menusSavesHook.setHomeAssetPath(tempHome);
    pp::GameLoopStepper stepper;
    stepper.hooks().menusSaves = &menusSavesHook;

    pp::GameLoopFrameContext initCtx{};
    initCtx.viewportWidth = cfg.width;
    initCtx.viewportHeight = cfg.height;
    initCtx.d3dDevice = device.get();
    initCtx.d3dContext = context.get();
    initCtx.backBufferRtv = target.rtv();
    initCtx.depthDsv = target.dsv();
    initCtx.rendererSubmitter = &submitter;

    GL_REQUIRE(stepper.initialize(cfg, nullptr, nullptr, nullptr, initCtx));
    GL_REQUIRE(menusSavesHook.isInitialized());
    GL_REQUIRE(menusSavesHook.isAuthenticUiReady());

    const pp::FieldTickInput idleIn{};
    stepper.runFrame(
        1.0 / 60.0,
        idleIn,
        true,
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.beginFrame(cfg.clearColor)));
        },
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.present(0u, 0u)));
        },
        device.get(), context.get(), target.rtv(), target.dsv(), &submitter);

    GL_REQUIRE(menusSavesHook.menuDrawsSubmitted() >= 1u);
    GL_REQUIRE(menusSavesHook.menuDrawsRejected() == 0u);
    GL_REQUIRE(menusSavesHook.lastAuthenticQuadsSubmitted() > 0u);
    GL_REQUIRE(menusSavesHook.lastAuthenticQuadsRejected() == 0u);

    // Read back the offscreen RTV and verify pp_background.bmp pixels actually rendered.
    D3D11_TEXTURE2D_DESC desc{};
    target.colorTexture()->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0u;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0u;
    desc.SampleDesc.Count = 1u;
    desc.SampleDesc.Quality = 0u;
    pp::d3d11::ComRef<ID3D11Texture2D> staging;
    GL_REQUIRE(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, staging.put())) && staging);
    context->CopyResource(staging.get(), target.colorTexture());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    GL_REQUIRE(SUCCEEDED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) && mapped.pData);

    const std::uint32_t cx = desc.Width / 2u;
    const std::uint32_t cy = desc.Height / 2u;
    const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
                      static_cast<std::size_t>(cy) * mapped.RowPitch;
    const std::uint8_t px0 = row[cx * 4u + 0u];
    const std::uint8_t px1 = row[cx * 4u + 1u];
    const std::uint8_t px2 = row[cx * 4u + 2u];
    context->Unmap(staging.get(), 0u);

    // Accept either BGRA or RGBA RTV layout, matching the synthetic background color within rounding.
    const bool matchesBgra =
        std::abs(int(px0) - int(kBgB)) <= 4 &&
        std::abs(int(px1) - int(kBgG)) <= 4 &&
        std::abs(int(px2) - int(kBgR)) <= 4;
    const bool matchesRgba =
        std::abs(int(px0) - int(kBgR)) <= 4 &&
        std::abs(int(px1) - int(kBgG)) <= 4 &&
        std::abs(int(px2) - int(kBgB)) <= 4;
    // Default-on subtle menu CRT filter (scanlines + warm phosphor tint) modulates the background;
    // accept the CRT-filtered background colour as well as the raw one.
    auto crtFiltered = [&](float c, float tint, bool scanline) {
        const float dark = scanline ? c * (1.0f - 0.13f) : c;
        return dark * 0.78f + tint * 255.0f * 0.0f;  // neutral black overlay alpha 0.22 (tint args unused)
    };
    const float lineStepPx = std::max(2.0f, std::floor(0.5f * 2.0f + 0.5f));
    const float lineHPx = std::max(1.0f, std::floor(0.5f * 0.75f));
    const bool centerOnScanline = false; // Procedural 1px scanlines removed to eliminate menu flicker.
    const float crtR = crtFiltered(static_cast<float>(kBgR), 1.00f, centerOnScanline);
    const float crtG = crtFiltered(static_cast<float>(kBgG), 0.86f, centerOnScanline);
    const float crtB = crtFiltered(static_cast<float>(kBgB), 0.62f, centerOnScanline);
    const bool matchesCrtBgra =
        std::fabs(float(px0) - crtB) <= 4.0f &&
        std::fabs(float(px1) - crtG) <= 4.0f &&
        std::fabs(float(px2) - crtR) <= 4.0f;
    const bool matchesCrtRgba =
        std::fabs(float(px0) - crtR) <= 4.0f &&
        std::fabs(float(px1) - crtG) <= 4.0f &&
        std::fabs(float(px2) - crtB) <= 4.0f;
    GL_REQUIRE(matchesBgra || matchesRgba || matchesCrtBgra || matchesCrtRgba);

    stepper.shutdown();
}

void writeSyntheticFontBmp24(const std::filesystem::path& path) {
    // 8x12 cell grid of 8x8 px glyphs (64x96 total) with magenta (255,0,255) background
    // and bright green (0,220,40) glyph strokes in non-space cells.
    constexpr std::uint32_t kCols = 8u;
    constexpr std::uint32_t kRows = 12u;
    constexpr std::uint32_t kCw = 8u;
    constexpr std::uint32_t kCh = 8u;
    constexpr std::uint32_t w = kCols * kCw;
    constexpr std::uint32_t h = kRows * kCh;
    std::filesystem::create_directories(path.parent_path());
    const std::uint32_t rowStride = ((w * 3u) + 3u) & ~3u;
    const std::uint32_t imgSize = rowStride * h;
    const std::uint32_t fileSize = 54u + imgSize;
    std::uint8_t hdr[54]{};
    hdr[0] = 'B';
    hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileSize, 4);
    const std::uint32_t offset = 54u;
    std::memcpy(hdr + 10, &offset, 4);
    const std::uint32_t infoSize = 40u;
    std::memcpy(hdr + 14, &infoSize, 4);
    const std::int32_t biW = static_cast<std::int32_t>(w);
    const std::int32_t biH = static_cast<std::int32_t>(h);
    std::memcpy(hdr + 18, &biW, 4);
    std::memcpy(hdr + 22, &biH, 4);
    const std::uint16_t planes = 1u;
    const std::uint16_t bpp = 24u;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &imgSize, 4);

    std::vector<std::uint8_t> pixels(imgSize, 0u);
    for (std::uint32_t y = 0u; y < h; ++y) {
        std::uint8_t* row = pixels.data() + static_cast<std::size_t>(y) * rowStride;
        const std::uint32_t topY = h - 1u - y;
        const std::uint32_t cellRow = topY / kCh;
        const std::uint32_t py = topY % kCh;
        for (std::uint32_t x = 0u; x < w; ++x) {
            const std::uint32_t cellCol = x / kCw;
            const std::uint32_t px = x % kCw;
            const std::uint32_t idx = cellRow * kCols + cellCol;
            const bool isGlyph = (idx > 0u) && (px >= 2u && px <= 5u && py >= 2u && py <= 5u);
            if (isGlyph) {
                row[x * 3u + 0u] = 40u;  // B
                row[x * 3u + 1u] = 220u; // G
                row[x * 3u + 2u] = 0u;   // R
            } else {
                row[x * 3u + 0u] = 255u; // B
                row[x * 3u + 1u] = 0u;   // G
                row[x * 3u + 2u] = 255u; // R (magenta key)
            }
        }
    }
    std::ofstream out(path, std::ios::binary);
    GL_REQUIRE(static_cast<bool>(out));
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
    GL_REQUIRE(static_cast<bool>(out));
}

void testAuthenticPauseDialogNoMagentaPixels() {
    pp::d3d11::ComRef<ID3D11Device> device;
    pp::d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(pp::d3d11::createD3D11Device(device, context, level, true, nullptr))) {
        return;
    }

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path tempHome =
        std::filesystem::temp_directory_path() / ("pp_auth_pause_test_" + std::to_string(stamp));
    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    } cleanup{tempHome};

    const std::filesystem::path iface = tempHome / "2d art" / "Interface";
    writeSyntheticBmp24(iface / "main_menu" / "pp_background.bmp", 640u, 480u, 24u, 32u, 26u);
    writeSyntheticBmp24(iface / "in_game" / "dialog_bg.bmp", 242u, 114u, 40u, 48u, 42u);
    writeSyntheticBmp24(iface / "in_game" / "button_up.bmp", 76u, 24u, 52u, 60u, 54u);
    writeSyntheticBmp24(iface / "in_game" / "button_down.bmp", 76u, 24u, 68u, 78u, 66u);
    writeSyntheticFontBmp24(iface / "fonts" / "f_aliased_12.bmp");

    pp::GameLoopConfig cfg{};
    cfg.width = 640u;
    cfg.height = 480u;
    cfg.startInPlaying = false;
    cfg.clearColor = {0.08f, 0.10f, 0.09f, 1.0f};

    pp::d3d11::SwapChainTarget target;
    GL_REQUIRE(SUCCEEDED(target.initializeOffscreen(device.get(), context.get(), cfg.width, cfg.height)));
    pp::d3d11::ProductionD3D11Submitter submitter;
    GL_REQUIRE(SUCCEEDED(submitter.initialize(device.get(), context.get())));

    pp::MenusSavesHook menusSavesHook;
    menusSavesHook.setHomeAssetPath(tempHome);
    pp::GameLoopStepper stepper;
    stepper.hooks().menusSaves = &menusSavesHook;

    pp::GameLoopFrameContext initCtx{};
    initCtx.viewportWidth = cfg.width;
    initCtx.viewportHeight = cfg.height;
    initCtx.d3dDevice = device.get();
    initCtx.d3dContext = context.get();
    initCtx.backBufferRtv = target.rtv();
    initCtx.depthDsv = target.dsv();
    initCtx.rendererSubmitter = &submitter;

    GL_REQUIRE(stepper.initialize(cfg, nullptr, nullptr, nullptr, initCtx));
    GL_REQUIRE(menusSavesHook.isAuthenticUiReady());

    // Open pause dialog via the real menu route (screens.scr:quickquitdialog path).
    auto* menu = menusSavesHook.menu();
    GL_REQUIRE(menu != nullptr);
    GL_REQUIRE(menu->openProfileSelect());
    GL_REQUIRE(menu->createAndSelectProfile("PauseTestHunter"));
    GL_REQUIRE(menu->openContractSelect());
    GL_REQUIRE(menu->selectContract("Hunt_TRex_01"));
    GL_REQUIRE(menu->openLoadoutStore());
    GL_REQUIRE(menu->openHuntBriefing());
    glFidelityEquipStarterWeapon(menu);
    GL_REQUIRE(menu->beginHuntLoad());
    GL_REQUIRE(menu->finishHuntLoad());
    GL_REQUIRE(menu->openPauseMenu());
    stepper.setPaused(true);

    const pp::FieldTickInput idleIn{};
    stepper.runFrame(
        1.0 / 60.0,
        idleIn,
        true,
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.beginFrame(cfg.clearColor)));
        },
        [&](const pp::GameLoopFrameContext&) {
            GL_REQUIRE(SUCCEEDED(target.present(0u, 0u)));
        },
        device.get(), context.get(), target.rtv(), target.dsv(), &submitter);

    GL_REQUIRE(menusSavesHook.lastAuthenticQuadsSubmitted() > 0u);
    GL_REQUIRE(menusSavesHook.lastAuthenticQuadsRejected() == 0u);

    // Read back all pixels and assert NO magenta background leaked and green glyphs rendered.
    D3D11_TEXTURE2D_DESC desc{};
    target.colorTexture()->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0u;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0u;
    desc.SampleDesc.Count = 1u;
    desc.SampleDesc.Quality = 0u;
    pp::d3d11::ComRef<ID3D11Texture2D> staging;
    GL_REQUIRE(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, staging.put())) && staging);
    context->CopyResource(staging.get(), target.colorTexture());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    GL_REQUIRE(SUCCEEDED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) && mapped.pData);

    std::size_t magentaPixels = 0u;
    std::size_t glyphPixels = 0u;
    for (std::uint32_t y = 0u; y < desc.Height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
                          static_cast<std::size_t>(y) * mapped.RowPitch;
        for (std::uint32_t x = 0u; x < desc.Width; ++x) {
            const std::uint8_t c0 = row[x * 4u + 0u];
            const std::uint8_t c1 = row[x * 4u + 1u];
            const std::uint8_t c2 = row[x * 4u + 2u];
            // Check both RGBA and BGRA channel orders for magenta (R,B high, G low).
            if (c0 >= 180u && c1 <= 60u && c2 >= 180u) {
                ++magentaPixels;
            }
            if (c1 >= 160u && c0 <= 80u && c2 <= 80u) {
                ++glyphPixels;
            }
        }
    }
    context->Unmap(staging.get(), 0u);

    GL_REQUIRE(magentaPixels == 0u);
    GL_REQUIRE(glyphPixels > 50u);

    stepper.shutdown();
}
void testWeaponViewmodelBasisBakeAndBarrelOrientation() {
    auto makeSyntheticRifle = [](float barrelDirSign) {
        pp::DrawBatch batch{};
        // Raw SSM Z-up coordinates: length along X (stock at -sign, muzzle at +sign), height along Z.
        const float stockX = -0.80f * barrelDirSign;
        const float muzzleX = 1.20f * barrelDirSign;
        const std::array<pp::Point, 8> verts = {
            // Wide buttstock end (height Z in [-0.25, 0.25], width Y in [-0.12, 0.12])
            pp::Point{stockX, -0.12f, -0.25f},
            pp::Point{stockX,  0.12f, -0.25f},
            pp::Point{stockX, -0.12f,  0.25f},
            pp::Point{stockX,  0.12f,  0.25f},
            // Narrow muzzle tip (height Z in [-0.03, 0.03], width Y in [-0.03, 0.03])
            pp::Point{muzzleX, -0.03f, -0.03f},
            pp::Point{muzzleX,  0.03f, -0.03f},
            pp::Point{muzzleX, -0.03f,  0.03f},
            pp::Point{muzzleX,  0.03f,  0.03f},
        };
        for (const pp::Point& p : verts) {
            pp::SceneVertex v{};
            v.position = p;
            batch.vertices.push_back(v);
        }
        // ZUpToYUpRemap120NegYZX row-vector basis from placed_models.hpp:
        // row0=(0,0,1), row1=(-1,0,0), row2=(0,1,0).
        const pp::Matrix remap = {
            std::array<float, 4>{ 0.0f, 0.0f, 1.0f, 0.0f},
            std::array<float, 4>{-1.0f, 0.0f, 0.0f, 0.0f},
            std::array<float, 4>{ 0.0f, 1.0f, 0.0f, 0.0f},
            std::array<float, 4>{ 0.0f, 0.0f, 0.0f, 1.0f},
        };
        batch.world = remap;
        return batch;
    };

    for (float barrelDirSign : {1.0f, -1.0f}) {
        pp::DrawBatch batch = makeSyntheticRifle(barrelDirSign);
        const pp::Point rawStockTop = pp::Point{-0.80f * barrelDirSign, 0.0f, 0.25f};
        const pp::Point rawStockBot = pp::Point{-0.80f * barrelDirSign, 0.0f, -0.25f};
        const pp::Point rawMuzzle = pp::Point{1.20f * barrelDirSign, 0.0f, 0.0f};

        // Bake placement basis into vertices and reset batch.world to identity (same as main.cpp).
        const pp::Matrix basis = batch.world;
        for (pp::SceneVertex& v : batch.vertices) {
            v.position = pp::transformPoint(v.position, basis);
        }
        batch.world = pp::identityMatrix();

        const std::vector<const pp::DrawBatch*> ptrs{&batch};
        const auto barrel = pp::visuals::d3d11_adapter::inferViewmodelBarrelOrientation(ptrs, 0.58f);
        GL_REQUIRE(barrel.valid);
        GL_REQUIRE(barrel.axis == 2);
        GL_REQUIRE(barrel.sign == (barrelDirSign > 0.0f ? 1 : -1));

        pp::visuals::d3d11_adapter::ViewmodelCameraSpaceParams params{};
        params.boundsCenter = barrel.center;
        params.scale = barrel.normScale;
        params.barrelAxis = barrel.axis;
        params.barrelSign = barrel.sign;
        params.aiming = true;
        params.hipOffset = {0.19f, -0.17f, 0.52f};
        params.adsOffset = {0.0f, -0.11f, 0.42f};
        const pp::Matrix model =
            pp::visuals::d3d11_adapter::buildViewmodelCameraSpaceModelMatrix(params);

        const pp::Point camStockTop = pp::transformPoint(pp::transformPoint(rawStockTop, basis), model);
        const pp::Point camStockBot = pp::transformPoint(pp::transformPoint(rawStockBot, basis), model);
        const pp::Point camMuzzle = pp::transformPoint(pp::transformPoint(rawMuzzle, basis), model);

        // Barrel must point strictly forward (+Z) toward crosshair, not sideways (|dx|,|dy| ~ 0).
        GL_REQUIRE(camMuzzle.z > camStockTop.z + 0.50f);
        GL_REQUIRE(std::fabs(camMuzzle.x - camStockTop.x) < 1e-4f);
        GL_REQUIRE(std::fabs(camMuzzle.y - 0.5f * (camStockTop.y + camStockBot.y)) < 1e-4f);
        // Weapon must remain right-side up (+Y up).
        GL_REQUIRE(camStockTop.y > camStockBot.y + 0.05f);
    }
}

void testAuthenticLoadoutTabFiltering() {
#if defined(PP_HUD_ENABLE_D3D11)
    pp::ui::CareerCatalog cat{};
    pp::ui::StoreItem wep{};
    wep.kind = pp::ui::StoreItem::Kind::Weapon;
    wep.id = "Rifle";
    cat.weapons.push_back(wep);

    pp::ui::StoreItem eq{};
    eq.kind = pp::ui::StoreItem::Kind::Equipment;
    eq.id = "Binoculars";
    cat.equipment.push_back(eq);

    GL_REQUIRE(pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "rifle", 0));
    GL_REQUIRE(!pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "rifle", 1));
    GL_REQUIRE(!pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "BINOCULARS", 0));
    GL_REQUIRE(pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "BINOCULARS", 1));
    GL_REQUIRE(pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "unknown_item", 0));
    GL_REQUIRE(pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(&cat, "unknown_item", 1));
    GL_REQUIRE(pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(nullptr, "rifle", 1));
#endif
}
#endif

// Fidelity: hunts cannot start unarmed, so equip the owned free Tranq Pistol before launching.
[[maybe_unused]] void glFidelityEquipStarterWeapon(pp::ui::LiveMenuIntegration* m) {
    if (m != nullptr && m->flow().activeProfile().has_value()) {
        auto& prof = *m->flow().activeProfile();
        if (prof.equippedWeaponId.empty() && prof.equippedWeaponIds.empty()) {
            prof.ownedWeapons.insert("TrankProj");
            prof.equippedWeaponId = "TrankProj";
            prof.equippedWeaponIds = {"TrankProj"};
        }
    }
}


#if defined(_WIN32) && defined(_WIN64)
static void testDec23MenuAndLoadoutFixes() { auto require = [](bool cond, const char* msg) { if (!cond) throw std::runtime_error(msg); };
    // 1. Menu mouse coordinate mapping at 16:9 and 21:9 borderless fullscreen resolutions.
    struct ResCase { float w; float h; };
    const ResCase cases[] = {
        {1920.0f, 1080.0f},
        {2560.0f, 1440.0f},
        {3840.0f, 2160.0f},
        {2560.0f, 1080.0f},
        {3440.0f, 1440.0f},
        {5120.0f, 2160.0f},
    };
    for (const auto& rc : cases) {
        const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(rc.w, rc.h);
        require(vt.scale > 0.0f && vt.offsetX > 0.0f, "widescreen pillarbox transform invalid");
        const float px = vt.toPxX(320.0f);
        const float py = vt.toPxY(206.0f);
        require(std::fabs(vt.toVirtualX(px) - 320.0f) < 1e-3f, "toVirtualX round-trip drift");
        require(std::fabs(vt.toVirtualY(py) - 206.0f) < 1e-3f, "toVirtualY round-trip drift");

        std::string hitId;
        int hitIdx = -1;
        require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                  pp::ui::ScreenId::MainMenu, false, false, px, py, rc.w, rc.h, hitId, hitIdx) &&
                  hitId == "hunt" && hitIdx == 0,
              "MainMenu hunt hitbox mismatch at widescreen resolution");
        require(!pp::authentic::AuthenticUiRenderer::hitTestButton(
                  pp::ui::ScreenId::MainMenu, false, false, 4.0f, py, rc.w, rc.h, hitId, hitIdx),
              "Pillarbox margin must not hit-test");
        require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                  pp::ui::ScreenId::ContractSelect, false, false,
                  vt.toPxX(120.0f), vt.toPxY(223.0f), rc.w, rc.h, hitId, hitIdx) &&
                  hitId == "mission_row" && hitIdx == 1,
              "ContractSelect mission_row 1 hitbox mismatch at widescreen resolution");
        require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                  pp::ui::ScreenId::LoadoutStore, false, false,
                  vt.toPxX(540.0f), vt.toPxY(398.0f), rc.w, rc.h, hitId, hitIdx) &&
                  hitId == "buy_item",
              "LoadoutStore buy_item hitbox mismatch at widescreen resolution");
        require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                  pp::ui::ScreenId::MainMenu, false, true,
                  vt.toPxX(100.0f), vt.toPxY(160.0f), rc.w, rc.h, hitId, hitIdx) &&
                  hitId == "settings_tab_graphics",
              "Options Graphics tab hitbox mismatch at widescreen resolution");
    }

    // 2. Mission Select -> immediate Weapon Loadout transition & menu text presence.
    {
        pp::ui::CareerCatalog cat{};
        pp::ui::ContractEntry c0{};
        c0.objectName = "E1M1";
        c0.displayName = "Art Research";
        c0.description = "Capture a live Gastonia sample for motion capture.";
        c0.rewardCredits = 300;
        c0.requiredBaseEpisode = 1;
        pp::ui::ContractEntry c1{};
        c1.objectName = "E1M2";
        c1.displayName = "Styracosaurus Rodeo";
        c1.description = "Capture a medium male Styracosaurus.";
        c1.rewardCredits = 500;
        c1.requiredBaseEpisode = 1;
        cat.contracts.push_back(c0);
        cat.contracts.push_back(c1);

        pp::ui::StoreItem w0{};
        w0.kind = pp::ui::StoreItem::Kind::Weapon;
        w0.id = "TrankProj";
        w0.displayName = "Tranq Pistol";
        w0.description = "A clip-fed pistol that fires a strong sedative.";
        w0.price = 0;
        w0.baseEpisode = 1;
        cat.weapons.push_back(w0);

        pp::ui::StoreItem e0{};
        e0.kind = pp::ui::StoreItem::Kind::Equipment;
        e0.id = "CoverScent";
        e0.displayName = "Cover Scent";
        e0.description = "Reduces your human scent so dinosaurs cannot detect you.";
        e0.price = 2500;
        e0.baseEpisode = 1;
        cat.equipment.push_back(e0);

        const auto tmpStoreDir = std::filesystem::temp_directory_path() / "pp_dec23_menu_test_store"; pp::profile::SandboxProfileStore store(pp::profile::SandboxRoot::fromPath(tmpStoreDir)); pp::ui::LiveMenuIntegration menu(store, cat);
        require(menu.openProfileSelect(), "openProfileSelect failed");
        require(menu.createAndSelectProfile("MenuFixTester"), "createAndSelectProfile failed");
        require(menu.openContractSelect(), "openContractSelect failed");
        const auto dlContract = menu.buildDrawList(1920.0f, 1080.0f);
        bool sawMissionText = false;
        for (const auto& p : dlContract.primitives) {
            if (p.kind == pp::ui::UiPrimitiveKind::Text && p.text.find("Styracosaurus Rodeo") != std::string::npos) {
                sawMissionText = true;
                break;
            }
        }
        require(sawMissionText, "ContractSelect draw list missing mission title text");

        pp::ui::LiveMenuInputEvent down{};
        down.moveDown = true;
        (void)menu.handleInput(down, 1920.0f, 1080.0f);
        pp::ui::LiveMenuInputEvent confirm{};
        confirm.confirm = true;
        (void)menu.handleInput(confirm, 1920.0f, 1080.0f);
        require(menu.currentScreen() == pp::ui::ScreenId::LoadoutStore,
              "Confirming mission in ContractSelect must open LoadoutStore immediately");
        require(menu.flow().selectedContract().has_value() &&
                  menu.flow().selectedContract()->objectName == "E1M2",
              "Selected contract must remain active when entering LoadoutStore");

        const auto dlLoadout = menu.buildDrawList(1920.0f, 1080.0f);
        bool sawWeaponText = false;
        for (const auto& p : dlLoadout.primitives) {
            if (p.kind == pp::ui::UiPrimitiveKind::Text && p.text.find("Tranq Pistol") != std::string::npos) {
                sawWeaponText = true;
                break;
            }
        }
        require(sawWeaponText, "LoadoutStore draw list missing weapon title text");
    }

    // 3. Loadout 3D preview orientation: strictly Y-up (tall items never tipped sideways) + centered projection.
    {
        const float bottleScale = pp::visuals::d3d11_adapter::computeLoadoutPreviewUniformScale(
            0.102f, 0.265f, 0.102f);
        const float railScale = pp::visuals::d3d11_adapter::computeLoadoutPreviewUniformScale(
            1.611f, 0.477f, 0.274f);
        require(std::isfinite(bottleScale) && bottleScale > 0.1f && bottleScale < 5.0f,
              "Cover Scent loadout preview scale out of range");
        require(std::isfinite(railScale) && railScale > 0.05f && railScale < 2.0f,
              "Railgun loadout preview scale out of range");

        pp::visuals::d3d11_adapter::LoadoutPreviewParams params{};
        params.boundsCenter = pp::Point{0.25f, 0.13f, -0.05f};
        params.scale = bottleScale;
        params.yawRadians = 0.36f;
        params.cameraPitchRadians = 0.22f;
        const pp::Matrix model = pp::visuals::d3d11_adapter::buildLoadoutPreviewModelMatrix(params);

        require(std::fabs(model[1][0]) < 1e-5f && std::fabs(model[1][2]) < 1e-5f &&
                  std::fabs(model[1][1] - bottleScale) < 1e-5f,
              "Loadout preview model matrix must keep +Y strictly upright");
        const float det3 =
            model[0][0] * (model[1][1] * model[2][2] - model[1][2] * model[2][1]) -
            model[0][1] * (model[1][0] * model[2][2] - model[1][2] * model[2][0]) +
            model[0][2] * (model[1][0] * model[2][1] - model[1][1] * model[2][0]);
        require(det3 > 0.0f, "Loadout preview model matrix determinant must be positive");

        const pp::Matrix mvp = pp::visuals::d3d11_adapter::buildLoadoutPreviewMvp(params);
        auto projectNdcY = [&](const pp::Point& p) -> float {
            const float cy = p.x * mvp[0][1] + p.y * mvp[1][1] + p.z * mvp[2][1] + mvp[3][1];
            const float cw = p.x * mvp[0][3] + p.y * mvp[1][3] + p.z * mvp[2][3] + mvp[3][3];
            return (std::fabs(cw) > 1e-6f) ? (cy / cw) : 0.0f;
        };
        const float ndcCenterY = projectNdcY(params.boundsCenter);
        const float ndcTopY = projectNdcY(pp::Point{params.boundsCenter.x, params.boundsCenter.y + 0.13f, params.boundsCenter.z});
        const float ndcBotY = projectNdcY(pp::Point{params.boundsCenter.x, params.boundsCenter.y - 0.13f, params.boundsCenter.z});
        require(std::fabs(ndcCenterY) < 0.05f, "Loadout preview boundsCenter should project near vertical center");
        require(ndcTopY > ndcBotY + 0.2f && ndcTopY < 0.98f && ndcBotY > -0.98f,
              "Loadout preview upright item must project top above bottom inside viewport");
    }
}
#endif

int main() {
    try {
        std::cout << "game_loop_tests: cli\n" << std::flush;
        testCliParser();
        std::cout << "game_loop_tests: hook_order\n" << std::flush;
        testHookOrderAndLiveStepper();
        std::cout << "game_loop_tests: live_route\n" << std::flush;
        testLiveSubsystemHooksFullRoute();
#if defined(_WIN32) && defined(_WIN64)
        std::cout << "game_loop_tests: direct_play_menu\n" << std::flush;
        testDirectPlaySuppressesMenuOverlay();
        std::cout << "game_loop_tests: authentic_ui_pixels\n" << std::flush;
        testAuthenticUiRendererPixels();
        std::cout << "game_loop_tests: authentic_pause_no_magenta\n" << std::flush;
        testAuthenticPauseDialogNoMagentaPixels();
        std::cout << "game_loop_tests: viewmodel_basis_bake\n" << std::flush;
        testWeaponViewmodelBasisBakeAndBarrelOrientation();
        std::cout << "game_loop_tests: loadout_tab_filter\n" << std::flush;
        testAuthenticLoadoutTabFiltering();
        std::cout << "game_loop_tests: swap_chain\n" << std::flush;
        testSwapChainOffscreenAndFramePipeline();
        std::cout << "game_loop_tests: dec23_menu_loadout\n" << std::flush;
        testDec23MenuAndLoadoutFixes();
#endif
        std::cout << "game_loop_tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "game_loop_tests exception: " << e.what() << "\n";
        return 1;
    }
}
