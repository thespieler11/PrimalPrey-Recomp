#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "core/field_session.hpp"
#include "core/ground_walk.hpp"
#include "renderer/episode_atmosphere.hpp"
#include "renderer/field_runtime.hpp"
#include "renderer/tsu_hologram_map.hpp"

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++gFailures;
    }
}

struct FlatSurfaceSampler {
    bool isWater = false;
    bool isQuicksand = false;
    float groundY = 10.0f;
    float waterY = 13.0f;

    pp::GroundSample operator()(float x, float z) const noexcept { return sample(x, z); }
    pp::GroundSample sample(float /*x*/, float /*z*/) const noexcept {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = groundY;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        s.hasWater = isWater;
        s.waterOnly = isWater;
        s.waterY = isWater ? waterY : groundY;
        s.isQuicksand = isQuicksand;
        return s;
    }
};

void testSwimmingAndQuicksandWalk() {
    // 1. Swimming: allowSwimming lets player enter deep water and float near waterY.
    {
        FlatSurfaceSampler waterSampler{};
        waterSampler.isWater = true;
        waterSampler.groundY = 10.0f;
        waterSampler.waterY = 13.0f; // depth 3.0m > 1.1m threshold

        pp::GroundWalkConfig cfg{};
        cfg.allowSwimming = true;
        cfg.enableQuicksand = true;
        pp::GroundWalkState st{};
        check(pp::placeGroundWalk(st, waterSampler, cfg) == pp::GroundRejectReason::None,
              "placeGroundWalk water with allowSwimming=true");
        pp::GroundWalkInput in{};
        in.forward = 1.0f;
        const auto res = pp::stepGroundWalk(st, in, 0.25f, waterSampler, cfg);
        check(st.swimming, "player enters swimming state in deep water");
        check(!res.blocked, "swimming is not blocked by water");
        check(st.eyeY > waterSampler.waterY - 1.5f, "swimmer floats near water surface");
        check(res.horizontalDistance > 0.05f, "swimmer can move through water");
    }

    // 2. Quicksand: sinks player over time, slows movement, and FieldSession emits SFX + damage.
    {
        FlatSurfaceSampler qsSampler{};
        qsSampler.isQuicksand = true;
        qsSampler.groundY = 10.0f;

        pp::GroundWalkConfig cfg{};
        cfg.allowSwimming = true;
        cfg.enableQuicksand = true;
        pp::GroundWalkState st{};
        check(pp::placeGroundWalk(st, qsSampler, cfg) == pp::GroundRejectReason::None,
              "placeGroundWalk quicksand");
        const float startEye = st.eyeY;
        for (int i = 0; i < 40; ++i) {
            pp::GroundWalkInput in{};
            in.forward = 0.2f;
            (void)pp::stepGroundWalk(st, in, 0.1f, qsSampler, cfg);
        }
        check(st.inQuicksand, "inQuicksand flag set on quicksand surface");
        check(st.quicksandSinkDepth >= 1.1f, "player sinks past damage depth threshold");
        check(st.eyeY < startEye - 1.0f, "eyeY lowers visibly as player sinks");

        // FieldSession quicksand SFX & damage
        pp::FieldSessionConfig fcfg{};
        fcfg.player.maxHealth = 100.0f;
        fcfg.freezeSimulationOnMissionEnd = false;
        pp::FieldSession session(fcfg);
        bool sawQuicksandSfx = false;
        bool sawHurtFlash = false;
        for (int i = 0; i < 60; ++i) {
            pp::FieldSessionInput fin{};
            fin.player.present = true;
            fin.player.footPosition = pp::Point{0.0f, 10.0f, 0.0f};
            fin.player.eyePosition = pp::Point{0.0f, 10.5f, 0.0f};
            fin.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            fin.player.inQuicksand = true;
            fin.player.quicksandSinkDepth = 1.4f;
            const auto out = session.step(fin, 0.2f, qsSampler);
            for (const auto& cue : out.audioCues) {
                if (cue.soundSlot == pp::kPlayerQuicksandSoundSlot) {
                    sawQuicksandSfx = true;
                }
            }
            if (out.hurtFlash.active) {
                sawHurtFlash = true;
            }
        }
        check(sawQuicksandSfx, "FieldSession emits player-in-quicksand.wav SFX cue");
        check(sawHurtFlash, "FieldSession emits hurtFlash from deep quicksand damage");
        check(session.player().health < 100.0f, "FieldSession reduces player HP when sunk deep in quicksand");
    }
}

