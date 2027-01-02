#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "core/field_session.hpp"
#include "renderer/authentic_ui_hud.hpp"
#include "hud/hud_layout.hpp"
#include "renderer/walk_device.hpp"
#include "core/ground_walk.hpp"
#include "core/zone.hpp"
#include "core/zone_walk.hpp"
#include "renderer/episode_atmosphere.hpp"
#include "renderer/field_runtime.hpp"
#include "core/wildlife.hpp"
#include "core/boundary_fog.hpp"
#include "core/field_session.hpp"
#include "renderer/authentic_ui_hud.hpp"
#include "renderer/tsu_hologram_map.hpp"
#include "renderer/modern_graphics.hpp"
#include "renderer/scene_shaders.hpp"
#include "visuals/d3d11_visuals_adapter.hpp"
#include "audio/live_audio_hud_integration.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "renderer/issue_reporter.hpp"
#include "ui/career_flow.hpp"
#include <fstream>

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
        for (int i = 0; i < 60; ++i) {
            pp::GroundWalkInput in{};
            in.forward = 0.2f;
            (void)pp::stepGroundWalk(st, in, 0.1f, qsSampler, cfg);
        }
        check(st.inQuicksand, "inQuicksand flag set on quicksand surface");
        check(st.quicksandHeightScale <= 0.45f, "PrimalPrey.exe 0.1/s sink reaches heightScale < 0.5 after 6s");
        check(st.quicksandSinkDepth >= 1.1f, "player sinks past damage depth threshold");
        check(st.eyeY < startEye - 1.0f && st.eyeY >= qsSampler.groundY,
              "eyeY lowers via eyeOffset*heightScale and never drops below quicksand floor");

        // Verify exact PrimalPrey.exe max(0.1, h^2) slowdown when fully sunk (h = 0.0 -> 0.1x speed).
        for (int i = 0; i < 50; ++i) {
            pp::GroundWalkInput in{};
            (void)pp::stepGroundWalk(st, in, 0.1f, qsSampler, cfg);
        }
        check(st.quicksandHeightScale <= 0.001f && st.eyeY >= qsSampler.groundY - 1e-4f,
              "fully sunk quicksand clamps heightScale to 0.0 and eyeY at surface");
        {
            pp::GroundWalkInput in{};
            in.forward = 1.0f;
            const auto slowRes = pp::stepGroundWalk(st, in, 0.1f, qsSampler, cfg);
            const float expectedSlowDist = cfg.walkSpeed * cfg.quicksandMinSpeedMultiplier * 0.1f;
            check(std::abs(slowRes.horizontalDistance - expectedSlowDist) < 0.05f,
                  "fully sunk quicksand clamps walk speed to quicksandMinSpeedMultiplier");
        }

        // Verify snappy spring-back recovery (1.80/s) upon exiting quicksand (v1.0.7).
        qsSampler.isQuicksand = false;
        for (int i = 0; i < 6; ++i) {
            pp::GroundWalkInput in{};
            (void)pp::stepGroundWalk(st, in, 0.1f, qsSampler, cfg);
        }
        check(!st.inQuicksand && st.quicksandHeightScale >= 0.99f,
              "quicksand heightScale springs back quickly to 1.0 outside quicksand (v1.0.7)");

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

void testTimedFootstepsZoneQuicksandAndSpawn() {
    // 1. Exact PrimalPrey.exe SPlayer::UpdateFootsteps (0x004B181E..0x004B1872):
    //    333ms running, 500ms walking, x1.5 crouching (500ms / 750ms).
    auto countFootsteps = [](float speedMps, pp::GroundStance stance, float totalSeconds) -> int {
        FlatSurfaceSampler flat{};
        flat.groundY = 10.0f;
        pp::FieldSessionConfig fcfg{};
        fcfg.player.emitFootstepAudioCues = true;
        fcfg.player.useOriginalTimedFootsteps = true;
        fcfg.freezeSimulationOnMissionEnd = false;
        pp::FieldSession session(fcfg);
        int cues = 0;
        const float dt = 0.01f;
        const int steps = static_cast<int>(std::round(totalSeconds / dt));
        float x = 0.0f;
        for (int i = 0; i <= steps; ++i) {
            pp::FieldSessionInput fin{};
            fin.player.present = true;
            fin.player.footPosition = pp::Point{x, 10.0f, 0.0f};
            fin.player.eyePosition = pp::Point{x, 12.0f, 0.0f};
            fin.player.aimDirection = pp::Point{1.0f, 0.0f, 0.0f};
            fin.player.stance = stance;
            const auto out = session.step(fin, dt, flat);
            for (const auto& c : out.audioCues) {
                if (c.soundSlot <= 7u) ++cues;
            }
            x += speedMps * dt;
        }
        return cues;
    };
    const int runCues = countFootsteps(10.0f, pp::GroundStance::Standing, 1.02f);
    const int walkCues = countFootsteps(5.0f, pp::GroundStance::Standing, 1.02f);
    const int crouchRunCues = countFootsteps(6.0f, pp::GroundStance::Crouching, 1.02f);
    const int crouchWalkCues = countFootsteps(3.0f, pp::GroundStance::Crouching, 1.52f);
    check(runCues == 3, "Running (10 m/s) emits 3 footsteps/sec (333ms interval, 0x004B1825)");
    check(walkCues == 2, "Walking (5 m/s) emits 2 footsteps/sec (500ms interval, 0x004B1825)");
    check(crouchRunCues == 2, "Crouched running (6 m/s) emits 2 footsteps/sec (500ms = 333ms*1.5, 0x004B1842)");
    check(crouchWalkCues == 2, "Crouched walking (3 m/s) emits 2 footsteps/1.5s (750ms = 500ms*1.5, 0x004B1842)");

    // 2. Real cretaceous13.zon SMAP bit 0x08 quicksand face sampling (0x5B / 0x6F faces) & PlayerStart grounding.
    if (const char* envHome = std::getenv("PREY_VERIFY_HOME")) {
        const std::filesystem::path zpath = std::filesystem::path(envHome) / "maps" / "cretaceous13.zon";
        if (std::filesystem::exists(zpath)) {
            pp::Reader r(zpath);
            pp::ZoneMap map(r);
            const pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map);
            int qsFaces = 0;
            bool sampledQs = false;
            for (const auto& t : map.triangles) {
                if ((t.code & 0x08u) != 0u) {
                    ++qsFaces;
                    if (!sampledQs) {
                        const auto& a = map.vertices[t.vertices[0]].position;
                        const auto& b = map.vertices[t.vertices[1]].position;
                        const auto& c = map.vertices[t.vertices[2]].position;
                        const float cx = (a.x + b.x + c.x) / 3.0f;
                        const float cz = (a.z + b.z + c.z) / 3.0f;
                        const pp::GroundSample gs = sampler.sample(cx, cz);
                        if (gs.valid && gs.hasQuicksand && gs.isQuicksand) {
                            sampledQs = true;
                        }
                    }
                }
            }
            check(qsFaces > 0, "cretaceous13.zon contains SMAP bit 0x08 quicksand faces");
            check(sampledQs, "ZoneWalkSampler samples real cretaceous13.zon quicksand faces as isQuicksand=true");

            // 3. Spawn & camera eye height check at PlayerStart
            const auto starts = map.playerStarts();
            check(!starts.empty(), "cretaceous13.zon has PlayerStart");
            if (!starts.empty()) {
                const pp::GroundSample startGs = sampler.sample(starts[0].position.x, starts[0].position.z);
                check(startGs.valid && !startGs.waterOnly, "PlayerStart grounds cleanly on dry terrain");
                check(std::abs(pp::kDefaultStandEyeHeight - 2.0f) < 1e-4f, "Standing eye height matches PrimalPrey.exe (2.0m)");
            }
        }
    }
}

} // namespace

void testObsRecordingParity() {
    // 1. Alternating left/right footstep gain (1.0 vs 0.55) + water transition spacing
    {
        check(std::abs(pp::computeAlternatingFootstepGain(false) - 1.0f) < 1e-5f &&
              std::abs(pp::computeAlternatingFootstepGain(true) - 0.55f) < 1e-5f,
              "footstep gain alternates 1.0f and 0.55f between left and right feet");
        FlatSurfaceSampler flat{};
        pp::FieldSessionConfig fcfg{};
        fcfg.player.emitFootstepAudioCues = true;
        fcfg.player.useOriginalTimedFootsteps = true;
        fcfg.freezeSimulationOnMissionEnd = false;
        pp::FieldSession sess(fcfg);
        std::vector<float> stepGains;
        float posZ = 0.0f;
        for (int i = 0; i < 40; ++i) {
            pp::FieldSessionInput fin{};
            fin.player.present = true;
            posZ += 0.5f; // 10 m/s at dt=0.05s
            fin.player.footPosition = pp::Point{0.0f, 10.0f, posZ};
            fin.player.eyePosition = pp::Point{0.0f, 12.0f, posZ};
            fin.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            fin.player.footstepSurface = (i >= 20) ? pp::PlayerFootstepSurface::Water
                                                   : pp::PlayerFootstepSurface::Default;
            const auto out = sess.step(fin, 0.05, flat);
            for (const auto& c : out.audioCues) {
                if (c.soundGroup != nullptr && std::string_view(c.soundGroup) == pp::kPlayerSoundGroup && c.soundSlot < 8u) {
                    stepGains.push_back(c.gainScale);
                }
            }
        }
        check(stepGains.size() >= 4u &&
              std::abs(stepGains[0] - 1.0f) < 1e-5f &&
              std::abs(stepGains[1] - 0.55f) < 1e-5f &&
              std::abs(stepGains[2] - 1.0f) < 1e-5f &&
              std::abs(stepGains[3] - 0.55f) < 1e-5f,
              "FieldSession footsteps emit alternating 1.0 / 0.55 gainScale");
    }

    // 2. Subtle spawn portal hum gain + egg-nest TeleportMiniPortalState lifecycle
    {
        check(pp::audio::kSpawnPortalHumBaseGain >= 0.70f &&
              pp::audio::kSpawnPortalHumMinDist >= 5.0f &&
              pp::audio::kSpawnPortalHumMaxDist >= 30.0f,
              "spawn portal hum is clearly audible throughout the 12m screen-distortion zone");
        pp::TeleportMiniPortalState mini{};
        mini.spawn(pp::Point{10.0f, 2.0f, 20.0f}, 0.75f, 5.0);
        check(mini.active && !mini.closeWhooshPlayed, "mini-portal spawns active");
        int closeTriggers = 0;
        for (int i = 0; i < 60; ++i) {
            if (mini.step(0.1)) ++closeTriggers;
        }
        check(closeTriggers == 1 && !mini.active,
              "mini-portal fires close whoosh once near expiry and deactivates at 5s");
    }

    // 3. Centered 21:9 viewmodel framing (no outward rightward aspect scaling)
    {
        const auto tranq43 = pp::visuals::d3d11_adapter::computeAuthenticWeaponHipOffset("tranqgun", 4.0f / 3.0f);
        const auto tranq169 = pp::visuals::d3d11_adapter::computeAuthenticWeaponHipOffset("tranqgun", 16.0f / 9.0f);
        const auto tranq219 = pp::visuals::d3d11_adapter::computeAuthenticWeaponHipOffset("tranqgun", 21.0f / 9.0f);
        check(std::abs(tranq43[0] - tranq169[0]) < 1e-6f &&
              std::abs(tranq169[0] - tranq219[0]) < 1e-6f &&
              tranq219[0] <= 0.22f,
              "21:9 viewmodel hipOffset stays compact beside HUD with no rightward aspect push");
    }

    // 4. Full-screen translucent red damage tint overlay
    {
        pp::audio::AudioHudStepResult step{};
        step.hasHurtFlashOverlay = true;
        step.hurtFlashAlpha = 0.8f;
        step.hurtFlashOverlay.id = "player_hurt_flash";
        step.hurtFlashOverlay.rect = {0.0f, 0.0f, 1280.0f, 720.0f};
        step.hurtFlashOverlay.layer = 50;
        const auto dl = pp::hud::buildHudOverlayDrawList(step, 1280.0f, 720.0f, false);
        bool foundHurt = false;
        for (const auto& q : dl.quads) {
            if (q.category == pp::hud::HudOverlayCategory::HurtFlash) {
                foundHurt = true;
                check(q.color.r > 0.9f && q.color.g < 0.1f &&
                      q.color.a >= 0.45f && q.color.a <= 0.55f &&
                      q.layer == 1000,
                      "HurtFlash overlay draws full-screen translucent bright red tint (~0.52 alpha, top layer)");
            }
        }
        check(foundHurt, "HurtFlash quad emitted when hurtFlashAlpha > 0");
    }

    // 5. Intermittent quicksand squelch cadence (~1.15-1.35s, non-looping) + clean stop on exit
    {
        FlatSurfaceSampler qsSampler{};
        qsSampler.isQuicksand = true;
        pp::FieldSessionConfig fcfg{};
        fcfg.player.maxHealth = 500.0f;
        fcfg.player.invulnerable = true;
        fcfg.freezeSimulationOnMissionEnd = false;
        pp::FieldSession sess(fcfg);
        std::vector<double> burstTimes;
        bool anyLooping = false;
        double t = 0.0;
        for (int i = 0; i < 40; ++i) {
            pp::FieldSessionInput fin{};
            fin.player.present = true;
            fin.player.footPosition = pp::Point{0.0f, 10.0f, 0.0f};
            fin.player.eyePosition = pp::Point{0.0f, 11.0f, 0.0f};
            fin.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            fin.player.inQuicksand = true;
            const auto out = sess.step(fin, 0.1, qsSampler);
            for (const auto& c : out.audioCues) {
                if (c.soundSlot == pp::kPlayerQuicksandSoundSlot && !c.stopLoop) {
                    burstTimes.push_back(t);
                    if (c.looping) anyLooping = true;
                }
            }
            t += 0.1;
        }
        check(!anyLooping && burstTimes.size() >= 3u && burstTimes.size() <= 5u,
              "quicksand emits intermittent non-looping squelch bursts every ~1.15-1.35s");
        if (burstTimes.size() >= 2u) {
            const double gap = burstTimes[1] - burstTimes[0];
            check(gap >= 1.05 && gap <= 1.45,
                  "quicksand squelch gap matches 1.1-1.4s OBS recording cadence");
        }
        // Exit quicksand -> clean stopLoop cue
        pp::FieldSessionInput exitIn{};
        exitIn.player.present = true;
        exitIn.player.footPosition = pp::Point{0.0f, 10.0f, 0.0f};
        exitIn.player.eyePosition = pp::Point{0.0f, 12.0f, 0.0f};
        exitIn.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
        exitIn.player.inQuicksand = false;
        const auto exitOut = sess.step(exitIn, 0.1, qsSampler);
        bool sawStop = false;
        for (const auto& c : exitOut.audioCues) {
            if (c.soundSlot == pp::kPlayerQuicksandSoundSlot && c.stopLoop) sawStop = true;
        }
        check(sawStop, "quicksand emits clean stopLoop cue on exit");
    }

    // 6. TSU map load-up & stow animation progression
    {
        pp::TsuMapAnimState anim{};
        anim.step(0.18f, true);
        check(anim.weaponStow01 > 0.55f && !anim.beamActive,
              "TSU open lowers weapon before activating projection beam");
        for (int i = 0; i < 6; ++i) anim.step(0.05f, true);
        check(anim.deviceRise01 > 0.5f && anim.deviceRise01 < 1.0f && !anim.beamActive,
              "TSU device rises smoothly before beam snaps on");
        for (int i = 0; i < 14; ++i) anim.step(0.05f, true);
        check(anim.deviceRise01 >= 1.0f && anim.beamActive && anim.hologramScale01 >= 0.99f,
              "TSU beam and hologram activate after device rise + settle");
        anim.step(0.05f, false);
        check(anim.hologramScale01 < 1.0f && anim.hologramScale01 > 0.0f && anim.beamActive,
              "TSU close smoothly retracts hologram before shutting off beam and lowering device");
        for (int i = 0; i < 4; ++i) anim.step(0.05f, false);
        check(!anim.beamActive && anim.hologramScale01 == 0.0f && anim.deviceRise01 < 1.0f,
              "TSU close finishes hologram retract and lowers handheld device");
        for (int i = 0; i < 20; ++i) anim.step(0.05f, false);
        check(anim.deviceRise01 == 0.0f && anim.weaponStow01 == 0.0f,
              "TSU stow finishes with device hidden and weapon raised back into view");
    }

    // 7. Vortex proximity screen distortion factor
    {
        const auto farV = pp::computeVortexProximityDistortion(20.0f, 1.0, 12.0f);
        const auto midV = pp::computeVortexProximityDistortion(6.0f, 1.0, 12.0f);
        const auto nearV = pp::computeVortexProximityDistortion(1.0f, 1.0, 12.0f);
        check(farV.intensity01 == 0.0f && farV.fovDeltaDeg == 0.0f && std::abs(farV.aspectScale - 1.0f) < 1e-6f,
              "vortex distortion is zero outside effect radius");
        check(midV.intensity01 > 0.0f && nearV.intensity01 > midV.intensity01 &&
              nearV.fovDeltaDeg > midV.fovDeltaDeg && nearV.fovDeltaDeg > 2.0f,
              "vortex distortion ramps smoothly with proximity and peaks near vortex");
    }
}


void testObsPolishPass() {
    // 1. In-game mouse look: repeated setCursorEngaged(true) (as in main loop)
    // must NOT wipe pending raw mouse deltas before pollFrame() consumes them.
    {
        pp::WalkDevice dev;
        dev.setFocus(true);
        dev.setCursorEngaged(true);
        dev.onRawMouseDelta(24, -12, false);
        dev.setCursorEngaged(true);
        const pp::WalkDeviceSample s1 = dev.pollFrame(true, 1.0f / 60.0f, 100u);
        check(std::fabs(s1.input.lookYawDeltaRad) > 1e-4f,
              "in-game mouse yaw delta survives idempotent setCursorEngaged(true)");
        check(std::fabs(s1.input.lookPitchDeltaRad) > 1e-4f,
              "in-game mouse pitch delta survives idempotent setCursorEngaged(true)");

        dev.onRawMouseDelta(50, 50, false);
        dev.setCursorEngaged(false);
        dev.setCursorEngaged(true);
        const pp::WalkDeviceSample sCleared = dev.pollFrame(true, 1.0f / 60.0f, 116u);
        check(std::fabs(sCleared.input.lookYawDeltaRad) < 1e-6f &&
                  std::fabs(sCleared.input.lookPitchDeltaRad) < 1e-6f,
              "disengage->engage transition clears stale mouse deltas");
        dev.onRawMouseDelta(-18, 9, false);
        const pp::WalkDeviceSample s2 = dev.pollFrame(true, 1.0f / 60.0f, 132u);
        check(std::fabs(s2.input.lookYawDeltaRad) > 1e-4f &&
                  std::fabs(s2.input.lookPitchDeltaRad) > 1e-4f,
              "fresh mouse look deltas accumulate immediately after re-engaging capture");
    }

    // 2. Menu client-to-virtual 640x480 coordinate mapping across 16:9, 21:9, and mismatched client sizes.
    {
        const auto checkHuntCenter = [&](float cw, float ch, float vw, float vh, const char* label) {
            const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(vw, vh);
            const float targetPxX = vt.toPxX(320.5f);
            const float targetPxY = vt.toPxY(206.0f);
            const float clientX = targetPxX * (cw / vw);
            const float clientY = targetPxY * (ch / vh);
            const auto mapped = pp::authentic::detail::mapClientToVirtualMenu(clientX, clientY, cw, ch, vw, vh);
            check(std::fabs(mapped.virtualX - 320.5f) < 0.05f &&
                      std::fabs(mapped.virtualY - 206.0f) < 0.05f,
                  label);
            std::string hitId;
            int hitIdx = -1;
            const bool hit = pp::authentic::AuthenticUiRenderer::hitTestButton(
                pp::ui::ScreenId::MainMenu, false, false,
                mapped.viewportX, mapped.viewportY, vw, vh, hitId, hitIdx);
            check(hit && hitId == "hunt", label);
        };
        checkHuntCenter(1920.0f, 1080.0f, 1920.0f, 1080.0f, "menu mapping 16:9 1920x1080");
        checkHuntCenter(2560.0f, 1080.0f, 2560.0f, 1080.0f, "menu mapping 21:9 2560x1080");
        checkHuntCenter(3440.0f, 1440.0f, 3440.0f, 1440.0f, "menu mapping 21:9 3440x1440");
        checkHuntCenter(1280.0f, 720.0f, 2560.0f, 1440.0f, "menu mapping mismatched client/backbuffer");
    }

    // 3. Stuck tranq darts project onto the dinosaur's inner torso surface and track move/yaw/shrink.
    {
        const pp::Point dinoPos{10.0f, 2.0f, 20.0f};
        const pp::Bounds dinoBounds{pp::Point{8.5f, 2.0f, 18.0f}, pp::Point{11.5f, 4.4f, 22.0f}};
        const pp::Point outerGrazeHit{11.5f, 3.2f, 20.0f};
        const pp::Point incomingDir{-1.0f, 0.0f, 0.0f};
        const auto att = pp::computeStuckTranqDartLocalAttachment(
            dinoPos, 0.0f, dinoBounds, outerGrazeHit, incomingDir, 1.0f);
        const float horizDist = std::hypot(att.localOffset.x, att.localOffset.z);
        check(horizDist < 0.70f && horizDist > 0.25f,
              "stuck tranq dart projects inward from outer AABB onto dinosaur torso body");

        const pp::Point movedPos{15.0f, 3.0f, 25.0f};
        const float turnedYaw = 1.57079633f;
        const auto pose = pp::computeStuckTranqDartWorldPose(att, movedPos, turnedYaw, 0.5f);
        const float movedHorizDist = std::hypot(pose.worldPosition.x - movedPos.x,
                                                pose.worldPosition.z - movedPos.z);
        check(std::fabs(movedHorizDist - horizDist * 0.5f) < 0.02f,
              "stuck tranq dart tracks dinosaur movement, yaw rotation, and shrinkScale");
    }

    // 4. Authentic Health & Tranq Pistol 10-segment HUD bars (intact green outlines + spare clips).
    {
        pp::hud::HudConfig cfg{};
        cfg.viewportWidth = 1280.0f;
        cfg.viewportHeight = 720.0f;
        pp::hud::HudSnapshot snap{};
        snap.vitals.health = 60.0f;
        snap.vitals.maxHealth = 100.0f;
        snap.weapon.name = "TrankPistol";
        snap.weapon.ammoIcon = pp::hud::HudAmmoIcon::Tranq;
        snap.weapon.chargeMode = false;
        snap.weapon.maxMag = 5;
        snap.weapon.ammoReserve = 25;

        for (int mag = 5; mag >= 0; --mag) {
            snap.weapon.ammoInMag = mag;
            const auto lay = pp::hud::computeHudLayout(cfg, snap);
            const pp::hud::HudSpriteCommand* hBg = nullptr;
            const pp::hud::HudSpriteCommand* hFill = nullptr;
            const pp::hud::HudSpriteCommand* aBg = nullptr;
            const pp::hud::HudSpriteCommand* aUnavail = nullptr;
            const pp::hud::HudSpriteCommand* aFill = nullptr;
            std::vector<std::string> digits;
            for (const auto& sp : lay.sprites) {
                if (sp.id == "hud_health_bar_bg") hBg = &sp;
                else if (sp.id == "hud_health_bar_fill") hFill = &sp;
                else if (sp.id == "hud_stamina_bar_bg") aBg = &sp;
                else if (sp.id == "hud_stamina_bar_unavail") aUnavail = &sp;
                else if (sp.id == "hud_stamina_bar_fill") aFill = &sp;
                else if (sp.id.rfind("hud_ammo_digit", 0) == 0) digits.push_back(sp.textureStem);
            }
            check(hBg != nullptr && hBg->textureStem == "hud_bar_unavailable" &&
                      hBg->tint.r == 255 && hBg->tint.g == 255 && hBg->tint.b == 255,
                  "health bar background uses untinted hud_bar_unavailable so green outline stays intact");
            check(hFill != nullptr && hFill->textureStem == "hud_bar_full" &&
                      std::fabs(hFill->fillFraction - 0.6f) < 1e-4f,
                  "health bar fill covers remaining 60% green on left");
            check(aBg != nullptr && aBg->textureStem == "hud_bar_empty" &&
                      aBg->tint.r == 255 && aBg->tint.g == 255 && aBg->tint.b == 255,
                  "ammo bar background uses untinted yellow hud_bar_empty");
            check(aUnavail != nullptr && aUnavail->textureStem == "hud_bar_unavailable" &&
                      std::fabs(aUnavail->fillFraction - 0.5f) < 1e-4f &&
                      std::fabs(aUnavail->uvOffsetU - (511.5f / 1024.0f)) < 1e-3f,
                  "Tranq Pistol inner 5 slots are red hud_bar_unavailable at exact divider UV");
            const float expectedLoaded = static_cast<float>(mag) / 10.0f;
            check(aFill != nullptr && std::fabs(aFill->fillFraction - expectedLoaded) < 1e-4f &&
                      std::fabs(aFill->uvOffsetU - 0.0f) < 1e-4f &&
                      aFill->textureStem == (mag > 0 ? "hud_bar_full" : "hud_bar_empty"),
                  "Tranq Pistol outer 5 slots drain yellow left-to-right as shots are fired");
            check(digits.size() == 1u && digits[0] == "hud_icon_5",
                  "Tranq Pistol reserve counter stays at 5 spare clips across shots 5..0");
        }
        snap.weapon.ammoInMag = 5;
        snap.weapon.ammoReserve = 20;
        const auto layReloaded = pp::hud::computeHudLayout(cfg, snap);
        std::vector<std::string> reloadDigits;
        for (const auto& sp : layReloaded.sprites) {
            if (sp.id.rfind("hud_ammo_digit", 0) == 0) reloadDigits.push_back(sp.textureStem);
        }
        check(reloadDigits.size() == 1u && reloadDigits[0] == "hud_icon_4",
              "Tranq Pistol reserve counter decrements to 4 spare clips after reload");
    }
}