void testEpisodeAtmosphere() {
    std::filesystem::path homePath;
    if (const char* envHome = std::getenv("PREY_VERIFY_HOME")) {
        homePath = envHome;
    }
    const auto ep1Day = pp::resolveEpisodeMissionAtmosphere("cretaceous13.zon", 12 * 60, homePath);
    const auto ep1Dusk = pp::resolveEpisodeMissionAtmosphere("cretaceous13.zon", 18 * 60, homePath);
    const auto ep1Night = pp::resolveEpisodeMissionAtmosphere("cretaceous13.zon", 23 * 60, homePath);
    const auto ep2Dawn = pp::resolveEpisodeMissionAtmosphere("cretaceous24.zon", 6 * 60, homePath);
    const auto ep2Dusk = pp::resolveEpisodeMissionAtmosphere("cretaceous24.zon", 18 * 60, homePath);

    check(ep1Day.skyboxStem == "day", "Ep1/3 noon resolves day skybox");
    check(ep1Dusk.skyboxStem == "dusk", "Ep1/3 dusk resolves golden-amber dusk skybox");
    check(ep1Night.skyboxStem == "night" && ep1Night.isNight, "Ep1/3 night resolves night skybox");
    check(ep2Dawn.skyboxStem == "dawn2", "Ep2/4 dawn resolves dawn2 yellow-olive skybox");
    check(ep2Dusk.skyboxStem == "dusk2", "Ep2/4 dusk resolves dusk2 crimson sunset skybox");
    check(ep1Day.fogRgb[2] > ep1Day.fogRgb[0], "day fog is cool blue-tinted");
    check(ep1Dusk.fogRgb[0] > 0.9f && ep1Dusk.fogRgb[1] > 0.6f, "dusk fog is golden-amber");
    check(ep2Dusk.fogRgb[0] > 0.75f && ep2Dusk.fogRgb[2] < 0.2f, "dusk2 fog is fiery crimson-orange");
    check(ep2Dawn.fogStartMeters > 0.0f && ep2Dawn.fogEndMeters > ep2Dawn.fogStartMeters,
          "dawn2 fog range satisfies BoundaryFogPolicy fogStart > 0 && fogEnd > fogStart");

    // Verify hardcoded per-mission atmosphere table lookups across all 4 episodes.
    const auto mArt = pp::resolveHardcodedMissionAtmosphere("Art Research", "cretaceous13.zon", 12 * 60);
    const auto mRaptor = pp::resolveHardcodedMissionAtmosphere("Raptor Research", "cretaceous13.zon", 18 * 60);
    const auto mIguTrap = pp::resolveHardcodedMissionAtmosphere("Iguanodon Trap", "cretaceous24.zon", 18 * 60);
    const auto mIguPair = pp::resolveHardcodedMissionAtmosphere("Iguanodon Pair", "cretaceous24.zon", 0);
    const auto mWound = pp::resolveHardcodedMissionAtmosphere("Wounding Teeth", "cretaceous24.zon", 6 * 60);
    const auto mWager = pp::resolveHardcodedMissionAtmosphere("Triceratops Wager", "cretaceous13.zon", 0);
    const auto mTRex = pp::resolveHardcodedMissionAtmosphere("Trophy T-Rex", "cretaceous24.zon", 12 * 60);
    check(mArt.skyboxStem == "day" && !mArt.isNight, "Art Research hardcoded day");
    check(mRaptor.skyboxStem == "dusk" && !mRaptor.isNight, "Raptor Research hardcoded golden dusk");
    check(mIguTrap.skyboxStem == "dusk2" && !mIguTrap.isNight, "Iguanodon Trap hardcoded crimson dusk2");
    check(mIguPair.skyboxStem == "night2" && mIguPair.isNight && mIguPair.sceneLightTint[0] < 0.4f,
          "Iguanodon Pair hardcoded dark night2 with dim ambient");
    check(mWound.skyboxStem == "dawn2" && mWound.fogRgb[1] < 0.80f,
          "Wounding Teeth hardcoded muted yellow-olive dawn2 (not oversaturated neon)");
    check(mWager.skyboxStem == "night" && mWager.isNight, "Triceratops Wager hardcoded night");
    check(mTRex.skyboxStem == "day2" && !mTRex.isNight, "Trophy T-Rex hardcoded golden-ochre day2");
}