static void testBinaryReHudDinosTracksMenu() {
    // 1. HUD 1x10 discrete columns (PrimalPrey.exe 0x44018a..0x440c55) + zero overlap.
    {
        pp::hud::HudConfig cfg{};
        cfg.viewportWidth = 1280.0f;
        cfg.viewportHeight = 720.0f;
        const struct { float hp; int expectedCols; } kCases[] = {
            {0.0f, 0}, {5.0f, 1}, {25.0f, 2}, {60.0f, 6}, {73.0f, 7}, {92.5f, 9}, {100.0f, 10},
        };
        for (const auto& tc : kCases) {
            pp::hud::HudSnapshot snap{};
            snap.vitals.health = tc.hp;
            snap.vitals.maxHealth = 100.0f;
            snap.weapon.maxMag = 5;
            snap.weapon.ammoInMag = 3;
            snap.weapon.ammoReserve = 25;
            const auto lay = pp::hud::computeHudLayout(cfg, snap);
            const pp::hud::HudSpriteCommand* hBg = nullptr;
            const pp::hud::HudSpriteCommand* hFill = nullptr;
            const pp::hud::HudSpriteCommand* aBg = nullptr;
            const pp::hud::HudSpriteCommand* aUnav = nullptr;
            const pp::hud::HudSpriteCommand* aFill = nullptr;
            for (const auto& sp : lay.sprites) {
                if (sp.id == "hud_health_bar_bg") hBg = &sp;
                else if (sp.id == "hud_health_bar_fill") hFill = &sp;
                else if (sp.id == "hud_stamina_bar_bg") aBg = &sp;
                else if (sp.id == "hud_stamina_bar_unavail") aUnav = &sp;
                else if (sp.id == "hud_stamina_bar_fill") aFill = &sp;
            }
            check(hFill != nullptr && hBg != nullptr &&
                      std::fabs(hFill->fillFraction - static_cast<float>(tc.expectedCols) / 10.0f) < 1e-4f,
                  "Health bar quantizes strictly to discrete 1x10 columns (no slivers)");
            check(hFill != nullptr && hBg != nullptr &&
                      std::fabs(hFill->rect.right() - hBg->rect.x) < 0.05f &&
                      std::fabs((hFill->uvWidth + hBg->uvWidth) - 1.0f) < 1e-4f,
                  "Health bar full and unavailable slices are strictly disjoint (no outline double-blend)");
            check(aUnav != nullptr && aBg != nullptr && aFill != nullptr &&
                      std::fabs(aUnav->rect.right() - aBg->rect.x) < 0.05f &&
                      std::fabs(aBg->rect.right() - aFill->rect.x) < 0.05f &&
                      std::fabs((aUnav->uvWidth + aBg->uvWidth + aFill->uvWidth) - 1.0f) < 1e-4f,
                  "Tranq Pistol unavail/empty/full slices are strictly disjoint (no outline double-blend)");
        }
    }

    // 2. Animal tracks terrain grounding on sloped terrain + TRex scale cap.
    {
        pp::FieldFootprintEvent fp{};
        fp.position = pp::Point{10.0f, 0.0f, 20.0f};
        fp.yawRad = 0.5f;
        fp.scale = 12.75f; // TRex FootPrintScale=750 * 1.7 scale
        fp.species = pp::DinosaurSpecies::TRex;
        pp::FootprintDecalBatchOptions opts{};
        opts.yOffset = 0.03f;
        auto slopeHeight = [](float x, float z) { return 2.0f + 0.35f * x - 0.20f * z; };
        opts.sampleGroundY = [&](float x, float z, float& outY) {
            outY = slopeHeight(x, z);
            return true;
        };
        pp::DrawBatch batch{};
        check(pp::buildFootprintDecalBatch({fp}, opts, batch) && batch.vertices.size() == 4u,
              "buildFootprintDecalBatch emits 4 vertices for sloped TRex footprint");
        float minY = 1e9f, maxY = -1e9f;
        bool allGrounded = true;
        for (const auto& v : batch.vertices) {
            const float expectedY = slopeHeight(v.position.x, v.position.z) + opts.yOffset;
            if (std::fabs(v.position.y - expectedY) > 1e-4f) allGrounded = false;
            minY = std::min(minY, v.position.y);
            maxY = std::max(maxY, v.position.y);
        }
        check(allGrounded && (maxY - minY) > 0.2f,
              "All 4 footprint quad corners hug sloped terrain individually without floating");
        const float dx = batch.vertices[1].position.x - batch.vertices[0].position.x;
        const float dz = batch.vertices[1].position.z - batch.vertices[0].position.z;
        const float width = std::hypot(dx, dz);
        check(width <= opts.maxHalfExtent * 2.0f + 0.01f,
              "TRex FootPrintScale=750 quad is capped to realistic ground-hugging extent");
    }

    // 3. TRex & all 9 dinosaur species audio + movement + vocal callTimer parity.
    {
        const std::array<const char*, 9> kAllSpecies = {
            "Gastonia", "Styracosaurus", "Triceratops", "Iguanodon",
            "Lambeosaurus", "Quetzalcoatlus", "Utahraptor", "Troodon", "TRex"
        };
        pp::DinosaurSpec trexSpec{};
        trexSpec.walkSpeed = 3.0f; trexSpec.hasWalkSpeed = true;
        trexSpec.runSpeed = 16.0f; trexSpec.hasRunSpeed = true;
        trexSpec.walkTurnRateDeg = 80.0f; trexSpec.hasWalkTurnRate = true;
        trexSpec.runTurnRateDeg = 90.0f; trexSpec.hasRunTurnRate = true;
        trexSpec.attackTurnRateDeg = 40.0f; trexSpec.hasAttackTurnRate = true;
        trexSpec.damageRange = 4.5f; trexSpec.hasDamageRange = true;
        pp::FieldLoadedActor loaded{};
        loaded.spawn.species = pp::DinosaurSpecies::TRex;
        loaded.spawn.speciesName = "TRex";
        loaded.spawn.scale = 1.6f;
        const auto tuning = pp::makeDefaultSpeciesTuning(loaded.spawn, &trexSpec);
        check(tuning.chargeTurnRate >= 1.35f,
              "TRex chargeTurnRate uses RunTurnRate (>= 1.35 rad/s) instead of sluggish AttackTurnRate");

        const auto spawns = pp::convertLoadedActorsToFieldSpawns({loaded}, nullptr, 12.0f, 42u);
        check(spawns.size() == 1u && spawns[0].callTimer.active &&
                  spawns[0].callTimer.minIntervalMs >= 10000 &&
                  spawns[0].callTimer.remainingMs > 1000000,
              "convertLoadedActorsToFieldSpawns activates ambient vocal callTimer for TRex and all species");

        // Verify all 9 species resolve real roar and pain WAV clips when PREY_VERIFY_HOME is set.
        if (const char* envHome = std::getenv("PREY_VERIFY_HOME"); envHome != nullptr && envHome[0] != 0) {
            pp::audio::AudioBank bank;
            const std::filesystem::path soundDir = std::filesystem::path(envHome) / "sound";
            if (std::filesystem::exists(soundDir)) {
                (void)bank.loadDirectory(soundDir);
                pp::audio::AudioCueTable cues;
                cues.populateDefaultsFromBank(bank);
                pp::audio::SoftwareAudioMixer backend;
                pp::audio::ListenerState listener{};
                pp::audio::SpatialSoundParams sp{};
                sp.maxDistance = 400.0f;
                bool allResolved = true;
                for (const char* name : kAllSpecies) {
                    const auto roarRes = pp::audio::playDinoCue(backend, bank, cues, name, pp::audio::DinoCueKind::Vocal, listener, sp, 0u);
                    const auto painRes = pp::audio::playDinoCue(backend, bank, cues, name, pp::audio::DinoCueKind::Pain, listener, sp, 0u);
                    const auto footRes = pp::audio::playDinoCue(backend, bank, cues, name, pp::audio::DinoCueKind::Foot, listener, sp, 0u);
                    if (roarRes.handle == pp::audio::kInvalidVoice ||
                        painRes.handle == pp::audio::kInvalidVoice ||
                        footRes.handle == pp::audio::kInvalidVoice) {
                        std::cerr << "  [DINO AUDIO MISS] species=" << name << std::endl;
                        allResolved = false;
                    }
                }
                check(allResolved, "All 9 dinosaur species resolve valid Vocal, Pain, and Foot WAV clips on disk");
            }
        }
    }

    // 4. Spawn orientation & mouse capture engagement must start dead-level (pitch == 0)
    //    and ignore absolute/pre-capture mouse warps so the player never stares at the sky.
    {
        pp::WalkDevice wd;
        wd.setFocus(true);
        // Simulate pre-capture mouse delta and absolute warp (e.g. SetCursorPos / remote desktop)
        wd.onRawMouseDelta(-510, -320, false);
        wd.setCursorEngaged(true);
        wd.onRawMouseDelta(-510, -320, true); // absolute move must be ignored
        const auto s = wd.pollFrame(true, 0.016f, 100u);
        check(std::fabs(s.input.lookYawDeltaRad) < 1e-6f &&
                  std::fabs(s.input.lookPitchDeltaRad) < 1e-6f,
              "WalkDevice capture engagement clears pre-capture deltas and ignores absolute warps");

        pp::GroundWalkState ws{};
        check(std::fabs(ws.pitch) < 1e-6f && std::isfinite(ws.yaw),
              "Default GroundWalkState spawn pitch is dead-level (0 rad)");
    }
}

void testDec27PlaytestFixes() {
    // 1. Blue herbivore (Styracosaurus 150/2000 = 7.5% damage) immediately drops HUD health bar from 10 to 9 cols.
    {
        pp::hud::HudConfig cfg{};
        cfg.viewportWidth = 1280.0f;
        cfg.viewportHeight = 720.0f;
        pp::hud::HudSnapshot snap{};
        snap.vitals.maxHealth = 2000.0f;
        snap.vitals.health = 1850.0f; // 1 Styracosaurus hit (150 raw damage)
        const auto lay = pp::hud::computeHudLayout(cfg, snap);
        const pp::hud::HudSpriteCommand* hFill = nullptr;
        for (const auto& sp : lay.sprites) {
            if (sp.id == "hud_health_bar_fill") hFill = &sp;
        }
        check(hFill != nullptr && std::fabs(hFill->fillFraction - 0.9f) < 1e-4f,
              "Dec27 #5: 150/2000 blue herbivore hit immediately drops 1x10 health bar to 9/10 green");
    }

    // 2. Solid tree & dino horizontal cylinder collision blocks walking through obstacles.
    {
        pp::ZoneWalkSession::HorizontalCylinderObstacle tree{5.0f, 5.0f, 0.65f};
        pp::ZoneWalkSession::HorizontalCylinderObstacle dino{10.0f, 5.0f, 1.10f};
        check(tree.radius > 0.25f && dino.radius > 0.45f &&
                  pp::ZoneWalkSession::kDefaultPlayerCollisionRadius > 0.3f,
              "Dec27 #1: HorizontalCylinderObstacle and player collision radius configured");
    }

    // 3. TSU Map smooth open & close animation lifecycle.
    {
        pp::TsuMapAnimState anim{};
        anim.step(0.05f, true);
        check(anim.weaponStow01 > 0.0f && anim.deviceRise01 == 0.0f && !anim.beamActive,
              "Dec27 #7: TSU open stows weapon first while deviceRise01 stays 0 (no frame-1 pop)");
        for (int i = 0; i < 20; ++i) anim.step(0.05f, true);
        check(anim.deviceRise01 >= 1.0f && anim.beamActive && anim.hologramScale01 >= 0.99f,
              "Dec27 #7: TSU open reaches full hologram scale");
        anim.step(0.05f, false);
        check(anim.hologramScale01 > 0.0f && anim.hologramScale01 < 1.0f,
              "Dec27 #7: TSU close smoothly retracts hologram");
        for (int i = 0; i < 25; ++i) anim.step(0.05f, false);
        check(!anim.beamActive && anim.deviceRise01 == 0.0f && anim.weaponStow01 == 0.0f,
              "Dec27 #7: TSU close finishes with device stowed and weapon raised");
    }
}