void testTsuHologramAndSpatialChunking() {
    // 1. 3D TSU Hologram map batches
    pp::TsuHologramTerrainCache cache{};
    cache.built = true;
    cache.minX = -100.0f; cache.maxX = 100.0f;
    cache.minZ = -100.0f; cache.maxZ = 100.0f;
    cache.minY = 0.0f; cache.maxY = 20.0f;
    const std::size_t gridVerts =
        static_cast<std::size_t>(pp::TsuHologramTerrainCache::kGridRes + 1u) *
        static_cast<std::size_t>(pp::TsuHologramTerrainCache::kGridRes + 1u);
    cache.normHeights.assign(gridVerts, 0.35f);
    cache.isWaterCell.assign(gridVerts, false);

    std::vector<pp::TsuHologramPin> pins{
        {0.0f, 0.0f, pp::TsuPinKind::Player},
        {20.0f, -15.0f, pp::TsuPinKind::TimePortal},
        {-30.0f, 40.0f, pp::TsuPinKind::TaggedDino},
    };
    const auto holo = pp::buildTsuHologramBatches(cache, 0.5f, 16.0f / 9.0f, pins);
    check(!holo.beamBatch.vertices.empty(), "TSU hologram builds projection beam fan");
    check(holo.glowBatch.vertices.empty(), "TSU hologram has no glowing border/frame around the terrain edges");
    check(!holo.terrainBatch.vertices.empty(), "TSU hologram builds 3D heightmap terrain mesh");
    check(!holo.gridAndPinsBatch.vertices.empty(), "TSU hologram builds green wireframe grid + pin stalks");
    check(holo.terrainBatch.texture.bound && holo.terrainBatch.state.vertexColor == pp::VertexColorMode::ModulateRgba,
          "TSU hologram batches have texture.bound=true and ModulateRgba vertex colors");

    // Clint 2026-12-23: no compass ring around the map; the hologram (terrain + pins) spins live
    // with the player's facing direction.
    const auto holoA = pp::buildTsuHologramBatches(cache, 0.0f, 16.0f / 9.0f, pins);
    const auto holoB = pp::buildTsuHologramBatches(cache, 1.5707963f, 16.0f / 9.0f, pins);
    check(holoA.terrainBatch.vertices.size() == holoB.terrainBatch.vertices.size() &&
              !holoA.terrainBatch.vertices.empty(),
          "TSU hologram terrain mesh is present at both facing angles");
    auto worldDiffers = [](const pp::DrawBatch& a, const pp::DrawBatch& b) {
        float d = 0.0f;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                d += std::fabs(a.world[r][c] - b.world[r][c]);
            }
        }
        return d > 0.5f;
    };
    check(worldDiffers(holoA.terrainBatch, holoB.terrainBatch),
          "TSU hologram terrain rotates live when player yaw changes by 90 degrees");
    check(worldDiffers(holoA.gridAndPinsBatch, holoB.gridAndPinsBatch),
          "TSU hologram pins/grid rotate live with the terrain when player yaw changes");
    // Terrain corner (0,0) local (-0.5, h, -0.5) mapped through the yaw world matrix must move.
    auto xform = [](const pp::Point& p, const pp::DrawBatch& b) {
        return pp::Point{
            p.x * b.world[0][0] + p.y * b.world[1][0] + p.z * b.world[2][0] + b.world[3][0],
            p.x * b.world[0][1] + p.y * b.world[1][1] + p.z * b.world[2][1] + b.world[3][1],
            p.x * b.world[0][2] + p.y * b.world[1][2] + p.z * b.world[2][2] + b.world[3][2]};
    };
    {
        const pp::Point corner = holoA.terrainBatch.vertices[0].position;
        const pp::Point a = xform(corner, holoA.terrainBatch);
        const pp::Point b = xform(corner, holoB.terrainBatch);
        const float moved = std::fabs(a.x - b.x) + std::fabs(a.z - b.z);
        check(moved > 0.2f, "TSU hologram terrain corner vertex moves when the player turns");
        // 90 degree turn keeps the corner at the same radius from the hologram center.
        const float ra = std::sqrt(a.x * a.x + a.z * a.z);
        const float rb = std::sqrt(b.x * b.x + b.z * b.z);
        check(std::fabs(ra - rb) < 1e-3f, "TSU hologram rotation preserves terrain corner radius");
    }
    // The projection light fan is a camera-facing fan anchored to the handheld TSU emitter and does
    // not twist with the rotating hologram, so it looks identical at every yaw angle.
    check(holoA.beamBatch.vertices.size() == holoB.beamBatch.vertices.size() &&
              !holoA.beamBatch.vertices.empty(),
          "TSU projection beam present at both facing angles");
    check(std::fabs(holoA.beamBatch.vertices[0].position.x - holoB.beamBatch.vertices[0].position.x) < 1e-5f &&
              std::fabs(holoA.beamBatch.vertices[0].position.z - holoB.beamBatch.vertices[0].position.z) < 1e-5f,
          "TSU projection beam apex stays anchored on the handheld emitter while turning");
    {
        bool same = holoA.beamBatch.vertices.size() == holoB.beamBatch.vertices.size();
        for (std::size_t i = 0; same && i < holoA.beamBatch.vertices.size(); ++i) {
            const auto& va = holoA.beamBatch.vertices[i];
            const auto& vb = holoB.beamBatch.vertices[i];
            same = std::fabs(va.position.x - vb.position.x) < 1e-6f &&
                   std::fabs(va.position.y - vb.position.y) < 1e-6f && va.alpha == vb.alpha;
        }
        check(same, "TSU projection fan stays stable (does not twist) while the hologram spins");
    }
    // Raised/scaled hologram: terrain stays centered on the rotation axis (mean x/z ~ 0).
    {
        float sx = 0.0f, sz = 0.0f;
        for (const auto& v : holoA.terrainBatch.vertices) { sx += v.position.x; sz += v.position.z; }
        const float n = static_cast<float>(holoA.terrainBatch.vertices.size());
        check(std::fabs(sx / n) < 1e-3f && std::fabs(sz / n) < 1e-3f,
              "TSU hologram terrain remains centered on its yaw rotation axis");
    }

    // 2. Static prop spatial chunk merging
    pp::PlacedModelScene scene{};
    for (int i = 0; i < 6; ++i) {
        pp::PlacedModelBatch pmb{};
        pmb.pass = pp::ModelRenderPass::Opaque;
        pmb.batch.texture.bound = true;
        pmb.batch.texture.id = 42u;
        pmb.batch.world = pp::identityMatrix();
        pmb.batch.world[3][0] = static_cast<float>(i * 5);
        pmb.batch.vertices.resize(3u);
        pmb.batch.vertices[0].position = pp::Point{0.0f, 0.0f, 0.0f};
        pmb.batch.vertices[1].position = pp::Point{1.0f, 0.0f, 0.0f};
        pmb.batch.vertices[2].position = pp::Point{0.0f, 1.0f, 0.0f};
        pmb.batch.indices = {0u, 1u, 2u};
        scene.batches.push_back(std::move(pmb));
    }
    const auto bounds = pp::mergeStaticPropsIntoSpatialChunks(scene, 96.0f);
    check(scene.batches.size() == 1u, "6 nearby same-material static props merge into 1 spatial chunk");
    check(bounds.size() == 1u && bounds[0].valid, "spatial chunk bounds populated");
    check(bounds[0].intersectsCircle2D(10.0f, 0.0f, 30.0f), "nearby camera intersects chunk bounds");
    check(!bounds[0].intersectsCircle2D(500.0f, 500.0f, 30.0f), "far camera culls chunk bounds");

    // 3. Match-long footprint persistence cap
    check(pp::FieldRuntimeConfig::kMatchLongFootprintDecalCap >= 4096u,
          "match-long footprint cap >= 4096");
}

} // namespace

int main() {
    testSwimmingAndQuicksandWalk();
    testEpisodeAtmosphere();
    testTsuHologramAndSpatialChunking();
    if (gFailures > 0) {
        std::cerr << "hunt_fixes_tests FAILED (" << gFailures << " failures)\n";
        return 1;
    }
    std::cout << "hunt_fixes_tests PASSED\n";
    return 0;
}