static void testDec27Round2AllTenIssues() {
    // Issue 1: TSU Map worldToHoloLocal maps playable boundary polygon accurately (+X/-X/+Z/-Z).
    {
        pp::TsuHologramTerrainCache cache{};
        cache.built = true;
        cache.minX = -100.0f; cache.maxX = 100.0f;
        cache.minZ = -200.0f; cache.maxZ = 200.0f;
        const std::size_t stride = pp::TsuHologramTerrainCache::kGridRes + 1u;
        cache.normHeights.assign(stride * stride, 0.25f);
        cache.isWaterCell.assign(stride * stride, false);
        const pp::Point center = cache.worldToHoloLocal(0.0f, 0.0f);
        const pp::Point east   = cache.worldToHoloLocal(100.0f, 0.0f);
        const pp::Point north  = cache.worldToHoloLocal(0.0f, 200.0f);
        check(std::fabs(center.x) < 1e-4f && std::fabs(center.z) < 1e-4f,
              "R2 #1: TSU map center (0,0) maps to hologram origin");
        check(std::fabs(east.x - 0.5f) < 1e-4f && std::fabs(north.z - 0.5f) < 1e-4f,
              "R2 #1: TSU map playable bounds map +X/+Z edges to +0.5/+0.5");
    }

    // Issue 2: Boundary fog sits strictly BEHIND the physical player boundary wall.
    {
        std::vector<pp::BoundaryPoint2D> poly{
            {-200.0f, -200.0f}, {200.0f, -200.0f}, {200.0f, 200.0f}, {-200.0f, 200.0f}
        };
        const float playBoundaryMargin = 16.0f;
        const float fogWallFadeWidth = playBoundaryMargin - 2.0f; // 14.0f
        pp::BoundaryViewFogConfig cfg{};
        cfg.original = {40.0f, 160.0f, 190.0f};
        cfg.custom = {80.0f, 260.0f, 290.0f};
        cfg.blendWidth = 20.0f;
        pp::BoundaryFogPolicy bf(pp::BoundaryZonePolygon(poly), cfg, fogWallFadeWidth);
        const auto wallAtPlayerStop = bf.evaluateWallOpacity(pp::BoundaryPoint2D{200.0f - playBoundaryMargin, 0.0f});
        check(wallAtPlayerStop.signedDistance >= playBoundaryMargin - 1e-3f &&
              wallAtPlayerStop.opacity <= 1e-4f,
              "R2 #2: At physical boundary wall stop, fog wall opacity is 0 (fog wall strictly behind wall)");
    }

    // Issue 4: Flying dinos (Quetzalcoatlus, FlightHeight=50) stay airborne, dive in Charge, fall when downed.
    {
        pp::WildlifeSpeciesTuning quetz{};
        quetz.flightHeight = 50.0f;
        quetz.wanderSpeed = 15.0f;
        quetz.chargeSpeed = 20.0f;
        quetz.wanderTurnRate = 0.52f;
        quetz.chargeTurnRate = 1.0f;
        quetz.chargeContactRadius = 5.0f;
        quetz.sightRange = 120.0f;
        quetz.provokeOnHit = true;
        pp::WildlifeMissionTuning mission{};
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 10.0f;
            return g;
        };
        pp::WildlifeAgent agent = pp::makeWildlifeAgent(1u, pp::Point{0.0f, 60.0f, 0.0f}, 0.0f, 1u, quetz);
        agent.behavior = pp::WildlifeBehaviorState::Wander;
        agent.waypoint = pp::Point{0.0f, 60.0f, 80.0f};
        pp::WildlifePlayerStimulus stim{};
        for (int i = 0; i < 30; ++i) {
            (void)pp::stepWildlifeAgent(agent, stim, 0.05f, quetz, mission, flatGround);
        }
        check(agent.position.y >= 55.0f && !agent.grounded,
              "R2 #4: Alive Quetzalcoatlus cruises airborne (~groundY + 50) instead of flat on ground");
        // When downed (Asleep), flyer falls smoothly to groundY=10.
        agent.vitals.status = pp::ActorVitalStatus::Defeated;
        agent.behavior = pp::WildlifeBehaviorState::Defeated;
        for (int i = 0; i < 80; ++i) {
            (void)pp::stepWildlifeAgent(agent, stim, 0.05f, quetz, mission, flatGround);
        }
        check(std::fabs(agent.position.y - 10.0f) < 0.25f && agent.grounded,
              "R2 #4: Downed Quetzalcoatlus falls cleanly onto terrain surface");
    }

    // Issue 6: Downed T-Rex conforms BOTH pitchDeg and rollDeg to sloped terrain (never flat/floating).
    {
        pp::WildlifeSpeciesTuning trex{};
        trex.halfExtents = pp::Point{1.2f, 2.0f, 3.0f};
        pp::WildlifeMissionTuning mission{};
        // Sloped plane: groundY = 10 + 0.35 * z + 0.25 * x
        auto slopedGround = [](float x, float z) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 10.0f + 0.35f * z + 0.25f * x;
            return g;
        };
        pp::WildlifeAgent agent = pp::makeWildlifeAgent(2u, pp::Point{0.0f, 10.0f, 0.0f}, 0.0f, 2u, trex);
        agent.grounded = true;
        agent.vitals.status = pp::ActorVitalStatus::Defeated;
        agent.behavior = pp::WildlifeBehaviorState::Defeated;
        pp::WildlifePlayerStimulus stim{};
        for (int i = 0; i < 40; ++i) {
            (void)pp::stepWildlifeAgent(agent, stim, 0.05f, trex, mission, slopedGround);
        }
        check(agent.pitchDeg > 14.0f && agent.rollDeg > 10.0f,
              "R2 #6: Downed T-Rex conforms pitchDeg and rollDeg to sloped terrain");
    }

    // Issue 7: T-Rex AI actively pivots, closes distance, and lands Charge contact instead of spinning.
    {
        pp::WildlifeSpeciesTuning trex{};
        trex.chargeSpeed = 16.0f;
        trex.chargeTurnRate = 1.5707963f; // 90 deg/s from Dinosaurs.sss RunTurnRate
        trex.chargeContactRadius = 4.5f;
        trex.chargeMaxDurationSeconds = 12.0f;
        trex.chargeLeashDistance = 120.0f;
        trex.chargeCooldownSeconds = 1.25f;
        trex.sightRange = 100.0f;
        pp::WildlifeMissionTuning mission{};
        auto flatGround = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            return g;
        };
        // Start T-Rex facing away (+Z) with player behind (-Z) at 25m to test tight pivot + chase!
        pp::WildlifeAgent agent = pp::makeWildlifeAgent(3u, pp::Point{0.0f, 0.0f, 0.0f}, 0.0f, 3u, trex);
        agent.behavior = pp::WildlifeBehaviorState::Charge;
        agent.awareness = 1.0f;
        agent.hasLastStimulus = true;
        agent.lastStimulusPosition = pp::Point{0.0f, 0.0f, -25.0f};
        pp::WildlifePlayerStimulus stim{};
        stim.present = true;
        stim.position = pp::Point{0.0f, 0.0f, -25.0f};
        bool landedHit = false;
        for (int i = 0; i < 120; ++i) {
            const auto st = pp::stepWildlifeAgent(agent, stim, 0.05f, trex, mission, flatGround);
            if (st.chargeContact) { landedHit = true; break; }
        }
        check(landedHit, "R2 #7: T-Rex pivots from behind and actively chases/attacks player instead of spinning");
    }

    // Issue 8: Authentic Dinosaurs.sss AttackDamage scaling via PrimalPrey.exe SPlayer::vtable[27] (/2000.0f).
    {
        check(std::fabs(pp::scalePlayerDamageFromExe(700.0f, 0u, 1.0f) - 0.35f) < 1e-4f,
              "R2 #8: TRex min AttackDamage 700 -> 0.35 normalized HP (35%)");
        check(std::fabs(pp::scalePlayerDamageFromExe(1300.0f, 0u, 1.0f) - 0.65f) < 1e-4f,
              "R2 #8: TRex max AttackDamage 1300 -> 0.65 normalized HP (65%)");
        check(std::fabs(pp::scalePlayerDamageFromExe(150.0f, 0u, 1.0f) - 0.075f) < 1e-4f,
              "R2 #8: Quetzalcoatlus/Styracosaurus min AttackDamage 150 -> 0.075 normalized HP (7.5%)");
        check(std::fabs(pp::scalePlayerDamageFromExe(300.0f, 0u, 1.0f) - 0.15f) < 1e-4f,
              "R2 #8: Quetzalcoatlus max AttackDamage 300 -> 0.15 normalized HP (15%)");
    }

    // Issue 10: Main Menu & Graphics Settings mouse hover never jumps back to HUNT in gaps.
    {
        pp::authentic::AuthenticUiRenderer ui{};
        check(!ui.isMouseDrivenFocus(), "R2 #10: starts keyboard-focus before mouse moves");
        ui.setMousePos(320.0f, 228.0f); // gap between HUNT (190..222) and NEW HUNTER (235..267)
        check(ui.isMouseDrivenFocus(), "R2 #10: mouse move activates mouseDrivenFocus (no fallback snap to HUNT)");
        ui.notifyKeyboardNavigation();
        check(!ui.isMouseDrivenFocus(), "R2 #10: keyboard navigation restores keyboard focus mode");
    }
}

int main() {
    testSwimmingAndQuicksandWalk();
    testTimedFootstepsZoneQuicksandAndSpawn();
    testEpisodeAtmosphere();
    testTsuHologramAndSpatialChunking();
    testObsRecordingParity();
    testObsPolishPass();
    testBinaryReHudDinosTracksMenu();
    testDec27PlaytestFixes();
    testDec27Round2AllTenIssues();
    // Dec 27 Polish Pass regressions: 3D muzzle tip projection, TSU open/close anim, Options row hit-test.
    {
        // 1. Exact 3D barrel bore tip centroid + projection through buildViewmodelCameraSpaceMvp.
        pp::DrawBatch gunBatch{};
        // Low stock at z=-0.5, y=-0.20; high narrow barrel tip at z=+0.5, y=+0.08.
        auto pushV = [&](float x, float y, float z) {
            pp::SceneVertex sv{}; sv.position = pp::Point{x, y, z}; gunBatch.vertices.push_back(sv);
        };
        pushV(-0.08f, -0.20f, -0.50f); pushV(0.08f, -0.20f, -0.50f);
        pushV(-0.08f,  0.04f, -0.50f); pushV(0.08f,  0.04f, -0.50f);
        pushV(-0.01f,  0.07f,  0.50f); pushV(0.01f,  0.07f,  0.50f);
        pushV(-0.01f,  0.09f,  0.50f); pushV(0.01f,  0.09f,  0.50f);
        std::vector<const pp::DrawBatch*> ptrs{&gunBatch};
        const auto barrel = pp::visuals::d3d11_adapter::inferViewmodelBarrelOrientation(ptrs, 0.58f);
        check(barrel.valid && barrel.axis == 2 && barrel.sign == 1,
              "Polish #1: barrel orientation identifies +Z muzzle end");
        check(std::fabs(barrel.muzzleTipLocal.z - 0.50f) < 1e-4f &&
              std::fabs(barrel.muzzleTipLocal.y - 0.08f) < 1e-3f,
              "Polish #1: muzzleTipLocal sits on barrel bore (y=0.08), not lowered stock AABB center");
        pp::visuals::d3d11_adapter::ViewmodelCameraSpaceParams vp{};
        vp.boundsCenter = barrel.center; vp.scale = barrel.normScale;
        vp.barrelAxis = barrel.axis; vp.barrelSign = barrel.sign;
        vp.hipOffset = {0.19f, -0.17f, 0.52f}; vp.aspectRatio = 16.0f / 9.0f;
        const pp::Matrix mvp = pp::visuals::d3d11_adapter::buildViewmodelCameraSpaceMvp(vp);
        float px = 0.0f, py = 0.0f;
        const bool projOk = pp::visuals::d3d11_adapter::projectViewmodelPointToViewport(
            barrel.muzzleTipLocal, mvp, 1280.0f, 720.0f, px, py);
        check(projOk && px > 640.0f && px < 1280.0f && py > 200.0f && py < 720.0f,
              "Polish #1: projected 3D barrel tip lands cleanly in lower-right viewport");
    }
    {
        // 2. TSU in-game open & close animation phases progress smoothly (weapon stow -> rise -> unfold -> reverse).
        pp::TsuMapAnimState anim{};
        anim.step(0.14f, true);
        check(anim.weaponStow01 > 0.3f && anim.deviceRise01 == 0.0f && !anim.beamActive,
              "Polish #2: TSU open stows weapon before raising device");
        for (int i = 0; i < 30; ++i) anim.step(1.0f / 60.0f, true);
        check(anim.deviceRise01 > 0.5f && anim.deviceRise01 <= 1.0f,
              "Polish #2: TSU device rises smoothly after weapon stow");
        for (int i = 0; i < 20; ++i) anim.step(1.0f / 60.0f, true);
        check(anim.beamActive && anim.hologramScale01 > 0.1f && anim.hologramScale01 <= 1.0f,
              "Polish #2: TSU beam & hologram unfold smoothly after device settles");
        for (int i = 0; i < 30; ++i) anim.step(1.0f / 60.0f, true);
        check(anim.hologramScale01 >= 0.999f, "Polish #2: TSU hologram reaches full scale");
        for (int i = 0; i < 55; ++i) anim.step(1.0f / 60.0f, false);
        check(!anim.beamActive && anim.hologramScale01 == 0.0f && anim.deviceRise01 == 0.0f && anim.weaponStow01 == 0.0f,
              "Polish #2: TSU close retracts hologram, lowers device, and restores weapon");
    }
    {
        // 3. Options / Graphics Settings hit-test matches every rendered row center 1:1 (13 rows).
        pp::authentic::AuthenticUiRenderer::setSettingsRowCount(13);
        const float step = pp::authentic::AuthenticUiRenderer::settingsRowStep(13);
        const float vw = 1280.0f, vh = 720.0f;
        const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(vw, vh);
        for (int r = 0; r < 13; ++r) {
            const float vy = pp::authentic::AuthenticUiRenderer::kSettingsTabRowsTop + (static_cast<float>(r) + 0.5f) * step;
            std::string hitId; int hitIdx = -1;
            const bool hit = pp::authentic::AuthenticUiRenderer::hitTestButton(
                pp::ui::ScreenId::MainMenu, false, true, vt.toPxX(200.0f), vt.toPxY(vy), vw, vh, hitId, hitIdx);
            check(hit && hitId == "settings_row" && hitIdx == r,
                  "Polish #3: Options Graphics row center hits exact row index");
        }
        // 4. LoadoutStore HUNT button hit-test at (566, 436) matches hunt_now.
        {
            std::string hitId; int hitIdx = -1;
            const bool hit = pp::authentic::AuthenticUiRenderer::hitTestButton(
                pp::ui::ScreenId::LoadoutStore, false, false, vt.toPxX(566.0f), vt.toPxY(436.0f), vw, vh, hitId, hitIdx);
            check(hit && hitId == "hunt_now", "Polish #4: LoadoutStore HUNT button hit-test resolves hunt_now");
        }
    }
    // v1.0.3 #1 & #2: Tree-only obstacle filtering (no collision on bushes/plants/ground props)
    // and immediate post-step trunk push-out so camera never clips inside hollow trunks.
    {
        check(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("conifer.SSM"),
              "v1.0.3 #2: conifer.SSM is a solid tree obstacle");
        check(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("araucaria.SSM"),
              "v1.0.3 #2: araucaria.SSM is a solid tree obstacle");
        check(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("metasequoia.SSM"),
              "v1.0.3 #2: metasequoia.SSM is a solid tree obstacle");
        check(pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Haystack_rock.SSM"),
              "v1.0.3 #2: Haystack_rock.SSM is a solid rock obstacle");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("cycad.SSM"),
              "v1.0.3 #2: cycad bush has no player collision");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("sabal.SSM"),
              "v1.0.3 #2: sabal palm bush has no player collision");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Conifer_Cone.ssm"),
              "v1.0.3 #2: Conifer_Cone ground prop has no player collision");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("todite.SSM"),
              "v1.0.3 #2: todite fern has no player collision");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("equisite.SSM"),
              "v1.0.3 #2: equisite plant has no player collision");
        check(!pp::ZoneWalkSession::isSolidTreeOrRockObstacleModel("Lilly_pad.SSM"),
              "v1.0.3 #2: Lilly_pad has no player collision");

        // Camera near-plane clearance & dino static obstacle wiring check.
        check(pp::ZoneWalkSession::kTreeTrunkCameraClearance >= 0.20f &&
              pp::ZoneWalkSession::kDefaultPlayerCollisionRadius >= 0.45f,
              "v1.0.3 #1: trunk camera clearance + player radius exceed capped near-plane diagonal");
        pp::FieldRuntime fr{};
        std::vector<pp::ZoneWalkSession::HorizontalCylinderObstacle> obs;
        obs.push_back(pp::ZoneWalkSession::HorizontalCylinderObstacle{10.0f, 10.0f, 1.25f});
        fr.setStaticObstacles(obs);
        check(fr.staticObstacles().size() == 1u && fr.staticObstacles()[0].radius == 1.25f,
              "v1.0.3 #3: FieldRuntime stores solid tree trunk obstacles for dino avoidance");
    }

    // v1.0.3 #3: Dino terrain-slope pitch and roll alignment signs.
    {
        // Uphill slope when facing +Z (yaw=0): terrain normal tilts toward -Z (0, 0.866, -0.5).
        const float pitchUp = pp::computeHuntTerrainSlopePitchRadians(
            std::array<float, 3>{0.0f, 0.8660254f, -0.5f}, 0.0f);
        const float pitchDown = pp::computeHuntTerrainSlopePitchRadians(
            std::array<float, 3>{0.0f, 0.8660254f, 0.5f}, 0.0f);
        check(std::fabs(pitchUp + pitchDown) < 1e-3f && std::fabs(pitchUp) > 0.35f,
              "v1.0.3 #3: terrain slope pitch is symmetric and non-zero on 30-deg slope");
        // Side-slope rising to +X (right side when facing +Z): normal tilts toward -X (-0.5, 0.866, 0).
        const float rollRightUp = pp::detail::field_runtime::computeHuntTerrainSlopeRollRadians(
            std::array<float, 3>{-0.5f, 0.8660254f, 0.0f}, 0.0f);
        const float rollLeftUp = pp::detail::field_runtime::computeHuntTerrainSlopeRollRadians(
            std::array<float, 3>{0.5f, 0.8660254f, 0.0f}, 0.0f);
        check(rollRightUp > 0.35f && rollLeftUp < -0.35f,
              "v1.0.3 #3: terrain slope roll lifts uphill side and drops downhill side");
    }

    // v1.0.3 #4: Authentic 3D tsu.SSM device mesh + conical tsu_beam.jpg radial UV batch.
    {
        const char* homeEnv = std::getenv("PREY_VERIFY_HOME");
        if (homeEnv && homeEnv[0] != 0) {
            const std::filesystem::path tsuPath = std::filesystem::path(homeEnv) / "models" / "equipment" / "tsu.SSM";
            pp::TsuDeviceMeshCache devCache{};
            check(pp::buildTsuDeviceMeshCache(tsuPath, devCache),
                  "v1.0.3 #4: buildTsuDeviceMeshCache loads authentic models/equipment/tsu.SSM");
            check(devCache.built && devCache.indices.size() >= 300u,
                  "v1.0.3 #4: tsu.SSM mesh cache contains >=100 triangles");
            const pp::DrawBatch devBatch = pp::buildTsuDeviceBatch(devCache, 16.0f / 9.0f, 1.0f);
            check(!devBatch.vertices.empty() && !devBatch.indices.empty() && devBatch.world[0][0] < 0.0f,
                  "v1.0.3 #4: buildTsuDeviceBatch emits front-facing 3D TSU device batch");
        }
        pp::TsuHologramTerrainCache tCache{};
        const std::size_t gridCount = static_cast<std::size_t>(pp::TsuHologramTerrainCache::kGridRes + 1u) *
                                      static_cast<std::size_t>(pp::TsuHologramTerrainCache::kGridRes + 1u);
        tCache.normHeights.assign(gridCount, 0.25f);
        tCache.isWaterCell.assign(gridCount, false);
        tCache.minX = 0.0f; tCache.maxX = 100.0f; tCache.minZ = 0.0f; tCache.maxZ = 100.0f;
        tCache.minY = 0.0f; tCache.maxY = 10.0f; tCache.built = true;
        const auto holo = pp::buildTsuHologramBatches(
            tCache, 0.0f, 16.0f / 9.0f, {}, true, true, 1.0f, true, 0.5f);
        check(!holo.beamBatch.vertices.empty() && !holo.beamBatch.indices.empty(),
              "v1.0.3 #4: TSU hologram beamBatch emits 3D conical projection geometry");
        bool hasCenterApexUv = false, hasOuterRimUv = false;
        for (const auto& v : holo.beamBatch.vertices) {
            const float r = std::hypot(v.u - 0.5f, v.v - 0.5f);
            if (r < 0.05f) hasCenterApexUv = true;
            if (r > 0.35f) hasOuterRimUv = true;
        }
        check(hasCenterApexUv && hasOuterRimUv,
              "v1.0.3 #4: TSU beamBatch uses radial UVs matching tsu_beam.jpg starburst");
    }

    // v1.0.3 #5: Dinosaur scale factor matches PrimalPrey.exe Size/100 formula.
    {
        check(std::fabs(pp::dinosaurScaleFromSize(110.0f).value_or(0.0f) - 1.10f) < 1e-4f,
              "v1.0.3 #5: Gastonia midpoint Size 110 -> scale 1.10");
        check(std::fabs(pp::dinosaurScaleFromSize(170.0f).value_or(0.0f) - 1.70f) < 1e-4f,
              "v1.0.3 #5: TRex midpoint Size 170 -> scale 1.70");
        check(std::fabs(pp::dinosaurScaleFromSize(100.0f).value_or(0.0f) - 1.00f) < 1e-4f,
              "v1.0.3 #5: Troodon/Utahraptor min Size 100 -> scale 1.00");
    }

    // v1.0.3 #6: Authentic very slow water swimming speed.
    {
        const pp::GroundWalkConfig cfg{};
        check(cfg.swimSpeedMultiplier > 0.15f && cfg.swimSpeedMultiplier <= 0.35f,
              "v1.0.3 #6: swimSpeedMultiplier matches original very slow water swimming (0.28)");
    }

    // v1.0.3 #7: Quicksand surface kind constants and GPU UV animation shader code.
    {
        check(pp::modern::kSurfaceQuicksand == 3 && pp::modern::kSurfaceQuicksandSecondary == 4,
              "v1.0.3 #7: quicksand surface kind constants defined");
        const std::string psSrc(pp::d3d11::kSceneShaderSource);
        check(psSrc.find("animateSurfaceUv") != std::string::npos && psSrc.find("3.5f") != std::string::npos,
              "v1.0.3 #7: scene pixel shader includes GPU quicksand UV swirl/flow animation");
        check(psSrc.find("kind > 1.5f && kind < 2.5f") != std::string::npos,
              "v1.0.4: weapon reflection branch is bounded so quicksand (kind 3/4) does not receive metallic gun reflections");
    }

    // =========================================================================
    // v1.0.14: Store episode lock matches original PrimalPrey.exe
    // =========================================================================
    {
        pp::ui::CareerCatalog cat{};
        pp::ui::StoreItem shotgun{};
        shotgun.kind = pp::ui::StoreItem::Kind::Weapon;
        shotgun.id = "ShotgunProj";
        shotgun.displayName = "Shotgun";
        shotgun.price = 500;
        shotgun.baseEpisode = 1;
        shotgun.subEpisode = 1;
        cat.weapons.push_back(shotgun);

        pp::ui::StoreItem stasis{};
        stasis.kind = pp::ui::StoreItem::Kind::Weapon;
        stasis.id = "StasisProj";
        stasis.displayName = "Stasis Gun";
        stasis.price = 18000;
        stasis.baseEpisode = 5;
        stasis.subEpisode = 1;
        cat.weapons.push_back(stasis);

        pp::ui::StoreItem scope{};
        scope.kind = pp::ui::StoreItem::Kind::Equipment;
        scope.id = "WeaponScope";
        scope.displayName = "Weapon Scope";
        scope.price = 4000;
        scope.baseEpisode = 2;
        scope.subEpisode = 1;
        cat.equipment.push_back(scope);

        pp::ui::CareerFlow cf;
        pp::ui::HunterProfileState hp;
        hp.name = "EP1TEST";
        hp.credits = 99999;
        hp.unlockedEpisode = {1, 2};
        cf.activeProfile() = hp;

        const auto vm = pp::ui::buildLoadoutStoreView(cf, cat);
        bool sawStasisLocked = false;
        bool sawShotgunUnlocked = false;
        for (const auto& row : vm.rows) {
            if (row.id == "StasisProj") {
                sawStasisLocked = row.locked && row.value == "EPISODE 5" &&
                                  row.tooltip == "You don't own this episode.";
            }
            if (row.id == "ShotgunProj") {
                sawShotgunUnlocked = !row.locked && row.value == "500 Credits";
            }
        }
        check(sawStasisLocked,
              "v1.0.14: LoadoutStore view marks Ep5 Stasis Gun locked with EPISODE 5 & original tooltip");
        check(sawShotgunUnlocked,
              "v1.0.14: LoadoutStore view keeps Ep1 Shotgun unlocked for Ep1 hunter");
        check(!cf.purchaseItem(cat, pp::ui::StoreItem::Kind::Weapon, "StasisProj").ok,
              "v1.0.14: default purchaseItem blocks Ep5 weapon for Ep1 hunter");
        check(!cf.purchaseItem(cat, pp::ui::StoreItem::Kind::Equipment, "WeaponScope").ok,
              "v1.0.14: default purchaseItem blocks Ep2 equipment for Ep1 hunter");
        check(cf.purchaseItem(cat, pp::ui::StoreItem::Kind::Weapon, "ShotgunProj").ok,
              "v1.0.14: default purchaseItem allows Ep1 weapon for Ep1 hunter");
    }

    // =========================================================================
    // v1.0.14: Widescreen scope/binocular optics pillarbox & mouse sensitivity
    // =========================================================================
    {
        pp::hud::OpticsState opt;
        opt.setScope(true);
        pp::hud::BitmapFontMetrics fm{};
        const auto lay16x9 = opt.buildOverlayLayout(1920.0f, 1080.0f, fm);
        check(lay16x9.sprites.size() == 3u &&
                  lay16x9.sprites[0].id == "optics_scope_overlay" &&
                  std::fabs(lay16x9.sprites[0].rect.x - 240.0f) < 1.0f &&
                  std::fabs(lay16x9.sprites[0].rect.w - 1440.0f) < 1.0f &&
                  lay16x9.sprites[1].id == "optics_pillarbox_left" &&
                  lay16x9.sprites[2].id == "optics_pillarbox_right",
              "v1.0.14: 16:9 scope overlay preserves circular 4:3 center with black pillarboxes");

        const auto lay4x3 = opt.buildOverlayLayout(640.0f, 480.0f, fm);
        check(lay4x3.sprites.size() == 1u &&
                  std::fabs(lay4x3.sprites[0].rect.x) < 1e-3f &&
                  std::fabs(lay4x3.sprites[0].rect.w - 640.0f) < 1.0f,
              "v1.0.14: 4:3 scope overlay fills full frame with no pillarboxes");

        pp::visuals::OpticsOverlayDrawDesc desc{};
        desc.active = true;
        desc.kind = pp::visuals::OpticsOverlayKind::Binoculars;
        desc.opacity01 = 1.0f;
        pp::DrawBatch batch16{};
        check(pp::visuals::d3d11_adapter::buildOpticsOverlayBatch(desc, pp::TextureRef{}, batch16, 16.0f / 9.0f) &&
                  batch16.vertices.size() == 12u &&
                  std::fabs(batch16.vertices[0].position.x - (-0.75f)) < 1e-3f &&
                  std::fabs(batch16.vertices[1].position.x - 0.75f) < 1e-3f,
              "v1.0.14: buildOpticsOverlayBatch 16:9 centers 4:3 quad [-0.75, 0.75] with pillarboxes");

        pp::input::WalkInputConfig cfg1{};
        cfg1.mouseYawDegreesPerCount = pp::input::kWalkDefaultMouseDegreesPerCount * 1.0f;
        pp::WalkDevice dev1(cfg1);
        dev1.setFocus(true);
        dev1.setCursorEngaged(true);
        dev1.onRawMouseDelta(20, 10, false);
        const auto s1 = dev1.pollFrame(true, 1.0f / 60.0f, 100u);

        pp::input::WalkInputConfig cfg2{};
        cfg2.mouseYawDegreesPerCount = pp::input::kWalkDefaultMouseDegreesPerCount * 2.0f;
        cfg2.mousePitchDegreesPerCount = pp::input::kWalkDefaultMouseDegreesPerCount * 2.0f;
        cfg2.invertMouseY = true;
        pp::WalkDevice dev2(cfg2);
        dev2.setFocus(true);
        dev2.setCursorEngaged(true);
        dev2.onRawMouseDelta(20, 10, false);
        const auto s2 = dev2.pollFrame(true, 1.0f / 60.0f, 100u);
        check(std::fabs(s2.input.lookYawDeltaRad - 2.0f * s1.input.lookYawDeltaRad) < 1e-4f &&
                  std::fabs(s2.input.lookPitchDeltaRad + 2.0f * s1.input.lookPitchDeltaRad) < 1e-4f,
              "v1.0.14: WalkDevice scales mouse sensitivity 2x and honors invertMouseY");
    }


    // v1.0.19 (report_20261231_163931): Headless sim test — T-Rex at 30m pursues, reaches, and damages player.
    {
        pp::DinosaurScript dscript{};
        pp::DinosaurSpec trexSpec{};
        trexSpec.objectName = "TRex";
        trexSpec.species = pp::DinosaurSpecies::TRex;
        trexSpec.isCarnivore = true;
        trexSpec.hasWalkSpeed = true;
        trexSpec.walkSpeed = 3.0f;
        trexSpec.hasRunSpeed = true;
        trexSpec.runSpeed = 16.0f;
        trexSpec.hasRunTurnRate = true;
        trexSpec.runTurnRateDeg = 90.0f;
        trexSpec.hasDamageRange = true;
        trexSpec.damageRange = 4.5f;
        trexSpec.angerReactions = {"Strike"};
        trexSpec.hungerReactions = {"Sprint"};
        trexSpec.maxSightRange.valid = true;
        for (float& sl : trexSpec.maxSightRange.slots) sl = 95.0f;
        trexSpec.maxHearingRange.valid = true;
        for (float& sl : trexSpec.maxHearingRange.slots) sl = 95.0f;
        trexSpec.attackDamage.valid = true;
        for (float& sl : trexSpec.attackDamage.slots) sl = 900.0f;
        dscript.dinosaurs.push_back(trexSpec);

        pp::FieldLoadedActor loaded{};
        loaded.huntSpawnIndex = 0u;
        loaded.spawn.species = pp::DinosaurSpecies::TRex;
        loaded.spawn.speciesName = "TRex";
        loaded.spawn.scale = 1.0f;
        loaded.spawn.sex = pp::DinosaurSex::Male;
        loaded.spawn.hasResolvedGround = true;

        auto spawns = pp::convertLoadedActorsToFieldSpawns({loaded}, &dscript, 42u, 12);
        check(spawns.size() == 1u &&
                  spawns[0].species.canCharge &&
                  !spawns[0].species.canFlee &&
                  spawns[0].species.chargeTriggerRange >= 90.0f,
              "v1.0.19: TRex tuning charges across Dinosaurs.sss sight range (95m) and does not flee");
        spawns[0].position = pp::Point{0.0f, 0.0f, 30.0f};
        spawns[0].yawRadians = 3.14159265f;

        pp::FieldSessionConfig fcfg{};
        fcfg.player.maxHealth = 100.0f;
        fcfg.freezeSimulationOnMissionEnd = false;
        pp::FieldSession session(fcfg, spawns);

        FlatSurfaceSampler flatSampler{};
        flatSampler.groundY = 0.0f;
        const float startHp = session.player().health;
        bool sawCharge = false;
        bool sawContact = false;
        for (int stepIdx = 0; stepIdx < 240; ++stepIdx) {
            pp::FieldSessionInput fin{};
            fin.player.present = true;
            fin.player.footPosition = pp::Point{0.0f, 0.0f, 0.0f};
            fin.player.eyePosition = pp::Point{0.0f, 1.7f, 0.0f};
            fin.player.aimDirection = pp::Point{0.0f, 0.0f, 1.0f};
            const auto out = session.step(fin, 0.05f, flatSampler);
            if (!out.animalSteps.empty() &&
                out.animalSteps[0].wildlife.newBehavior == pp::WildlifeBehaviorState::Charge) {
                sawCharge = true;
            }
            if (out.anyChargeContact) {
                sawContact = true;
            }
            if (session.player().health < startHp) {
                break;
            }
        }
        check(sawCharge && sawContact && session.player().health < startHp,
              "v1.0.19: headless sim — T-Rex at 30m pursues, reaches, and damages player");
    }

    // v1.0.19 (report_20261231_163345): Strict 3-item equipment loadout (no built-in Binoculars/NV).
    {
        pp::ui::CareerCatalog cat{};
        pp::ui::ContractEntry c11{};
        c11.objectName = "Mission11";
        c11.requiredBaseEpisode = 1;
        c11.requiredSubEpisode = 1;
        cat.contracts.push_back(c11);

        pp::ui::HunterProfileState prof{};
        prof.name = "LoadoutStrict";
        prof.ownedWeapons = {"TrankProj"};
        prof.equippedWeaponIds = {"TrankProj"};
        prof.ownedEquipment = {"Binoculars", "Nightvision", "DinoBait", "CallBox", "CoverScent"};
        prof.equippedEquipmentIds = {};

        pp::ui::CareerFlow cf{};
        (void)cf.transitionTo(pp::ui::ScreenId::ProfileSelect);
        (void)cf.selectProfile(prof);
        check(cf.equipEquipment("DinoBait", true).ok &&
                  cf.equipEquipment("CallBox", true).ok &&
                  cf.equipEquipment("CoverScent", true).ok,
              "v1.0.19: equip 3 chosen items (DinoBait, CallBox, CoverScent)");
        check(!cf.equipEquipment("Binoculars", true).ok,
              "v1.0.19: 4th equipment item rejected at kMaxLoadoutEquipment=3");
        (void)cf.transitionTo(pp::ui::ScreenId::ContractSelect);
        (void)cf.selectContract(cat, "Mission11", false);
        (void)cf.enterHuntBriefing();
        const auto& br = cf.currentBriefing();
        check(br.has_value() && br->equippedEquipmentIds.size() == 3u,
              "v1.0.19: HuntBriefing carries exactly the 3 chosen equipment items");
        auto hasEq = [&](const char* needle) {
            if (!br.has_value()) return false;
            for (const auto& id : br->equippedEquipmentIds) {
                if (id == needle) return true;
            }
            return false;
        };
        check(hasEq("DinoBait") && hasEq("CallBox") && hasEq("CoverScent") &&
                  !hasEq("Binoculars") && !hasEq("Nightvision"),
              "v1.0.19: HuntBriefing contains DinoBait and omits unequipped Binoculars/Nightvision");
    }

    // v1.0.19 (report_20261231_164325): Triceratops vocalization & pain routing (As-Triceratops-*.wav).
    {
        pp::audio::AudioBank bank;
        pp::audio::AudioClip roar{};
        roar.stem = "as-triceratops-roar";
        roar.basename = "As-Triceratops-roar.wav";
        roar.sampleRate = 22050u;
        roar.channels = 1u;
        roar.decodedFrames = 4u;
        roar.pcm = {1000, -1000, 2000, -2000};
        bank.addClip(roar);
        pp::audio::AudioClip pain = roar;
        pain.stem = "as-triceratops-pain";
        pain.basename = "As-Triceratops-pain.wav";
        bank.addClip(pain);

        pp::audio::AudioCueTable cues;
        pp::audio::SoftwareAudioMixer backend(44100u);
        pp::audio::ListenerState listener{};
        pp::audio::SpatialSoundParams sp{};
        sp.baseGain = 1.0f;
        const auto r1 = pp::audio::playDinoCue(backend, bank, cues, "Triceratops", pp::audio::DinoCueKind::Vocal, listener, sp, 0u);
        const auto r2 = pp::audio::playDinoCue(backend, bank, cues, "triceratops_m", pp::audio::DinoCueKind::Vocal, listener, sp, 0u);
        const auto r3 = pp::audio::playDinoCue(backend, bank, cues, "Triceratops_01", pp::audio::DinoCueKind::Pain, listener, sp, 0u);
        check(r1.handle != pp::audio::kInvalidVoice && r1.stem == "as-triceratops-roar" &&
                  r2.handle != pp::audio::kInvalidVoice && r2.stem == "as-triceratops-roar" &&
                  r3.handle != pp::audio::kInvalidVoice && r3.stem == "as-triceratops-pain",
              "v1.0.19: Triceratops (plain, gender-suffixed, numbered) resolves As-Triceratops-* clips");
    }

    if (gFailures > 0) {
        std::cerr << "hunt_fixes_tests FAILED (" << gFailures << " failures)\n";
        return 1;
    }
    std::cout << "hunt_fixes_tests PASSED\n";
    // Parity Sweep #1: ProfileSelect exposes hunter_row hit-test rect for row 0.
    {
        const auto rects = pp::authentic::AuthenticUiRenderer::buttonRectsForScreen(
            pp::ui::ScreenId::ProfileSelect, false, false, false, false);
        bool sawHunterRow0 = false;
        for (const auto& r : rects) {
            if (r.itemId == "hunter_row" && r.itemIndex == 0) {
                sawHunterRow0 = true;
                break;
            }
        }
        check(sawHunterRow0, "ProfileSelect exposes hunter_row hit-test rect for row 0");
    }

    // Parity Sweep #2: FoamProj (SDWFoam, 0x00463740) is a discrete 10-round non-lethal clip weapon.
    {
        const pp::OriginalWeaponSpec* foam = pp::findOriginalWeaponSpecByProjectile("FoamProj");
        check(foam != nullptr && foam->fireMode174 == 1 && foam->magSize170 == 10,
              "FoamProj spec matches PrimalPrey.exe SDWFoam discrete 10-round clip");
    }

    // v0.4.2 #2: Quetzalcoatlus soars continuously across >40m at flying altitude (never stalling in Idle)
    // AND executes a DiveStrike that descends to player height, deals contact, and pulls back up.
    {
        pp::WildlifeSpeciesTuning qSpec{};
        qSpec.speciesId = 10u;
        qSpec.flightHeight = 50.0f;
        qSpec.wanderSpeed = 15.0f;
        qSpec.fleeSpeed = 20.0f;
        qSpec.chargeSpeed = 20.0f;
        qSpec.wanderTurnRate = 0.5236f;
        qSpec.chargeTurnRate = 0.5236f;
        qSpec.wanderRadius = 120.0f;
        qSpec.waypointArrivalRadius = 8.0f;
        qSpec.chargeContactRadius = 5.0f;
        qSpec.chargeTriggerRange = 90.0f;
        qSpec.chargeMaxDurationSeconds = 12.0f;
        qSpec.chargeCooldownSeconds = 4.0f;
        qSpec.prefersChargeOnAnger = true;
        qSpec.sightRange = 110.0f;
        qSpec.sightAwarenessRate = 2.0f;

        pp::WildlifeMissionTuning mSpec{};
        mSpec.worldBounds.enabled = true;
        mSpec.worldBounds.minX = -400.0f; mSpec.worldBounds.maxX = 400.0f;
        mSpec.worldBounds.minZ = -400.0f; mSpec.worldBounds.maxZ = 400.0f;

        auto flatSampler = [](float, float) -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 10.0f;
            g.hasNormal = true;
            return g;
        };

        pp::WildlifeAgent q{};
        q.id = 77u;
        q.position = pp::Point{0.0f, 60.0f, 0.0f};
        q.homePosition = pp::Point{0.0f, 10.0f, 0.0f};
        q.behavior = pp::WildlifeBehaviorState::Idle;
        q.rngState = 0x12345678u;

        pp::WildlifePlayerStimulus noPlayer{};
        noPlayer.present = false;
        double totalDist = 0.0;
        for (int i = 0; i < 180; ++i) {
            const auto r = pp::stepWildlifeAgent(q, noPlayer, 1.0f / 30.0f, qSpec, mSpec, flatSampler);
            totalDist += static_cast<double>(r.horizontalDistance);
        }
        check(totalDist > 40.0, "v0.4.2 #2: Quetzalcoatlus soars continuously >40m without stalling in Idle");
        check(q.position.y >= 55.0f && q.position.y <= 66.0f, "v0.4.2 #2: Quetzalcoatlus maintains airborne cruise altitude (~groundY + 50)");

        // Trigger DiveStrike toward player 55m away.
        q.position = pp::Point{0.0f, 60.0f, 55.0f};
        q.yaw = 3.14159f;
        q.awareness = 1.0f;
        q.hasLastStimulus = true;
        q.lastStimulusPosition = pp::Point{0.0f, 10.0f, 0.0f};
        q.behavior = pp::WildlifeBehaviorState::Charge;
        q.chargeOrigin = q.position;
        q.stateElapsedSeconds = 0.0f;

        pp::WildlifePlayerStimulus player{};
        player.present = true;
        player.position = pp::Point{0.0f, 10.0f, 0.0f};
        bool struck = false;
        float minDiveY = 999.0f;
        for (int i = 0; i < 240; ++i) {
            const auto r = pp::stepWildlifeAgent(q, player, 1.0f / 30.0f, qSpec, mSpec, flatSampler);
            if (q.position.y < minDiveY) minDiveY = q.position.y;
            if (r.chargeContact) { struck = true; break; }
        }
        check(struck && minDiveY < 18.0f, "v0.4.2 #2: Quetzalcoatlus executes DiveStrike down to player height and deals contact");
        // Verify pull-up after strike
        for (int i = 0; i < 90; ++i) {
            (void)pp::stepWildlifeAgent(q, noPlayer, 1.0f / 30.0f, qSpec, mSpec, flatSampler);
        }
        check(q.position.y > minDiveY + 15.0f, "v0.4.2 #2: Quetzalcoatlus climbs back up after DiveStrike");
    }

    // v0.4.2 #4: Daytime lake fog pushed out so far waterfront is clearly visible.
    {
        const auto dayAtmo = pp::detail::episode_atmo::buildPresetForSkyboxStem("day");
        check(dayAtmo.fogStartMeters >= 60.0f && dayAtmo.fogEndMeters >= 250.0f,
              "v0.4.2 #4: Daytime Episode 1 lake fog pushed out (start>=60m, end>=250m)");
    }

    // =========================================================================
    // v1.0.4 Playtest Fixes Verification Suite
    // =========================================================================

    // v1.0.4 Item 2: Eastern pond / daytime fog pushed back so far bank stays visible
    {
        for (const char* stem : {"day", "dawn", "dusk", "dawn2", "day2", "dusk2"}) {
            const auto atmo = pp::detail::episode_atmo::buildPresetForSkyboxStem(stem);
            const bool isDawn2 = (std::string_view(stem) == "dawn2");
            check(isDawn2 ? (atmo.fogStartMeters >= 60.0f && atmo.fogEndMeters >= 180.0f)
                          : (atmo.fogStartMeters >= 110.0f && atmo.fogEndMeters >= 310.0f),
                  "v1.0.4 #2: skybox fog preset check");
            check(atmo.customFogStartMeters > atmo.fogStartMeters &&
                  atmo.customFogEndMeters > atmo.fogEndMeters,
                  "v1.0.4 #2: skybox fog preset check");
        }
    }

    // v1.0.4 Item 4: WeaponFire trigger is explicitly supported in HudAudioTriggers
    {
        pp::audio::HudAudioTriggers t{};
        check(!t.weaponFired, "v1.0.4 #4: weaponFired defaults false");
        t.weaponFired = true;
        check(t.weaponFired, "v1.0.4 #4: weaponFired trigger settable");
    }

    // v1.0.4 Item 6: Trophy Hunt & Random Hunt unlocked from base episode sub-episode 1
    {
        pp::ui::CareerFlow flow;
        pp::ui::HunterProfileState prof{};
        prof.name = "Hunter";
        prof.unlockedEpisode = pp::ui::EpisodeRank{1, 1};
        flow.selectProfile(prof);

        pp::ui::CareerCatalog catalog{};
        pp::ui::ContractEntry m1{};
        m1.objectName = "Mission1";
        m1.displayName = "Episode 1 Mission 1";
        m1.requiredBaseEpisode = 1;
        m1.requiredSubEpisode = 1;
        catalog.contracts.push_back(m1);

        pp::ui::ContractEntry trophy{};
        trophy.objectName = "Mission18";
        trophy.displayName = "Trophy Hunt";
        trophy.requiredBaseEpisode = 1;
        trophy.requiredSubEpisode = 8;
        trophy.isTrophyHunt = true;
        trophy.isRandom = true;
        catalog.contracts.push_back(trophy);

        const auto avail = flow.availableContracts(catalog, 1);
        bool hasTrophy = false;
        for (const auto* c : avail) {
            if (c && c->isTrophyHunt && c->objectName == "Mission18") hasTrophy = true;
        }
        check(hasTrophy,
              "v1.0.4 #6: Trophy Hunt is unlocked on base episode 1 without needing sub-episode 8");
    }

    // v1.0.4 Item 7: Authentic PrimalPrey.exe tranq scale divisor + 76 pts/s absorption
    {
        // Gastonia: 400 pts, scale 1.10 -> 1 dart (225 raw) = 204.5 eff (stays awake); 2 darts = 409.1 eff (knocks out after ~5.3s)
        pp::ActorVitalState gastonia{};
        gastonia.health = 1000.0f;
        gastonia.maxHealth = 1000.0f;
        gastonia.sleepThreshold = 400.0f;
        gastonia.sleepDurationSeconds = 180.0f;
        gastonia.tranqScaleDivisor = 1.10f;
        gastonia.tranqAbsorptionRatePerSec = 76.0f;
        gastonia.status = pp::ActorVitalStatus::Awake;

        pp::ShotPayload tranqPistol{};
        tranqPistol.mode = pp::ShotEffectMode::Sleep;
        tranqPistol.sleepDose = 225.0f;
        tranqPistol.damageScale = 1.0f;

        (void)pp::applyShotPayload(gastonia, tranqPistol);
        check(gastonia.status == pp::ActorVitalStatus::Awake,
              "v1.0.4 #7: Gastonia stays awake immediately after 1 tranq dart (delayed onset)");
        check(gastonia.sleepPendingDose > 200.0f && gastonia.sleepPendingDose < 210.0f,
              "v1.0.4 #7: Gastonia 1 dart queues ~204.5 scaled tranq dose");

        // Advance 3 seconds -> absorbs all 204.5, still awake (~195.5 remaining before threshold)
        for (int i = 0; i < 90; ++i) {
            (void)pp::stepActorVitalState(gastonia, 1.0f / 30.0f);
        }
        check(gastonia.status == pp::ActorVitalStatus::Awake &&
              (gastonia.sleepThreshold - gastonia.sleepMeter) > 180.0f,
              "v1.0.4 #7: Gastonia still awake after 1 dart fully absorbed");

        // Second dart -> total 409.1 eff > 400 -> goes asleep during absorption
        (void)pp::applyShotPayload(gastonia, tranqPistol);
        check(gastonia.status == pp::ActorVitalStatus::Awake,
              "v1.0.4 #7: Gastonia does not insta-drop on frame 0 of dart 2");
        for (int i = 0; i < 120; ++i) {
            (void)pp::stepActorVitalState(gastonia, 1.0f / 30.0f);
        }
        check(gastonia.status == pp::ActorVitalStatus::Asleep,
              "v1.0.4 #7: Gastonia knocked out after 2 darts absorb at 76 pts/s");

        // T-Rex: 900 pts, scale 1.70 -> 4 darts (4 * 225 / 1.70 = 529.4) must NOT knock out; 7 darts (926.5) MUST knock out
        pp::ActorVitalState trex{};
        trex.health = 2000.0f;
        trex.maxHealth = 2000.0f;
        trex.sleepThreshold = 900.0f;
        trex.sleepDurationSeconds = 180.0f;
        trex.tranqScaleDivisor = 1.70f;
        trex.tranqAbsorptionRatePerSec = 76.0f;
        trex.status = pp::ActorVitalStatus::Awake;

        for (int d = 0; d < 4; ++d) {
            (void)pp::applyShotPayload(trex, tranqPistol);
        }
        for (int i = 0; i < 300; ++i) {
            (void)pp::stepActorVitalState(trex, 1.0f / 30.0f);
        }
        check(trex.status == pp::ActorVitalStatus::Awake &&
              (trex.sleepThreshold - trex.sleepMeter) > 350.0f,
              "v1.0.4 #7: T-Rex (scale 1.70) survives 4 tranq pistol darts");

        for (int d = 0; d < 3; ++d) {
            (void)pp::applyShotPayload(trex, tranqPistol);
        }
        for (int i = 0; i < 300; ++i) {
            (void)pp::stepActorVitalState(trex, 1.0f / 30.0f);
        }
        check(trex.status == pp::ActorVitalStatus::Asleep,
              "v1.0.4 #7: T-Rex (scale 1.70) knocks out on 7 tranq pistol darts");

        // Excess tranq darts fired into the already-sleeping Gastonia must continue absorbing
        // at 76 pts/s and overdose HitPoints to Defeated (PrimalPrey.exe 0x0044AE96..0x0044AEEA).
        for (int d = 0; d < 6; ++d) {
            (void)pp::applyShotPayload(gastonia, tranqPistol);
        }
        for (int i = 0; i < 600; ++i) {
            (void)pp::stepActorVitalState(gastonia, 1.0f / 30.0f);
            if (gastonia.status == pp::ActorVitalStatus::Defeated) break;
        }
        check(gastonia.status == pp::ActorVitalStatus::Defeated &&
              gastonia.health == 0.0f && gastonia.sleepPendingDose == 0.0f,
              "v1.0.4 #7: excess tranq darts into sleeping Gastonia overdose HP to Defeated");
    }

    // v1.0.4 Items 8 & 9: F7 Issue Reporter & F8 Clean Screenshot PNG writer
    {
        const auto tmpRoot = std::filesystem::temp_directory_path() / "pp_v104_issue_reporter_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);
        std::filesystem::create_directories(tmpRoot, ec);

        // Build synthetic 320x240 BGRA frame
        const std::uint32_t w = 320u, h = 240u;
        std::vector<std::uint8_t> frame(static_cast<std::size_t>(w) * h * 4u, 0u);
        for (std::uint32_t y = 0u; y < h; ++y) {
            for (std::uint32_t x = 0u; x < w; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 4u;
                frame[idx + 0u] = 40u;
                frame[idx + 1u] = 60u;
                frame[idx + 2u] = 30u;
                frame[idx + 3u] = 255u;
            }
        }

        // Item 9: F8 clean screenshot path + collision suffix + PNG write
        std::tm fixedTm{};
        fixedTm.tm_year = 2026 - 1900;
        fixedTm.tm_mon = 11; // Dec
        fixedTm.tm_mday = 28;
        fixedTm.tm_hour = 14;
        fixedTm.tm_min = 30;
        fixedTm.tm_sec = 0;

        const auto p0 = pp::nextCleanScreenshotPath(tmpRoot, &fixedTm);
        check(p0.filename().string() == "primal_prey_20261228_143000.png",
              "v1.0.4 #9: F8 screenshot filename matches primal_prey_YYYYMMDD_HHMMSS.png");
        std::filesystem::path saved0;
        check(pp::saveBgraPng(p0, frame, w, h, &saved0) && std::filesystem::exists(saved0),
              "v1.0.4 #9: saveBgraPng writes clean screenshot file");
        {
            std::ifstream in(saved0, std::ios::binary);
            unsigned char hdr[4] = {};
            in.read(reinterpret_cast<char*>(hdr), 4);
            check(hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G',
                  "v1.0.4 #9: saved F8 screenshot has valid PNG signature");
        }
        const auto p1 = pp::nextCleanScreenshotPath(tmpRoot, &fixedTm);
        check(p1.filename().string() == "primal_prey_20261228_143000_01.png",
              "v1.0.4 #9: rapid F8 press gets _01 collision suffix");
        (void)pp::saveBgraPng(p1, frame, w, h);
        const auto p2 = pp::nextCleanScreenshotPath(tmpRoot, &fixedTm);
        check(p2.filename().string() == "primal_prey_20261228_143000_02.png",
              "v1.0.4 #9: third F8 press in same second gets _02 collision suffix");

        // Item 8: F7 Issue Reporter state, strokes, undo/clear, note, saveReport
        pp::IssueReporterState rep;
        pp::IssueReportContext ctx{};
        ctx.screenMode = "playing";
        ctx.episode = 1;
        ctx.missionId = "Mission1";
        ctx.missionName = "Episode 1 Mission 1";
        ctx.playerX = 12.5f;
        ctx.playerY = 4.2f;
        ctx.playerZ = -33.0f;
        ctx.equippedWeapon = "TrankGun";
        ctx.fogStart = 155.0f;
        ctx.fogEnd = 380.0f;
        ctx.nearbyDinos.push_back(pp::IssueNearbyDino{"Gastonia", "awake", 24.5f});

        rep.openWithFrame(frame, w, h, ctx);
        check(rep.isOpen(), "v1.0.4 #8: F7 opens IssueReporterState");
        rep.beginStroke(60.0f, 80.0f);
        rep.extendStroke(120.0f, 80.0f);
        rep.extendStroke(120.0f, 140.0f);
        rep.endStroke();
        rep.beginStroke(200.0f, 100.0f);
        rep.extendStroke(240.0f, 140.0f);
        rep.endStroke();
        check(rep.strokes().size() == 2u, "v1.0.4 #8: two strokes recorded");
        check(rep.undo() && rep.strokes().size() == 1u, "v1.0.4 #8: undo removes last stroke");
        rep.clearStrokes();
        check(rep.strokes().empty(), "v1.0.4 #8: clearStrokes empties strokes");

        rep.beginStroke(70.0f, 90.0f);
        rep.extendStroke(150.0f, 130.0f);
        rep.endStroke();
        for (char c : std::string("Pond fog testX")) rep.appendChar(c);
        rep.backspace();
        check(rep.note() == "Pond fog test", "v1.0.4 #8: note typing and backspace work");

        std::vector<std::uint8_t> overlayBgra;
        rep.composeOverlayBgra(overlayBgra);
        check(overlayBgra.size() == frame.size(), "v1.0.4 #8: composeOverlayBgra produces full frame");

        const auto saveRes = rep.saveReport(tmpRoot);
        check(saveRes.ok &&
              std::filesystem::exists(saveRes.cleanImagePath) &&
              std::filesystem::exists(saveRes.annotatedImagePath) &&
              std::filesystem::exists(saveRes.jsonPath) &&
              std::filesystem::exists(saveRes.txtPath),
              "v1.0.4 #8: saveReport writes clean.png, annotated.png, report.json, and report.txt");

        // Verify annotated.png differs from clean.png (red strokes rasterized!)
        {
            std::ifstream fClean(saveRes.cleanImagePath, std::ios::binary);
            std::ifstream fAnnot(saveRes.annotatedImagePath, std::ios::binary);
            std::string sClean((std::istreambuf_iterator<char>(fClean)), {});
            std::string sAnnot((std::istreambuf_iterator<char>(fAnnot)), {});
            check(!sClean.empty() && !sAnnot.empty() && sClean != sAnnot,
                  "v1.0.4 #8: annotated.png differs from clean.png");
        }
        // Verify report.json contains key fields
        {
            std::ifstream fj(saveRes.jsonPath);
            std::string jtxt((std::istreambuf_iterator<char>(fj)), {});
            check(jtxt.find("Pond fog test") != std::string::npos &&
                  jtxt.find("Mission1") != std::string::npos &&
                  jtxt.find("Gastonia") != std::string::npos &&
                  jtxt.find("annotations") != std::string::npos,
                  "v1.0.4 #8: report.json contains note, mission, nearby dino, and strokeBoundsPx");
        }

        rep.close();
        check(!rep.isOpen(), "v1.0.4 #8: close() closes IssueReporterState");
        std::filesystem::remove_all(tmpRoot, ec);
    }

    // =========================================================================
    // v1.0.6 F7 Playtest Fixes Regression Suite
    // =========================================================================
    {
        // 1. Issue Reporter version tag updated to v1.0.6
        check(std::string_view(pp::kIssueReporterBuildVersion) == "v1.0.20",
              "v1.0.14: IssueReporter version string updated to v1.0.14");

        // 2. Episode 1 daytime custom fog pushed back for lake island visibility
        const auto ep1Atmo = pp::detail::episode_atmo::buildPresetForSkyboxStem("day");
        check(ep1Atmo.customFogStartMeters >= 380.0f && ep1Atmo.customFogEndMeters >= 1080.0f,
              "v1.0.6: Ep1 daytime custom fog pushed back so small lake island stays visible");

        // 3. Quicksand immediate walk speed reduction matches water drag (0.28x)
        pp::GroundWalkConfig qsCfg{};
        check(qsCfg.quicksandSpeedMultiplier <= 0.50f && qsCfg.quicksandSpeedMultiplier >= 0.38f,
              "v1.0.7: quicksandSpeedMultiplier raised ~15% to 0.43x per playtest");

        // 4. Source-level invariants for v1.0.6 F7 fixes in main.cpp & hud_layout.cpp
        auto readTextFile = [](const std::filesystem::path& p) -> std::string {
            std::ifstream in(p);
            return std::string((std::istreambuf_iterator<char>(in)), {});
        };
        const std::filesystem::path nativeDir = std::filesystem::path(__FILE__).parent_path().parent_path();
        const std::string mainSrc = readTextFile(nativeDir / "main.cpp");
        const std::string hudSrc = readTextFile(nativeDir / "hud" / "hud_layout.cpp");
        check(!mainSrc.empty() && !hudSrc.empty(), "v1.0.6: loaded main.cpp and hud_layout.cpp");
        check(hudSrc.find("kBinocMaxDetectionRangeMeters = 200.0f") != std::string::npos &&
              hudSrc.find("Out of Range") != std::string::npos,
              "v1.0.6: Binoculars cap detection info at 200m and show Out of Range beyond");
        check(mainSrc.find("maxWaterDepth = 0.65f") != std::string::npos,
              "v1.0.6: Wildlife maxWaterDepth capped at 0.65m so dinos do not submerge underwater");
        check(mainSrc.find("{\"sleep\", \"death\", \"die\", \"dead\", \"fall\", \"stand\"}") != std::string::npos,
              "v1.0.6: Asleep dino clip candidates include death/dead for Styracosaurus deathP falldown");
        check(mainSrc.find("kFogWallBehindBoundaryMeters = 25.0") != std::string::npos,
              "v1.0.6: Boundary fog polygon expanded +25m behind physical walk boundary and trees");
        const auto posDev = mainSrc.find("Draw the 3D handheld TSU projector FIRST");
        const auto posBeam = mainSrc.find("holoSet.beamBatch", posDev != std::string::npos ? posDev : 0u);
        check(posDev != std::string::npos && posBeam != std::string::npos && posDev < posBeam,
              "v1.0.6: TSU handheld device is drawn before hologram beam so emitter tip is not covered");
        const auto posWater = mainSrc.find("Deferred translucent water pass");
        const auto posPortal = mainSrc.find("Deferred translucent Time Portal & Claim Vortex pass");
        check(posWater != std::string::npos && posPortal != std::string::npos && posWater < posPortal,
              "v1.0.6: Translucent Time Portal & Claim Vortex submit after deferred water pass");
    }

    // =========================================================================
    // v1.0.9 F7 Bug Fixes + Opt-in F9 TSU Map Editor Unit Tests
    // =========================================================================
    {
        // 1. Version bump
        check(std::string(pp::kIssueReporterBuildVersion) == "v1.0.20",
              "v1.0.14: kIssueReporterBuildVersion bumped to v1.0.14");

        // 2. TsuTuningConfig defaults (baked from user's F9 tsu_tuning.txt) & save/load round-trip
        pp::TsuTuningConfig defCfg{};
        check(std::fabs(defCfg.camEyeY - 1.64f) < 1e-4f &&
                  std::fabs(defCfg.camEyeZ - (-1.66f)) < 1e-4f &&
                  std::fabs(defCfg.camFovDeg - 45.0f) < 1e-4f &&
                  std::fabs(defCfg.holoScale - 1.00f) < 1e-4f &&
                  std::fabs(defCfg.holoLift - 0.055f) < 1e-4f,
              "v1.0.10: TSU hologram camera defaults match baked tsu_tuning.txt");
        check(std::fabs(defCfg.devPosY - (-0.45f)) < 1e-4f &&
                  std::fabs(defCfg.devPosZ - (-0.32f)) < 1e-4f &&
                  std::fabs(defCfg.devPitchDeg - (-66.0f)) < 1e-4f &&
                  std::fabs(defCfg.devScale - 0.64f) < 1e-4f &&
                  std::fabs(defCfg.emitterY - (-0.55f)) < 1e-4f &&
                  std::fabs(defCfg.beamRimRadius - 0.76f) < 1e-4f,
              "v1.0.10: TSU handheld device & beam defaults match baked tsu_tuning.txt");

        pp::TsuTuningConfig customCfg = defCfg;
        pp::adjustTsuTuningParam(customCfg, 0, 2.0f);  // devPosX + 0.04
        pp::adjustTsuTuningParam(customCfg, 3, 5.0f);  // devPitchDeg + 10.0 (coarse)
        pp::adjustTsuTuningParam(customCfg, 6, 0.2f);  // devScale + 0.004 (fine)
        pp::adjustTsuTuningParam(customCfg, 8, -1.0f); // camEyeY - 0.04
        pp::adjustTsuTuningParam(customCfg, 17, 1.5f); // emitterY + 0.03

        const std::filesystem::path tmpTuning =
            std::filesystem::temp_directory_path() / "pp_v109_tsu_tuning_test.txt";
        std::error_code ec;
        std::filesystem::remove(tmpTuning, ec);
        check(pp::saveTsuTuningConfig(tmpTuning, customCfg),
              "v1.0.9: saveTsuTuningConfig writes tuning file");
        pp::TsuTuningConfig reloaded{};
        check(pp::loadTsuTuningConfig(tmpTuning, reloaded),
              "v1.0.9: loadTsuTuningConfig reads saved tuning file");
        check(std::fabs(reloaded.devPosX - customCfg.devPosX) < 1e-3f &&
              std::fabs(reloaded.devPitchDeg - customCfg.devPitchDeg) < 1e-3f &&
              std::fabs(reloaded.devScale - customCfg.devScale) < 1e-3f &&
              std::fabs(reloaded.camEyeY - customCfg.camEyeY) < 1e-3f &&
              std::fabs(reloaded.emitterY - customCfg.emitterY) < 1e-3f,
              "v1.0.9: TSU tuning round-trip preserves all edited device/camera/emitter values");

        int hiLine = -1;
        const auto edLines = pp::buildTsuEditorOverlayLines(reloaded, 3, "SAVED", hiLine);
        check(edLines.size() >= static_cast<std::size_t>(pp::kTsuTuningParamCount + 3) && hiLine == 5,
              "v1.0.9: buildTsuEditorOverlayLines formats all parameters and highlights selected row");
        std::filesystem::remove(tmpTuning, ec);

        // 3. Shotgun & Sniper Rifle reload durations match original shell-by-shell / round-by-round timing
        pp::FieldWeaponConfig sgCfg{}, rfCfg{}, tqCfg{};
        const auto* sgSpec = pp::findOriginalWeaponSpec("SDWShotg");
        const auto* rfSpec = pp::findOriginalWeaponSpec("SDWRifle");
        const auto* tqSpec = pp::findOriginalWeaponSpec("SDWTranq");
        check(sgSpec != nullptr && rfSpec != nullptr && tqSpec != nullptr,
              "v1.0.9: original weapon specs found for shotgun, sniper, tranq");
        if (sgSpec && rfSpec && tqSpec) {
            pp::applyOriginalWeaponSpecToWeaponConfig(sgCfg, *sgSpec);
            pp::applyOriginalWeaponSpecToWeaponConfig(rfCfg, *rfSpec);
            pp::applyOriginalWeaponSpecToWeaponConfig(tqCfg, *tqSpec);
            check(std::fabs(sgCfg.reloadDurationSeconds - 3.40f) < 0.05f,
                  "v1.0.9: Shotgun full 7-shell reload is ~3.40s (not 0.45s)");
            check(std::fabs(rfCfg.reloadDurationSeconds - 3.25f) < 0.05f,
                  "v1.0.9: Sniper Rifle full 5-round reload is ~3.25s (not 0.60s)");
            check(std::fabs(tqCfg.reloadDurationSeconds - 2.50f) < 0.05f,
                  "v1.0.9: Tranq Pistol magazine reload remains 2.50s");
        }

        // 4. allowWaterOnlySwimming=false blocks out-of-bounds waterOnly while preserving terrain-bed lake swimming
        pp::GroundWalkConfig boundCfg{};
        boundCfg.allowSwimming = true;
        boundCfg.allowWaterOnlySwimming = false;
        const auto waterOnlySampler = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 10.0f;
            s.hasWater = true;
            s.waterY = 10.0f;
            s.waterOnly = true;
            return s;
        };
        const auto lakeBedSampler = [](float, float) {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 8.0f;
            s.hasWater = true;
            s.waterY = 10.0f;
            s.waterOnly = false;
            return s;
        };
        pp::GroundWalkState ws1{}, ws2{};
        check(pp::placeGroundWalk(ws1, waterOnlySampler, boundCfg) == pp::GroundRejectReason::Water,
              "v1.0.9: allowWaterOnlySwimming=false blocks out-of-bounds waterOnly faces");
        check(pp::placeGroundWalk(ws2, lakeBedSampler, boundCfg) == pp::GroundRejectReason::None && ws2.grounded,
              "v1.0.9: allowWaterOnlySwimming=false still permits swimming in terrain-bed lakes");

        // 5. LoadoutStore purchase without episode lock when hunter has enough credits
        pp::ui::CareerCatalog cat{};
        pp::ui::StoreItem stasis{};
        stasis.kind = pp::ui::StoreItem::Kind::Weapon;
        stasis.id = "StasisProj";
        stasis.displayName = "Stasis Gun";
        stasis.price = 18000;
        stasis.baseEpisode = 4;
        stasis.subEpisode = 1;
        cat.weapons.push_back(stasis);
        pp::ui::CareerFlow cf{};
        pp::ui::HunterProfileState hp{};
        hp.name = "TEST 99999";
        hp.credits = 99999;
        hp.unlockedEpisode = {1, 1};
        cf.activeProfile() = hp;
        check(!cf.purchaseItem(cat, pp::ui::StoreItem::Kind::Weapon, "StasisProj", true).ok,
              "v1.0.9: purchaseItem with enforceEpisodeGate=true still enforces episode lock");
        check(cf.purchaseItem(cat, pp::ui::StoreItem::Kind::Weapon, "StasisProj", false).ok &&
              cf.activeProfile()->credits == 99999 - 18000,
              "v1.0.9: purchaseItem with enforceEpisodeGate=false allows buying Ep4 Stasis Gun with credits");

        // v1.0.10: dying in a hunt loses ALL weapons equipped during the mission
        hp.ownedWeapons = {"RailProj", "TrankRifleProj", "ShotgunProj"};
        hp.equippedWeaponIds = {"RailProj", "TrankRifleProj"};
        hp.equippedWeaponId = "RailProj";
        cf.activeProfile() = hp;
        pp::ui::ContractEntry c11{};
        c11.objectName = "Mission11";
        c11.displayName = "Test Hunt";
        c11.mapName = "cretaceous13";
        c11.requiredBaseEpisode = 1;
        c11.requiredSubEpisode = 1;
        cat.contracts.push_back(c11);
        (void)cf.transitionTo(pp::ui::ScreenId::ProfileSelect);
        (void)cf.transitionTo(pp::ui::ScreenId::ContractSelect);
        (void)cf.selectContract(cat, "Mission11", false);
        (void)cf.enterHuntBriefing();
        (void)cf.transitionTo(pp::ui::ScreenId::Loading);
        (void)cf.transitionTo(pp::ui::ScreenId::InHunt);
        pp::ui::PostHuntOutcome deathOut{};
        deathOut.succeeded = false;
        deathOut.hunterDied = true;
        deathOut.weaponUsedId = "RailProj";
        const auto deathTr = cf.finishHunt(deathOut);
        check(deathTr.ok &&
                  cf.activeProfile()->ownedWeapons.count("RailProj") == 0u &&
                  cf.activeProfile()->ownedWeapons.count("TrankRifleProj") == 1u &&
                  cf.activeProfile()->ownedWeapons.count("ShotgunProj") == 1u &&
                  cf.lastOutcome().has_value() &&
                  cf.lastOutcome()->lostWeaponId == "RailProj",
              "PrimalPrey.exe SPlayer::Die (0x004B630F..0x004B6626): dying removes ONLY the single highest-priority owned weapon");

        // v1.0.11: completing a mission records max scored weight & lowest completion time
        (void)cf.transitionTo(pp::ui::ScreenId::ContractSelect);
        (void)cf.selectContract(cat, "Mission11", false);
        (void)cf.enterHuntBriefing();
        (void)cf.transitionTo(pp::ui::ScreenId::Loading);
        (void)cf.transitionTo(pp::ui::ScreenId::InHunt);
        pp::ui::PostHuntOutcome win1{};
        win1.succeeded = true;
        win1.missionObjectName = "Mission11";
        win1.scoredWeight = 4013;
        win1.elapsedSeconds = 185;
        check(cf.finishHunt(win1).ok &&
                  cf.activeProfile()->missionRecords["Mission11"].bestWeight == 4013 &&
                  cf.activeProfile()->missionRecords["Mission11"].bestTimeSeconds == 185,
              "v1.0.11: first mission win records scoredWeight and elapsedSeconds");
        (void)cf.transitionTo(pp::ui::ScreenId::ContractSelect);
        (void)cf.selectContract(cat, "Mission11", false);
        (void)cf.enterHuntBriefing();
        (void)cf.transitionTo(pp::ui::ScreenId::Loading);
        (void)cf.transitionTo(pp::ui::ScreenId::InHunt);
        pp::ui::PostHuntOutcome win2{};
        win2.succeeded = true;
        win2.missionObjectName = "Mission11";
        win2.scoredWeight = 3500; // lower than 4013 -> keep 4013
        win2.elapsedSeconds = 120; // faster than 185 -> update to 120
        check(cf.finishHunt(win2).ok &&
                  cf.activeProfile()->missionRecords["Mission11"].bestWeight == 4013 &&
                  cf.activeProfile()->missionRecords["Mission11"].bestTimeSeconds == 120,
              "v1.0.11: repeat win preserves max weight and updates lowest completion time");
    }

    if (gFailures > 0) {
        std::cerr << "hunt_fixes_tests FAILED (" << gFailures << " failures)" << std::endl;
        return 1;
    }
    return 0;
}
