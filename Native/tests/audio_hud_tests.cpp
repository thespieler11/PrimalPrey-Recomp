#include "audio/audio_mixer.hpp"
#include "audio/wasapi_backend.hpp"
#if !defined(PP_AUDIO_WASAPI_SMOKE_ONLY)
#include "audio/audio_hud_game_loop_hook.hpp"
#include "audio/audio_hud_session.hpp"
#include "audio/hud_audio_bridge.hpp"
#include "audio/live_audio_hud_integration.hpp"
#include "audio/script_audio.hpp"
#include "audio/sound_runtime.hpp"
#include "audio/sound_scene.hpp"
#include "audio/weather_audio.hpp"
#include "core/sound_refs.hpp"
#include "core/sss.hpp"
#include "hud/hud_callbox.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "hud/hud_font.hpp"
#include "hud/hud_layout.hpp"
#include "hud/hud_optics.hpp"
#include "hud/hud_runtime.hpp"
#include "hud/hud_screens.hpp"
#endif

#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#ifdef small
#undef small
#endif

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

#if !defined(PP_AUDIO_WASAPI_SMOKE_ONLY)

bool near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

pp::audio::AudioClip makeConstClip(std::string stem,
                                   std::uint32_t sampleRate,
                                   std::size_t frames,
                                   std::int16_t value) {
    pp::audio::AudioClip clip;
    clip.basename = stem + ".wav";
    clip.stem = stem;
    clip.formatTag = pp::kWaveFormatPcm;
    clip.channels = 1;
    clip.sampleRate = sampleRate;
    clip.decodedFrames = static_cast<std::uint64_t>(frames);
    clip.pcm.assign(frames, value);
    return clip;
}

void testMillibels() {
    using namespace pp::audio;
    check(near(millibelsToLinear(0), 1.0f), "0 mB == 1.0 gain");
    check(near(millibelsToLinear(-10000), 0.0f), "-10000 mB == 0.0 gain");
    check(near(millibelsToLinear(-2000), 0.1f, 1e-4f), "weather.sss -2000 mB == 0.1 gain");
    check(near(millibelsToLinear(-602), 0.5f, 1e-3f), "-602 mB ~= 0.5 gain");
    check(linearToMillibels(0.0f) == kMinMillibels, "0.0 gain -> -10000 mB");
    check(linearToMillibels(std::numeric_limits<float>::quiet_NaN()) == kMinMillibels,
          "NaN gain -> -10000 mB");
    check(linearToMillibels(1.0f) == kMaxMillibels, "1.0 gain -> 0 mB");
    check(std::abs(linearToMillibels(0.1f) - (-2000)) <= 1, "0.1 gain -> -2000 mB");
}

void testSpatialAttenuationAndPan() {
    using namespace pp::audio;
    ListenerState listener;
    listener.position = {0.0f, 0.0f, 0.0f};
    listener.forward = {0.0f, 0.0f, 1.0f};
    listener.right = {1.0f, 0.0f, 0.0f};
    listener.up = {0.0f, 1.0f, 0.0f};

    SpatialSoundParams p;
    p.minDistance = 2.0f;
    p.maxDistance = 100.0f;
    p.rolloffFactor = 1.0f;
    p.baseGain = 1.0f;

    // Directly in front inside minDistance.
    p.position = {0.0f, 0.0f, 1.0f};
    auto gFront = computeSpatialGains(listener, p);
    check(near(gFront.attenuation, 1.0f), "front inside minDistance atten == 1");
    check(near(gFront.pan, 0.0f), "front pan == 0");
    check(near(gFront.leftGain, gFront.rightGain), "front L == R");

    // Hard right.
    p.position = {10.0f, 0.0f, 0.0f};
    auto gRight = computeSpatialGains(listener, p);
    check(near(gRight.pan, 1.0f), "right pan == +1");
    check(gRight.rightGain > gRight.leftGain && near(gRight.leftGain, 0.0f, 1e-4f),
          "right silences left");

    // Hard left.
    p.position = {-10.0f, 0.0f, 0.0f};
    auto gLeft = computeSpatialGains(listener, p);
    check(near(gLeft.pan, -1.0f), "left pan == -1");
    check(gLeft.leftGain > gLeft.rightGain && near(gLeft.rightGain, 0.0f, 1e-4f),
          "left silences right");

    // Monotonic rolloff and max distance cutoff.
    p.position = {0.0f, 0.0f, 50.0f};
    auto gFar = computeSpatialGains(listener, p);
    check(gFar.attenuation < gRight.attenuation && gFar.attenuation > 0.0f,
          "rolloff decreases with distance");

    p.position = {0.0f, 0.0f, 100.0f};
    auto gMax = computeSpatialGains(listener, p);
    check(near(gMax.attenuation, 0.0f), "maxDistance atten == 0");

    // Zero/negative minDistance clamps to kSoundDistanceEpsilon001 (0x005C1FC0).
    p.minDistance = 0.0f;
    p.maxDistance = 10.0f;
    p.position = {0.0f, 0.0f, kSoundDistanceEpsilon001 * 0.5f};
    auto gEps = computeSpatialGains(listener, p);
    check(near(gEps.attenuation, 1.0f),
          "distance inside kSoundDistanceEpsilon001 keeps atten == 1");
    p.position = {0.0f, 0.0f, kSoundDistanceEpsilon001 * 2.0f};
    auto gEpsFar = computeSpatialGains(listener, p);
    check(gEpsFar.attenuation < 1.0f && gEpsFar.attenuation > 0.0f,
          "distance past kSoundDistanceEpsilon001 begins attenuating");

    // Opposite extreme finite positions and large listener.right stay finite without float overflow.
    const float fmax = std::numeric_limits<float>::max();
    ListenerState extListener{};
    extListener.position = {-fmax, 0.0f, 0.0f};
    extListener.right = {fmax, fmax, 0.0f};
    SpatialSoundParams extParams{};
    extParams.position = {fmax, 0.0f, 0.0f};
    extParams.minDistance = 2.0f;
    extParams.maxDistance = fmax;
    extParams.rolloffFactor = 1.0f;
    extParams.baseGain = 1.0f;
    extParams.positional = true;
    const auto gExt = computeSpatialGains(extListener, extParams);
    check(std::isfinite(gExt.distance) && gExt.distance == fmax &&
              std::isfinite(gExt.attenuation) && gExt.attenuation == 0.0f &&
              std::isfinite(gExt.pan) && gExt.pan > 0.7f && gExt.pan < 0.71f &&
              std::isfinite(gExt.leftGain) && std::isfinite(gExt.rightGain),
          "computeSpatialGains preserves finite clamped distance and pan under FLT_MAX");
}

void testSoftwareMixer() {
    using namespace pp::audio;
    SoftwareAudioMixer mixer(44100);
    AudioClip clip22 = makeConstClip("As-footstep-small01", 22050, 100, 16384);
    check(classifyWavStem(clip22.basename) == AudioCueCategory::FootstepDirt,
          "classify footstep dirt");
    check(classifyWavStem("As-footstep-big-water01.wav") == AudioCueCategory::FootstepWater,
          "classify footstep water");
    check(classifyWavStem("As-Gastonia-pain.wav") == AudioCueCategory::DinoPain,
          "classify dino pain");
    check(classifyWavStem("As-Iguanodon-roar.wav") == AudioCueCategory::DinoVocal,
          "classify dino vocal");
    check(classifyWavStem("bone crunch.wav") == AudioCueCategory::DinoPain,
          "classify bone crunch (VA 0x005FAE10)");
    check(classifyWavStem("as-smalldino01.wav") == AudioCueCategory::DinoVocal,
          "classify as-smalldino01");
    check(classifyWavStem("DYNO.wav") == AudioCueCategory::DinoVocal,
          "classify DYNO");
    check(classifyWavStem("dynointro.wav") == AudioCueCategory::DinoVocal,
          "classify dynointro");
    check(classifyWavStem("frogs01.wav") == AudioCueCategory::AmbientLoop,
          "classify frogs01");
    check(classifyWavStem("jungle-animal01.wav") == AudioCueCategory::AmbientLoop,
          "classify jungle-animal01");
    check(classifyWavStem("lava.wav") == AudioCueCategory::AmbientLoop,
          "classify lava");
    check(classifyWavStem("swamp.wav") == AudioCueCategory::AmbientLoop,
          "classify swamp");
    check(classifyWavStem("vortex1.wav") == AudioCueCategory::AmbientLoop,
          "classify vortex1");
    check(classifyWavStem("claimvortex.wav") == AudioCueCategory::AmbientLoop,
          "classify claimvortex");
    check(classifyWavStem("player-in-quicksand.wav") == AudioCueCategory::AmbientLoop,
          "classify player-in-quicksand");
    check(classifyWavStem("ms-mouseover.wav") == AudioCueCategory::UiClick,
          "classify ms-mouseover");
    check(classifyWavStem("transition-in.wav") == AudioCueCategory::UiClick,
          "classify transition-in");
    check(classifyWavStem("transition-out.wav") == AudioCueCategory::UiClick,
          "classify transition-out");
    check(classifyWavStem("tsu-on.wav") == AudioCueCategory::UiClick,
          "classify tsu-on");
    check(classifyWavStem("tsu-off.wav") == AudioCueCategory::UiClick,
          "classify tsu-off");

    SpatialSoundParams p;
    p.positional = false;
    p.baseGain = 1.0f;
    p.loop = false;

    VoiceHandle h1 = mixer.play(clip22, p);
    check(h1 != kInvalidVoice, "play returns valid handle");
    check(mixer.activeVoiceCount() == 1, "active voice count == 1");

    std::vector<float> bufA;
    mixer.mixFloat(64, bufA);
    check(bufA.size() == 128, "mixFloat produces 2*frames samples");
    check(near(bufA[0], 0.5f, 1e-3f) && near(bufA[1], 0.5f, 1e-3f),
          "non-positional clip mixes evenly at 0.5");

    // 100 frames at 22050 Hz ~= 200 frames at 44100 Hz, so mixing 200 more ends it.
    std::vector<float> tail;
    mixer.mixFloat(200, tail);
    check(mixer.activeVoiceCount() == 0, "non-looping voice finishes cleanly");

    // Looping voice stays alive and int16 determinism matches across mixers.
    p.loop = true;
    p.positional = true;
    p.position = {10.0f, 0.0f, 0.0f};
    p.minDistance = 10.0f;
    p.maxDistance = 100.0f;

    SoftwareAudioMixer m1(44100);
    SoftwareAudioMixer m2(44100);
    m1.play(clip22, p);
    m2.play(clip22, p);
    std::vector<std::int16_t> i1, i2;
    m1.mixInt16(256, i1);
    m2.mixInt16(256, i2);
    check(i1 == i2, "SoftwareAudioMixer output is bit-identical across runs");
    check(i1[1] > i1[0] && i1[0] == 0, "hard right pan routes int16 to right channel");
    check(m1.activeVoiceCount() == 1, "looping voice remains active");

    // Cue table round-robin.
    AudioBank bank;
    bank.addClip(makeConstClip("As-footstep-big01", 22050, 32, 1000));
    bank.addClip(makeConstClip("As-footstep-big02", 22050, 32, 1000));
    AudioCueTable cues;
    cues.populateDefaultsFromBank(bank);
    auto v0 = cues.nextVariant("footstep_dirt");
    auto v1 = cues.nextVariant("footstep_dirt");
    auto v2 = cues.nextVariant("footstep_dirt");
    check(v0 && v1 && v2 && *v0 != *v1 && *v0 == *v2,
          "AudioCueTable cycles deterministically");

    // playCueAt / playCategoryAt live-playback integration helper.
    SoftwareAudioMixer cueMixer(44100);
    ListenerState listener;
    listener.position = {0.0f, 0.0f, 0.0f};
    listener.forward = {0.0f, 0.0f, 1.0f};
    listener.right = {1.0f, 0.0f, 0.0f};
    listener.up = {0.0f, 1.0f, 0.0f};
    SpatialSoundParams cueParams;
    cueParams.position = {10.0f, 0.0f, 0.0f};
    cueParams.minDistance = 10.0f;
    cueParams.maxDistance = 100.0f;
    cueParams.baseGain = 1.0f;
    cueParams.positional = true;

    cues.resetCursors();
    CuePlayResult r0 = playCueAt(cueMixer, bank, cues, "footstep_dirt", listener, cueParams);
    CuePlayResult r1 = playCueAt(cueMixer, bank, cues, "footstep_dirt", listener, cueParams);
    CuePlayResult rMiss = playCueAt(cueMixer, bank, cues, "nonexistent_cue", listener, cueParams);
    check(r0.ok() && r1.ok() && r0.stem != r1.stem,
          "playCueAt triggers distinct round-robin variants");
    check(near(r0.gains.pan, 1.0f) && r0.gains.rightGain > r0.gains.leftGain,
          "playCueAt computes spatial gains relative to listener");
    check(!rMiss.ok() && rMiss.handle == kInvalidVoice,
          "playCueAt returns invalid handle for unknown cue");
    check(cueMixer.activeVoiceCount() == 2,
          "playCueAt registers active voices on backend");

    std::vector<float> cueBuf;
    cueMixer.mixFloat(8, cueBuf);
    check(cueBuf.size() == 16 && cueBuf[1] > 0.0f && near(cueBuf[0], 0.0f, 1e-4f),
          "playCueAt voice mixes panned hard right");

    CuePlayResult rCat = playCategoryAt(
        cueMixer, bank, AudioCueCategory::FootstepDirt, 0, listener, cueParams);
    check(rCat.ok() && rCat.stem == r0.stem,
          "playCategoryAt selects deterministic category variant");

    // NullAudioBackend sanity.
    NullAudioBackend nullBackend(22050);
    check(nullBackend.play(clip22, p) == kInvalidVoice, "NullAudioBackend returns invalid voice");
    check(nullBackend.activeVoiceCount() == 0, "NullAudioBackend has 0 active voices");

    // Grounded SSound/SDinoSound constants & WASAPI backend factory/stub.
    check(kSoundCreate3DBufferRange400 == 400.0f &&
              kSoundMaxDistance10000 == 10000.0f &&
              kSoundDistanceEpsilon001 == 0.001f,
          "SSound/SDinoSound disassembly constants match floats_and_tables.txt");
    auto softBackend = createAudioBackend(AudioBackendKind::Software, 44100);
    check(softBackend != nullptr && softBackend->outputSampleRate() == 44100,
          "createAudioBackend(Software) succeeds");
    WasapiAudioBackend wasapi(44100);
    if (!WasapiAudioBackend::isCompiledIn()) {
        check(!wasapi.initialize() && !wasapi.isInitialized(),
              "stubbed WasapiAudioBackend returns false when disabled");
        check(!wasapi.renderPumpActive() && wasapi.bufferFrameCount() == 0,
              "stubbed WasapiAudioBackend has no active render pump");
        check(wasapi.play(clip22, p) == kInvalidVoice,
              "uninitialized WasapiAudioBackend refuses play");
    }
    wasapi.shutdown();
}

void testCrosshairBlendModes() {
    using namespace pp::hud;
    const std::string sMod =
        "Object Tags\n{\n\tset TXT-RSSrcBlend \"DstColor\"\n\tset TXT-RSDstBlend \"SrcColor\"\n}\n";
    const std::string sAdd =
        "Object Tags\n{\n\tset TXT-RSSrcBlend \"One\"\n\tset TXT-RSDstBlend \"One\"\n}\n";
    const std::string sMul =
        "Object Tags\n{\n\tset TXT-RSSrcBlend \"Zero\"\n\tset TXT-RSDstBlend \"SrcColor\"\n}\n";

    check(parseCrosshairBlendMode(pp::sss::parse(sMod)) == CrosshairBlendMode::Modulate2X,
          "crosshair.sss parses as Modulate2X");
    check(parseCrosshairBlendMode(pp::sss::parse(sAdd)) == CrosshairBlendMode::Additive,
          "crosshair_add.sss parses as Additive");
    check(parseCrosshairBlendMode(pp::sss::parse(sMul)) == CrosshairBlendMode::Multiply,
          "crosshair_multiply.sss parses as Multiply");
}

void testHudReticleCompassAndLayout() {
    using namespace pp::hud;

    // Reticle centering & spread expansion.
    auto r0 = computeReticleLayout(1024.0f, 768.0f, ReticleMode::Default, ReticleColor::Neutral, 0.0f);
    auto r1 = computeReticleLayout(1024.0f, 768.0f, ReticleMode::Default, ReticleColor::Green, 8.0f);
    check(!r0.sprites.empty() && near(r0.sprites[0].rect.centerX(), 512.0f) &&
              near(r0.sprites[0].rect.centerY(), 384.0f),
          "reticle centered at viewport midpoint");
    check(r1.sprites[0].rect.w > r0.sprites[0].rect.w,
          "reticle expands with spreadPixels");
    check(r1.sprites[0].textureStem == "crosshair_green",
          "green reticle uses authentic crosshair_green stem");
    auto rRed = computeReticleLayout(1024.0f, 768.0f, ReticleMode::Default, ReticleColor::Red, 0.0f);
    check(rRed.sprites[0].textureStem == "crosshair_red",
          "red reticle uses authentic crosshair_red stem");
    auto rScope = computeReticleLayout(1024.0f, 768.0f, ReticleMode::Scope, ReticleColor::Neutral, 0.0f);
    check(rScope.sprites[0].textureStem == "scope",
          "scope reticle uses authentic scope stem");

    auto rInd = computeReticleLayout(800.0f, 600.0f, ReticleMode::Indicator, ReticleColor::Red, 0.0f);
    check(rInd.sprites.size() == 3 &&
              rInd.sprites[0].textureStem == "crosshair_red" &&
              rInd.sprites[1].textureStem == "crosshair_red",
          "indicator reticle emits primary + ring + dot using authentic crosshair_red stems");

    // Bearing math.
    check(near(computeBearingDegrees(0.0f, 10.0f), 0.0f), "+Z is North (0 deg)");
    check(near(computeBearingDegrees(10.0f, 0.0f), 90.0f), "+X is East (90 deg)");
    check(near(computeBearingDegrees(0.0f, -10.0f), 180.0f), "-Z is South (180 deg)");
    check(near(computeBearingDegrees(-10.0f, 0.0f), 270.0f), "-X is West (270 deg)");
    check(near(normalizeAngleDeg(std::numeric_limits<float>::quiet_NaN()), 0.0f) &&
              near(normalizeAngleDeg(std::numeric_limits<float>::infinity()), 0.0f) &&
              std::string(windDirectionCardinal(std::numeric_limits<float>::quiet_NaN())) == "N",
          "normalizeAngleDeg and windDirectionCardinal handle non-finite angles safely");

    // Radar blip projection.
    RadarBlipInput northDino{"d1", CompassBlipKind::Dino, 0.0f, 50.0f};
    auto bNorth = projectRadarBlip(0.0f, 0.0f, 0.0f, 100.0f, 120.0f, northDino);
    check(near(bNorth.radarX, 0.0f) && near(bNorth.radarY, -0.5f),
          "north blip projects to (0, -0.5)");
    check(bNorth.visibleOnCompassStrip && near(bNorth.compassStripU, 0.5f),
          "north blip sits at compass center");

    RadarBlipInput farEast{"g1", CompassBlipKind::Goal, 200.0f, 0.0f};
    auto bEast = projectRadarBlip(0.0f, 0.0f, 0.0f, 100.0f, 120.0f, farEast);
    check(bEast.clampedToEdge && near(bEast.radarX, 1.0f),
          "out-of-range east blip clamps to radar edge");
    check(!bEast.visibleOnCompassStrip, "90 deg blip outside 120 deg compass FOV");

    // Full HUD layout.
    HudConfig cfg;
    cfg.viewportWidth = 1024.0f;
    cfg.viewportHeight = 768.0f;
    cfg.clHud = true;
    cfg.clAmmoString = true;
    cfg.clShowWind = true;

    HudSnapshot snap;
    snap.viewerYawDeg = 0.0f;
    snap.weapon = {1, "Rifle", HudAmmoIcon::Bullet, 7, 10, 42, false, 0.0f};
    snap.equipment.push_back({1, "Binoculars", true, true, 1.0f});
    snap.vitals.health = 75.0f;
    snap.vitals.maxHealth = 100.0f;
    snap.vitals.coverScentActive = true;
    snap.vitals.coverScentRemaining = 0.6f;
    snap.vitals.windDirDeg = 45.0f;
    snap.vitals.windSpeedMps = 4.0f;
    snap.blips.push_back(northDino);
    snap.blips.push_back(farEast);
    snap.callboxActive = true;
    snap.callboxText = "RAPTOR CALL";
    snap.showHudTime = true;
    snap.missionTimeSeconds = 125.7f;

    HudLayout layout = computeHudLayout(cfg, snap);
    check(layout.projectedBlips.size() == 2, "layout projects all blips");
    check(!layout.texts.empty(), "layout emits HUD texts when cl_hud=1");

    // Screen anchor regions across multiple resolutions.
    auto checkAnchors = [](float vw, float vh) {
        const HudScreenAnchors a = computeHudScreenAnchors(vw, vh, 16.0f);
        const bool inBounds =
            a.hudWeapon.x >= 0.0f && a.hudWeapon.right() <= vw &&
            a.hudWeapon.y >= 0.0f && a.hudWeapon.bottom() <= vh &&
            a.hudCallbox.x >= 0.0f && a.hudCallbox.right() <= vw &&
            a.hudCallbox.y >= 0.0f && a.hudCallbox.bottom() <= vh &&
            a.hudTime.x >= 0.0f && a.hudTime.right() <= vw &&
            a.hudTime.y >= 0.0f && a.hudTime.bottom() <= vh &&
            a.binocInfo.x >= 0.0f && a.binocInfo.right() <= vw &&
            a.binocInfo.y >= 0.0f && a.binocInfo.bottom() <= vh;
        const bool nonOverlap =
            a.hudWeapon.bottom() <= a.hudTime.y &&
            a.hudCallbox.bottom() <= a.hudTime.y &&
            a.binocInfo.bottom() < a.hudWeapon.y;
        const bool exactScreensScr =
            near(a.hudTime.x, 0.0f) && near(a.hudTime.y, vh - 50.0f) &&
            near(a.hudTime.w, 200.0f) && near(a.hudTime.h, 25.0f) &&
            near(a.hudWeapon.x, 0.0f) && near(a.hudWeapon.y, vh - 80.0f) &&
            near(a.hudWeapon.w, 200.0f) && near(a.hudWeapon.h, 20.0f) &&
            near(a.hudCallbox.x, 0.0f) && near(a.hudCallbox.y, vh - 80.0f) &&
            near(a.hudCallbox.w, 200.0f) && near(a.hudCallbox.h, 20.0f);
        return inBounds && nonOverlap && exactScreensScr;
    };
    check(checkAnchors(640.0f, 480.0f) &&
              checkAnchors(1024.0f, 768.0f) &&
              checkAnchors(1280.0f, 720.0f),
          "HUD screen anchors match exact screens.scr positions across resolutions");
    check(!computeHudScreenAnchors(640.0f, 480.0f).binocHighRes &&
              computeHudScreenAnchors(800.0f, 600.0f).binocHighRes &&
              computeHudScreenAnchors(1024.0f, 768.0f).binocHighRes,
          "binocInfo selects lowresbinoc below 800w and hiresbinoc at/above 800w");

    bool sawHealth = false;
    bool sawScent = false;
    bool sawCompass = false;
    bool sawRadarBg = false;
    bool sawRadarPlayer = false;
    bool sawCallboxBg = false;
    bool vitalsClearOfAnchors = true;
    auto overlaps = [](const HudRect& a, const HudRect& b) noexcept {
        return a.x < b.right() && a.right() > b.x && a.y < b.bottom() && a.bottom() > b.y;
    };
    for (const auto& sp : layout.sprites) {
        if (sp.id == "hud_health_bar_fill") {
            sawHealth = near(sp.fillFraction, 0.75f);
            check(near(sp.uvOffsetU, 0.0f) && near(sp.uvWidth, sp.fillFraction),
                  "hud_health_bar_fill crops uvWidth proportionally to fillFraction");
        }
        if (sp.id == "hud_stamina_bar_fill") {
            check(sp.textureStem == "hud_bar_full",
                  "hud_stamina_bar_fill uses hud_bar_full when stamina > 0");
            check(near(sp.uvOffsetU, 0.0f) && near(sp.uvWidth, sp.fillFraction),
                  "hud_stamina_bar_fill crops uvWidth proportionally to fillFraction");
        }
        if (sp.id == "hud_health_bar_bg" || sp.id == "hud_stamina_bar_bg" ||
            sp.id == "hud_cover_scent") {
            if (overlaps(sp.rect, layout.anchors.hudCallbox) ||
                overlaps(sp.rect, layout.anchors.hudTime)) {
                vitalsClearOfAnchors = false;
            }
        }
        if (sp.id == "hud_cover_scent") sawScent = true;
        if (sp.id == "hud_compass_strip") {
            sawCompass = true;
            check(near(sp.rect.w, sp.rect.h) &&
                      near(sp.uvOffsetU, 0.0f) && near(sp.uvWidth, 1.0f) &&
                      near(sp.rotationRad, 0.0f),
                  "hud_compass_strip stays square with full UV and no slicing at yaw 0");
        }
        if (sp.id == "radar_disc_bg" && sp.textureStem == "tsu") sawRadarBg = true;
        if (sp.id == "radar_blip_player" && sp.textureStem == "tsu_blip_player") {
            sawRadarPlayer = true;
        }
        if (sp.id == "hud_callbox_bg") {
            sawCallboxBg = true;
            check(sp.tint.r == 255 && sp.tint.g == 255 && sp.tint.b == 255,
                  "hud_callbox_bg preserves authentic sprite RGB instead of dark pill tint");
        }
    }
    check(vitalsClearOfAnchors,
          "bottom-left vitals stack clears screens.scr hudcallbox and hudtime rects");
    {
        HudSnapshot noScentSnap = snap;
        noScentSnap.vitals.coverScentActive = false;
        noScentSnap.vitals.stamina = 60.0f;
        noScentSnap.vitals.maxStamina = 100.0f;
        std::string staminaStemActive;
        for (const auto& sp : computeHudLayout(cfg, noScentSnap).sprites) {
            if (sp.id == "hud_stamina_bar_fill") staminaStemActive = sp.textureStem;
        }
        check(staminaStemActive == "hud_bar_full",
              "hud_stamina_bar_fill stays hud_bar_full when coverScentActive is false and stamina > 0");
        noScentSnap.vitals.stamina = 0.0f;
        std::string staminaStemEmpty;
        for (const auto& sp : computeHudLayout(cfg, noScentSnap).sprites) {
            if (sp.id == "hud_stamina_bar_fill") staminaStemEmpty = sp.textureStem;
        }
        check(staminaStemEmpty == "hud_bar_empty",
              "hud_stamina_bar_fill uses hud_bar_empty when stamina == 0");
    }
    {
        HudSnapshot longCbSnap = snap;
        longCbSnap.callboxActive = true;
        longCbSnap.callboxText = "TROPHY DOWN: TYRANNOSAURUS REX";
        const HudLayout longCbLayout = computeHudLayout(cfg, longCbSnap);
        bool sawExpandedCbBg = false;
        for (const auto& sp : longCbLayout.sprites) {
            if (sp.id == "hud_callbox_bg") {
                const float expectedW = cfg.font.measureTextWidth(longCbSnap.callboxText) + 16.0f;
                sawExpandedCbBg = (sp.rect.w >= expectedW - 0.5f &&
                                   sp.rect.w > longCbLayout.anchors.hudCallbox.w &&
                                   sp.rect.right() <= cfg.viewportWidth);
            }
        }
        check(sawExpandedCbBg && near(longCbLayout.anchors.hudCallbox.w, 200.0f),
              "hud_callbox_bg widens to frame long combat banners without altering screens.scr anchor");
    }
    {
        HudSnapshot multiCbSnap = snap;
        multiCbSnap.callboxActive = true;
        multiCbSnap.callboxText = "CALLING RAPTOR\nPRESS SPACE";
        const HudLayout multiCbLayout = computeHudLayout(cfg, multiCbSnap);
        bool sawTallCbBg = false;
        bool vitalsClear = false;
        HudRect cbBgRect{};
        HudRect staminaBgRect{};
        HudRect healthBgRect{};
        for (const auto& sp : multiCbLayout.sprites) {
            if (sp.id == "hud_callbox_bg") {
                cbBgRect = sp.rect;
                sawTallCbBg = (sp.rect.h > multiCbLayout.anchors.hudCallbox.h &&
                               near(sp.rect.bottom(), multiCbLayout.anchors.hudCallbox.bottom()) &&
                               sp.rect.bottom() <= multiCbLayout.anchors.hudTime.y);
            } else if (sp.id == "hud_stamina_bar_bg") {
                staminaBgRect = sp.rect;
            } else if (sp.id == "hud_health_bar_bg") {
                healthBgRect = sp.rect;
            }
        }
        vitalsClear = (staminaBgRect.w > 0.0f && healthBgRect.w > 0.0f &&
                       staminaBgRect.bottom() <= cbBgRect.y - 7.5f &&
                       healthBgRect.bottom() <= staminaBgRect.y - 3.5f);
        bool cbTextInside = false;
        for (const auto& tx : multiCbLayout.texts) {
            if (tx.id == "hud_callbox_text") {
                cbTextInside = (tx.y >= cbBgRect.y && tx.y < cbBgRect.bottom());
            }
        }
        check(sawTallCbBg && cbTextInside && vitalsClear,
              "multi-line hud_callbox_bg grows upward to clear hud_time, pushes vitals upward, and frames hud_callbox_text");
    }
    {
        HudConfig wideCfg{};
        wideCfg.viewportWidth = 640.0f;
        wideCfg.viewportHeight = 480.0f;
        wideCfg.clHud = true;
        HudSnapshot wideSnap{};
        wideSnap.callboxActive = true;
        wideSnap.callboxText = "WIDE RADIO CALL: ALL UNITS CONVERGE ON THE RIDGE BEACON NOW";
        wideSnap.weapon.name = "RIFLE";
        wideSnap.weapon.ammoInMag = 6;
        wideSnap.weapon.ammoReserve = 24;
        HudEquipmentSlot eq{};
        eq.slotIndex = 0;
        eq.name = "BINOCULARS";
        eq.equipped = true;
        eq.active = true;
        wideSnap.equipment.push_back(eq);
        const HudLayout wideLayout = computeHudLayout(wideCfg, wideSnap);
        HudRect wideCbRect{};
        for (const auto& sp : wideLayout.sprites) {
            if (sp.id == "hud_callbox_bg") wideCbRect = sp.rect;
        }
        bool ammoAboveCb = false;
        float ammoTextY = 0.0f;
        bool eqAboveAmmo = false;
        for (const auto& tx : wideLayout.texts) {
            if (tx.id == "hud_ammo_text") {
                ammoTextY = tx.y;
                ammoAboveCb = (tx.x < wideCbRect.right() &&
                               tx.y + wideCfg.font.glyphHeight <= wideCbRect.y - 5.5f);
            }
        }
        for (const auto& tx : wideLayout.texts) {
            if (tx.id == "hud_equip_0") {
                eqAboveAmmo = (tx.x < wideCbRect.right() &&
                               tx.y + wideCfg.font.glyphHeight <= ammoTextY - 1.5f);
            }
        }
        check(wideCbRect.w > 450.0f && ammoAboveCb && eqAboveAmmo,
              "wide hud_callbox_bg shifts overlapping bottom-right hud_ammo_text and hud_equip_0 cleanly upward");
    }
    {
        for (const int ammoVal : {5, 120}) {
            HudSnapshot ammoSnap = snap;
            ammoSnap.weapon.ammoInMag = ammoVal;
            const HudLayout ammoLayout = computeHudLayout(cfg, ammoSnap);
            bool foundIcon = false;
            HudRect iconRect{};
            float maxDigitRight = -1.0f;
            std::size_t digitCount = 0u;
            for (const auto& sp : ammoLayout.sprites) {
                if (sp.id == "hud_ammo_icon") {
                    foundIcon = true;
                    iconRect = sp.rect;
                } else if (sp.id.rfind("hud_ammo_digit_", 0) == 0) {
                    maxDigitRight = std::max(maxDigitRight, sp.rect.x + sp.rect.w);
                    ++digitCount;
                }
            }
            check(foundIcon && digitCount == std::to_string(ammoVal).size(),
                  "hud_ammo_digit count matches ammoInMag digits");
            check(std::fabs((iconRect.x - maxDigitRight) - 6.0f) <= 0.5f,
                  "hud_ammo_digit stays right-aligned 6px left of hud_ammo_icon without overlap");
        }
    }
    {
        HudSnapshot rotSnap = snap;
        rotSnap.viewerYawDeg = 90.0f;
        bool sawRotated = false;
        for (const auto& sp : computeHudLayout(cfg, rotSnap).sprites) {
            if (sp.id == "hud_compass_strip") {
                sawRotated = near(sp.rect.w, sp.rect.h) &&
                             near(sp.uvOffsetU, 0.0f) && near(sp.uvWidth, 1.0f) &&
                             std::fabs(sp.rotationRad + 1.5707963f) <= 0.01f;
            }
        }
        check(sawRotated,
              "hud_compass_strip rotates -90 deg (radians) at viewerYawDeg=90 with no UV slicing");
    }
    for (const auto vp : {std::pair<float, float>{640.0f, 480.0f},
                          std::pair<float, float>{1024.0f, 768.0f}}) {
        HudConfig vpCfg = cfg;
        vpCfg.viewportWidth = vp.first;
        vpCfg.viewportHeight = vp.second;
        HudSnapshot areaSnap = snap;
        areaSnap.areaLimitations = {true, 80.0f, 50.0f, 90.0f};
        const HudLayout areaLayout = computeHudLayout(vpCfg, areaSnap);
        bool sawArea = false;
        bool areaClear = true;
        for (const auto& tx : areaLayout.texts) {
            if (tx.id != "hud_area_limits") continue;
            sawArea = true;
            const HudRect areaRect{tx.x, tx.y,
                                   vpCfg.font.measureTextWidth(tx.text, tx.scale),
                                   vpCfg.font.glyphHeight * tx.scale};
            if (areaRect.y < 0.0f || areaRect.bottom() > vp.second) areaClear = false;
            if (overlaps(areaRect, areaLayout.anchors.hudCallbox) ||
                overlaps(areaRect, areaLayout.anchors.hudTime)) {
                areaClear = false;
            }
            for (const auto& sp : areaLayout.sprites) {
                if (sp.id == "hud_health_bar_bg" || sp.id == "hud_stamina_bar_bg" ||
                    sp.id == "hud_cover_scent") {
                    if (overlaps(areaRect, sp.rect)) areaClear = false;
                }
            }
        }
        check(sawArea && areaClear,
              "hud_area_limits stays on-screen and clears vitals, hudcallbox, and hudtime");
    }
    bool sawCallboxText = false;
    bool sawHudTime = false;
    for (const auto& tx : layout.texts) {
        if (tx.id == "hud_callbox_text" && tx.text == "RAPTOR CALL") sawCallboxText = true;
        if (tx.id == "hud_time" && tx.text == "02:05") sawHudTime = true;
    }
    check(sawHealth && sawScent && sawCompass && sawRadarBg && sawRadarPlayer &&
              sawCallboxBg && sawCallboxText && sawHudTime,
          "layout emits compass, radar disc, health, scent, callbox, and mission timer");
    {
        HudConfig cfg640 = cfg;
        cfg640.viewportWidth = 640.0f;
        cfg640.viewportHeight = 480.0f;
        cfg640.clShowWind = true;
        cfg640.showRadarDisc = true;
        const auto lay640 = computeHudLayout(cfg640, snap);
        HudRect radarRect{};
        HudRect compassRect{};
        bool haveRadar = false;
        bool haveCompass = false;
        for (const auto& sp : lay640.sprites) {
            if (sp.id == "radar_disc_bg") {
                radarRect = sp.rect;
                haveRadar = true;
            } else if (sp.id == "hud_compass_strip") {
                compassRect = sp.rect;
                haveCompass = true;
            }
        }
        bool haveWind = false;
        bool windBelowRadar = false;
        bool windClearOfCompass = false;
        bool windClearOfBinoc = false;
        for (const auto& tx : lay640.texts) {
            if (tx.id == "hud_wind") {
                haveWind = true;
                const std::size_t nl = tx.text.find('\n');
                const float windW = (nl != std::string::npos)
                                        ? std::max(cfg640.font.measureTextWidth(tx.text.substr(0u, nl)),
                                                   cfg640.font.measureTextWidth(tx.text.substr(nl + 1u)))
                                        : cfg640.font.measureTextWidth(tx.text);
                const float windH = (nl != std::string::npos)
                                        ? (cfg640.font.glyphHeight + cfg640.font.lineSpacing)
                                        : cfg640.font.glyphHeight;
                const HudRect windRect{tx.x, tx.y, windW, windH};
                windBelowRadar = tx.y >= radarRect.bottom();
                windClearOfCompass = !overlaps(windRect, compassRect);
                windClearOfBinoc = !overlaps(windRect, lay640.anchors.binocInfo);
            }
        }
        check(haveRadar && haveCompass && haveWind && windBelowRadar &&
                  windClearOfCompass && windClearOfBinoc,
              "hud_wind sits below radar_disc_bg and clears compass and binocInfo at 640x480");
        check(lay640.anchors.binocInfo.y >= compassRect.bottom() &&
                  !overlaps(lay640.anchors.binocInfo, compassRect),
              "hud_binoc_bg clears top-center hud_compass_strip at 640x480");
        check(layout.anchors.binocInfo.y >= 16.0f + 72.0f &&
                  layout.anchors.binocInfo.bottom() < layout.anchors.hudWeapon.y,
              "hud_binoc_bg clears top-center hud_compass_strip and stays above hudWeapon at 1024x768");
    }
    {
        HudSnapshot nanSnap = snap;
        nanSnap.missionTimeSeconds = std::numeric_limits<float>::quiet_NaN();
        nanSnap.weapon.reloading = true;
        nanSnap.weapon.reloadProgress = std::numeric_limits<float>::quiet_NaN();
        const auto nanLayout = computeHudLayout(cfg, nanSnap);
        bool sawZeroTime = false;
        bool sawZeroReload = false;
        for (const auto& tx : nanLayout.texts) {
            if (tx.id == "hud_time" && tx.text == "00:00") sawZeroTime = true;
            if (tx.id == "hud_ammo_text" && tx.text.find("RELOAD 0%") != std::string::npos) {
                sawZeroReload = true;
            }
        }
        check(sawZeroTime && sawZeroReload,
              "layout clamps NaN missionTimeSeconds and reloadProgress safely");
    }

    // SDECrosshair 10-segment bar model & showweapon rule.
    check(kSdeCrosshairModelScale == 16.0f, "SDECrosshair model scale == 16.0f");
    check(crosshairShowsWeapon(false, false) &&
              !crosshairShowsWeapon(true, false) &&
              !crosshairShowsWeapon(false, true),
          "SDECrosshair showweapon rule hides weapon in binoc/scope modes");
    auto bars0 = computeCrosshairBarSegments(0.0f);
    auto bars5 = computeCrosshairBarSegments(0.5f, true);
    auto bars10 = computeCrosshairBarSegments(1.0f);
    auto barsHidden = computeCrosshairBarSegments(1.0f, false, true);
    auto barsHiddenAlt = computeCrosshairBarSegments(0.5f, true, true);
    check(!bars0[0].lit && bars0[0].name == "bar_right_10" &&
              bars0[1].name == "bar_right_20",
          "crosshair bar names match SDECrosshair bar_right_10/20");
    check(bars0[0].frameIndex == kCrosshairBarFrameDim &&
              bars0[9].frameIndex == kCrosshairBarFrameDim,
          "crosshair bar default unlit frameIndex == 1 (dim)");
    check(bars5[4].lit && !bars5[5].lit && bars5[4].alternatePalette,
          "crosshair bar lights 5/10 segments at 0.5 with alternate palette");
    check(bars5[4].frameIndex == kCrosshairBarFrameActive + kCrosshairBarPaletteStride &&
              bars5[5].frameIndex == kCrosshairBarFrameDim + kCrosshairBarPaletteStride,
          "crosshair bar alternate palette shifts active/dim frameIndex by +3 (5/4)");
    check(bars10[9].lit && bars10[9].frameIndex == kCrosshairBarFrameActive,
          "crosshair bar lights all 10 segments at 1.0 with frameIndex == 2");
    check(!barsHidden[0].lit && barsHidden[0].frameIndex == kCrosshairBarFrameOff &&
              !barsHiddenAlt[4].lit &&
              barsHiddenAlt[4].frameIndex == kCrosshairBarFrameOff + kCrosshairBarPaletteStride,
          "crosshair barHidden overrides segments to off frameIndex (0/3)");

    // SDECrosshair::vtable[14] (0x004413AD) target raycast throttle & range.
    {
        CrosshairTargetProbe probe;
        check(probe.shouldRaycast(100), "uninitialized CrosshairTargetProbe raycasts immediately");
        check(std::fabs(probe.recordResult(100, 125.0f) - 125.0f) < 1e-4f,
              "CrosshairTargetProbe records valid in-range hit distance");
        check(!probe.shouldRaycast(350),
              "CrosshairTargetProbe throttles within 250ms inclusive window");
        check(probe.shouldRaycast(351),
              "CrosshairTargetProbe allows raycast after 250ms");
        check(probe.recordResult(351, kCrosshairTargetRaycastRange + 1.0f) ==
                  kCrosshairTargetNoHitDistance,
              "CrosshairTargetProbe returns -1.0f beyond 1024.0f max range");
        check(probe.recordResult(700, -5.0f) == kCrosshairTargetNoHitDistance,
              "CrosshairTargetProbe returns -1.0f for negative miss distance");
        check(probe.recordResult(1000, std::numeric_limits<float>::quiet_NaN()) ==
                  kCrosshairTargetNoHitDistance,
              "CrosshairTargetProbe returns -1.0f for NaN distance");
        // Wraparound across UINT32_MAX.
        probe.recordResult(0xFFFFFF60u, 42.0f);
        check(!probe.shouldRaycast(0x0000005Au) && probe.shouldRaycast(0x0000005Bu),
              "CrosshairTargetProbe handles 32-bit tick wraparound");
        probe.reset();
        check(!probe.initialized && probe.lastDistance == kCrosshairTargetNoHitDistance &&
                  probe.shouldRaycast(0),
              "CrosshairTargetProbe reset restores default sentinel state");
    }

    // Binoculars/Scope telemetry, showweapon gating, Area Limitations & crosshair bar emission.
    {
        HudSnapshot binocSnap = snap;
        binocSnap.reticleMode = ReticleMode::Binoculars;
        binocSnap.crosshairBarValue = 0.6f;
        binocSnap.crosshairBarAlternatePalette = true;
        binocSnap.binocTarget = {true, "ALLOSAURUS", 84.0f, 45.0f, 6.0f};
        binocSnap.areaLimitations = {true, 80.0f, 50.0f, 90.0f};

        const HudLayout binocLayout = computeHudLayout(cfg, binocSnap);
        check(binocLayout.crosshairBar.size() == kCrosshairBarSegmentCount &&
                  binocLayout.crosshairBar[5].lit &&
                  !binocLayout.crosshairBar[6].lit &&
                  binocLayout.crosshairBar[5].alternatePalette,
              "computeHudLayout populates 10-segment crosshair bar");

        bool sawAmmoIcon = false;
        bool sawAmmoDigit = false;
        bool sawBinocBg = false;
        int crosshairBarSprites = 0;
        for (const auto& sp : binocLayout.sprites) {
            if (sp.id == "hud_ammo_icon") sawAmmoIcon = true;
            if (sp.id.rfind("hud_ammo_digit_", 0) == 0) sawAmmoDigit = true;
            if (sp.id == "hud_binoc_bg") {
                sawBinocBg = true;
                check(sp.tint.r == 255u && sp.tint.g == 255u && sp.tint.b == 255u,
                      "hud_binoc_bg preserves authentic sprite RGB instead of dark pill tint");
            }
            if (sp.id.rfind("hud_crosshair_bar_right_", 0) == 0) ++crosshairBarSprites;
        }
        bool sawAmmoText = false;
        bool sawBinocTarget = false;
        bool sawBinocRange = false;
        bool sawAreaLimits = false;
        for (const auto& tx : binocLayout.texts) {
            if (tx.id == "hud_ammo_text") sawAmmoText = true;
            if (tx.id == "hud_binoc_target" && tx.text == "ALLOSAURUS") sawBinocTarget = true;
            if (tx.id == "hud_binoc_range" && tx.text == "84m  45 DEG  6.0x") sawBinocRange = true;
            if (tx.id == "hud_area_limits" &&
                tx.text == "Area Limitations: Vision:80% Scent:50% Sound:90%") {
                sawAreaLimits = true;
            }
        }
        check(!sawAmmoIcon && !sawAmmoDigit && !sawAmmoText,
              "showweapon rule hides ammo icon/digits/text in Binoculars mode");
        check(sawBinocBg && sawBinocTarget && sawBinocRange,
              "binocTarget emits anchored bg, target name, and range/bearing/zoom");
        check(sawAreaLimits,
              "areaLimitations matches VA 0x005F331C format string");
        check(crosshairBarSprites == 10,
              "computeHudLayout emits 10 crosshair bar sprite commands");
    }

    // Scope mode also hides weapon/ammo HUD.
    {
        HudSnapshot scopeSnap = snap;
        scopeSnap.reticleMode = ReticleMode::Scope;
        const HudLayout scopeLayout = computeHudLayout(cfg, scopeSnap);
        bool sawAmmo = false;
        for (const auto& sp : scopeLayout.sprites) {
            if (sp.id == "hud_ammo_icon") sawAmmo = true;
        }
        check(!sawAmmo, "showweapon rule hides ammo HUD in Scope mode");
    }

    // HudSpriteCatalog stem normalization & digit font derivation.
    check(HudSpriteCatalog::normalizeStxStem("0235-hud_icon_0.stx") == "hud_icon_0",
          "normalizeStxStem strips numeric prefix");
    HudSpriteCatalog synthCat;
    for (int d = 0; d <= 9; ++d) {
        synthCat.addEntry({hudDigitSpriteStem(d), "", 32, 32, 0, true});
    }
    BitmapFontMetrics derived{};
    check(synthCat.deriveDigitFontMetrics(derived, 0.5f) &&
              near(derived.glyphWidth, 16.0f) &&
              near(derived.glyphHeight, 16.0f),
          "deriveDigitFontMetrics scales STX digit dimensions");

    // Digit sprite layout.
    auto digits = layoutNumericDigits(409, 0.0f, 0.0f, 12.0f, 16.0f);
    check(digits.size() == 3 &&
              digits[0].textureStem == "hud_icon_4" &&
              digits[1].textureStem == "hud_icon_0" &&
              digits[2].textureStem == "hud_icon_9",
          "layoutNumericDigits maps 409 to hud_icon_4/0/9");

    // cl_hud=0 hides HUD chrome while keeping reticle.
    cfg.clHud = false;
    HudLayout hidden = computeHudLayout(cfg, snap);
    check(hidden.texts.empty(), "cl_hud=0 emits no HUD text");
    check(hidden.sprites.size() == hidden.reticle.sprites.size(),
          "cl_hud=0 keeps only reticle sprites");
}

void runCorpusTests(int argc, char** argv) {
    std::string waveRoot, sssRoot, texRoot;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--waves") waveRoot = argv[++i];
        else if (arg == "--sss") sssRoot = argv[++i];
        else if (arg == "--textures") texRoot = argv[++i];
    }

    pp::audio::AudioBank bank;
    if (!waveRoot.empty()) {
        std::vector<std::string> errors;
        const bool ok = bank.loadDirectory(waveRoot, &errors);
        if (!ok) {
            for (const auto& e : errors) std::cerr << "WAVE ERR: " << e << "\n";
        }
        const auto& st = bank.stats();
        std::cout << "AUDIO_CORPUS files=" << st.fileCount
                  << " failed=" << st.failedCount
                  << " adpcm=" << st.adpcmCount
                  << " pcm=" << st.pcmCount
                  << " decoded=" << st.totalDecodedFrames
                  << " trimmed=" << st.totalTrimmedFrames << "\n";
        check(ok && st.fileCount == 118, "AudioBank validates all 118 corpus WAVs");
        check(st.adpcmCount == 106 && st.pcmCount == 12, "AudioBank matches 106 ADPCM + 12 PCM");
        check(st.totalTrimmedFrames == 48012, "AudioBank trims 48012 ADPCM excess frames");

        std::size_t unknownCount = 0;
        for (const auto& clip : bank.clips()) {
            if (clip.category == pp::audio::AudioCueCategory::Unknown) {
                std::cerr << "UNKNOWN WAV CATEGORY: " << clip.stem << "\n";
                ++unknownCount;
            }
        }
        check(unknownCount == 0, "AudioBank classifies all 118 corpus WAVs (0 unknown)");
        std::cout << "AUDIO_CORPUS_UNKNOWN=" << unknownCount << "\n";

        pp::audio::AudioCueTable cues;
        cues.populateDefaultsFromBank(bank);
        check(cues.lookup("footstep_dirt") != nullptr, "corpus has footstep_dirt cues");
        check(cues.lookup("footstep_water") != nullptr, "corpus has footstep_water cues");
        check(cues.lookup("dino_pain") != nullptr, "corpus has dino_pain cues");
        check(cues.lookup("dino_vocal") != nullptr, "corpus has dino_vocal cues");

        // Verify SDECallBox audio stems cited from PrimalPrey.exe strings_gameplay.txt.
        check(bank.findClip(pp::hud::kCallBoxSwitchSoundStem) != nullptr,
              "corpus has callbox-changecall-switch WAV");
        check(bank.findClip(pp::hud::kCallBoxLoopSoundStem) != nullptr,
              "corpus has callbox-loop WAV");
        const auto callboxTargets = pp::hud::makeDefaultCallBoxTargets();
        std::size_t missingRoars = 0;
        for (const auto& t : callboxTargets) {
            if (bank.findClip(t.roarStem) == nullptr) {
                std::cerr << "MISSING CALLBOX ROAR WAV: " << t.roarStem << "\n";
                ++missingRoars;
            }
        }
        check(missingRoars == 0 && callboxTargets.size() == 9,
              "corpus has all 9 default SDECallBox As-<Name>-roar WAVs");
        std::cout << "CALLBOX_AUDIO_CORPUS targets=" << callboxTargets.size()
                  << " missingRoars=" << missingRoars << "\n";
    }

    if (!sssRoot.empty()) {
        using namespace pp::hud;
        const std::filesystem::path root(sssRoot);
        check(parseCrosshairBlendMode(pp::sss::parse(readTextFile(root / "crosshair.sss"))) ==
                  CrosshairBlendMode::Modulate2X,
              "corpus crosshair.sss == Modulate2X");
        check(parseCrosshairBlendMode(pp::sss::parse(readTextFile(root / "crosshair_add.sss"))) ==
                  CrosshairBlendMode::Additive,
              "corpus crosshair_add.sss == Additive");
        check(parseCrosshairBlendMode(pp::sss::parse(readTextFile(root / "crosshair_multiply.sss"))) ==
                  CrosshairBlendMode::Multiply,
              "corpus crosshair_multiply.sss == Multiply");
        check(parseCrosshairBlendMode(pp::sss::parse(readTextFile(root / "tsu.sss"))) ==
                  CrosshairBlendMode::AlphaBlend,
              "corpus tsu.sss == AlphaBlend");
        std::cout << "CROSSHAIR_SSS_CORPUS ok\n";

        const auto weatherConfig = pp::audio::parseWeatherAudioConfig(
            pp::sss::parse(readTextFile(root / "weather.sss")));
        const auto* rain = weatherConfig.findElement("WeatherElementRain");
        const auto* snow = weatherConfig.findElement("WeatherElementSnow");
        check(weatherConfig.thunder.size() >= 2, "corpus weather.sss has >=2 thunder entries");
        check(rain != nullptr, "corpus weather.sss has WeatherElementRain");
        if (rain) {
            check(rain->loopSoundStem == "rain", "corpus rain loopSoundStem == rain");
            check(rain->loopMinVolumeMb == -2000, "corpus rain loopMinVolumeMb == -2000");
            check(rain->minElements == 80 && rain->maxElements == 240,
                  "corpus rain elements 80..240");
            check(rain->hasThunder && rain->isWet, "corpus rain hasThunder & isWet");
            if (!waveRoot.empty()) {
                check(bank.findClip(rain->loopSoundStem) != nullptr,
                      "corpus AudioBank contains rain loop WAV");
            }
        }
        check(snow != nullptr, "corpus weather.sss has WeatherElementSnow");
        if (snow) {
            check(snow->voiceClass == "snow", "corpus snow voiceClass == snow");
            check(snow->loopSoundStem.empty(), "corpus snow has no LoopSound");
            check(!snow->hasThunder && !snow->isWet, "corpus snow !hasThunder & !isWet");
        }
        if (!waveRoot.empty()) {
            for (const auto& t : weatherConfig.thunder) {
                check(bank.findClip(t.soundStem) != nullptr,
                      "corpus AudioBank contains weather.sss thunder WAV");
            }
        }
        std::cout << "WEATHER_SSS_CORPUS thunder=" << weatherConfig.thunder.size()
                  << " elements=" << weatherConfig.elements.size() << "\n";

        pp::audio::ScriptAudioConfig scriptCfg;
        const auto equipPath = root / "Equip.sss";
        if (std::filesystem::is_regular_file(equipPath)) {
            const auto equipDoc = pp::sss::parse(readTextFile(equipPath));
            scriptCfg.equip = pp::audio::parseEquipAudio(equipDoc);
            bool callBoxRangeVerified = false;
            for (const auto& obj : equipDoc.objects()) {
                if (obj.name == "CallBox") {
                    for (const auto& field : obj.fields) {
                        if (field.key == "Range") {
                            if (const auto* intVal = std::get_if<std::int64_t>(&field.value)) {
                                callBoxRangeVerified =
                                    (static_cast<float>(*intVal) ==
                                     pp::hud::kCallBoxDefaultRangeMeters);
                            } else if (const auto* dblVal = std::get_if<double>(&field.value)) {
                                callBoxRangeVerified =
                                    near(static_cast<float>(*dblVal),
                                         pp::hud::kCallBoxDefaultRangeMeters,
                                         1e-3f);
                            }
                        }
                    }
                }
            }
            check(callBoxRangeVerified,
                  "corpus Equip.sss CallBox Range matches kCallBoxDefaultRangeMeters (100.0f)");
        }
        const auto dinoPath = root / "Dinosaurs.sss";
        if (std::filesystem::is_regular_file(dinoPath)) {
            scriptCfg.dinos = pp::audio::parseDinoAudio(
                pp::sss::parse(readTextFile(dinoPath)));
        }
        pp::audio::AudioCueTable scriptCues;
        const std::size_t boundCount = pp::audio::bindScriptAudioCues(scriptCues, scriptCfg);
        const auto refs = scriptCfg.allReferencedStems();
        std::size_t missingCount = 0;
        if (!waveRoot.empty()) {
            const auto missing = pp::audio::findMissingScriptAudioStems(scriptCfg, bank);
            missingCount = missing.size();
            for (const auto& stem : missing) {
                std::cerr << "SCRIPT_AUDIO MISSING WAV: " << stem << "\n";
            }
        }
        std::cout << "SCRIPT_AUDIO_CORPUS equip=" << scriptCfg.equip.size()
                  << " dinos=" << scriptCfg.dinos.size()
                  << " cues=" << boundCount
                  << " refs=" << refs.size()
                  << " missing=" << missingCount << "\n";
        check(!scriptCfg.dinos.empty() && boundCount > 0 && !refs.empty(),
              "corpus Dinosaurs.sss produced non-empty script audio bindings");
        check(missingCount == 0,
              "all script_audio referenced WAV stems exist in corpus AudioBank");

        const auto projPath = root / "Projectiles.sss";
        if (std::filesystem::is_regular_file(projPath)) {
            scriptCfg.projectileCollisions = pp::audio::parseProjectileCollisionAudio(
                pp::sss::parse(readTextFile(projPath)));
            pp::audio::AudioCueTable projCues;
            const std::size_t projBound = pp::audio::bindProjectileCollisionCues(
                projCues, scriptCfg.projectileCollisions);
            const auto projRefs = scriptCfg.allProjectileStems();
            std::size_t projMissing = 0;
            if (!waveRoot.empty()) {
                projMissing = pp::audio::findMissingProjectileStems(scriptCfg, bank).size();
            }
            const auto* bullet = scriptCfg.findProjectileCollision("ProjBullet");
            const auto* arrow = scriptCfg.findProjectileCollision("ProjArrow");
            check(bullet != nullptr && bullet->stemsByMaterial.size() == 6,
                  "corpus Projectiles.sss ProjBullet has 6 materials");
            check(arrow != nullptr && arrow->stemsByMaterial.size() == 6,
                  "corpus Projectiles.sss ProjArrow has 6 materials");
            check(projBound == 22,
                  "corpus Projectiles.sss binds 22 impact cue entries (11 bullet + 11 arrow)");
            std::cout << "PROJECTILE_AUDIO_CORPUS schemes="
                      << scriptCfg.projectileCollisions.size()
                      << " cues=" << projBound
                      << " refs=" << projRefs.size()
                      << " missing=" << projMissing << "\n";

            // SoundScene integration check against corpus bank + Dinosaurs.sss.
            if (!bank.clips().empty()) {
                using namespace pp::audio;
                AudioCueTable sceneCues;
                sceneCues.populateDefaultsFromBank(bank);
                bindScriptAudioCues(sceneCues, scriptCfg);
                SoftwareAudioMixer sceneMixer(44100);
                ListenerState sceneListener{};
                SpatialSoundParams sceneParams{};
                sceneParams.position = {4.0f, 0.0f, 6.0f};
                auto dinoStep = playDinoCue(sceneMixer,
                                            bank,
                                            sceneCues,
                                            "T-Rex",
                                            DinoCueKind::Foot,
                                            sceneListener,
                                            sceneParams);
                check(dinoStep.ok(), "corpus playDinoCue(T-Rex, Foot) plays valid clip");
                ScheduledSoundQueue deathQ;
                pp::hud::AreaLimitations quietArea{};
                quietArea.valid = true;
                quietArea.soundPct = 50.0f;
                deathQ.scheduleDinoDeathDrop(
                    scriptCfg,
                    "TRex",
                    applyAreaSoundLimitation(sceneParams, quietArea));
                auto fired = deathQ.tick(10.0, sceneMixer, bank, sceneCues, sceneListener);
                check(fired.size() == 1 && fired[0].ok(),
                      "corpus ScheduledSoundQueue death-drop fires valid clip");
                std::cout << "SOUND_SCENE_CORPUS step=" << dinoStep.stem
                          << " deathdrop=" << fired[0].stem << "\n";
            }

            // Unified SoundRuntime corpus smoke test.
            {
                using namespace pp::audio;
                SoftwareAudioMixer rtMixer(44100);
                SoundRuntime runtime(rtMixer);
                std::vector<std::string> rtErrs;
                const bool rtLoaded = runtime.loadCorpus(waveRoot, sssRoot, &rtErrs);
                check(rtLoaded && rtErrs.empty(), "SoundRuntime::loadCorpus succeeds on corpus");
                check(runtime.bank().stats().fileCount == 118,
                      "SoundRuntime loads 118 corpus WAVs");
                check(runtime.boundScriptCues() > 0 && runtime.boundProjectileCues() > 0,
                      "SoundRuntime binds script and projectile cues");

                pp::hud::HudSnapshot s0{};
                s0.viewerYawDeg = 0.0f;
                s0.weapon.name = "Rifle";
                s0.weapon.ammoInMag = 5;
                s0.areaLimitations = {true, 100.0f, 100.0f, 60.0f};
                HudAudioTriggers tr{};
                tr.footstep = true;
                auto r0 = runtime.update(s0, 0.016, tr);
                check(!r0.empty(), "SoundRuntime::update emits corpus footstep");

                pp::hud::HudSnapshot s1 = s0;
                s1.weapon.ammoInMag = 4;
                auto r1 = runtime.update(s1, 0.016);
                check(!r1.empty(), "SoundRuntime::update emits corpus shot");

                runtime.setWeather("WeatherElementRain", 120.0f);
                auto thunder = runtime.triggerThunder(0.8f);
                check(thunder.ok(), "SoundRuntime::triggerThunder plays corpus clip");

                SpatialSoundParams dp{};
                dp.position = {12.0f, 0.0f, 8.0f};
                runtime.scheduleDinoDeathDrop("TRex", dp);
                auto afterDeath = runtime.update(s1, 10.0);
                check(!afterDeath.empty(), "SoundRuntime fires scheduled death-drop");

                // Ambient map emitter smoke check using corpus rain loop.
                AmbientEmitter em{};
                em.id = "camp_rain";
                em.cueOrStem = "rain";
                em.params.position = {2.0f, 0.0f, 0.0f};
                em.params.minDistance = 2.0f;
                em.params.maxDistance = 60.0f;
                em.params.baseGain = 0.5f;
                em.params.loop = true;
                check(runtime.addEmitter(em), "corpus SoundRuntime accepts rain emitter");
                auto emRes = runtime.update(s1, 0.05, {}, 0.0f, &rtMixer);
                check(!emRes.empty() && emRes[0].ok() && emRes[0].stem == "rain",
                      "corpus rain emitter starts when in range");
                const std::string showTxt = runtime.formatSoundStatus();
                const std::string emTxt = runtime.formatSoundEmitters();
                check(showTxt.find("SOUND SHOW") == 0 &&
                          showTxt.find("wx=WeatherElementRain") != std::string::npos &&
                          showTxt.find("wx_gain=") != std::string::npos &&
                          showTxt.find("cb_loop=0") != std::string::npos &&
                          showTxt.find("cb_gain=0.0") != std::string::npos &&
                          emTxt.find("id=camp_rain") != std::string::npos,
                      "corpus formatSoundStatus/formatSoundEmitters include expected fields");

                // Live ducking + AreaLimitations soundPct propagate to active weather loop.
                s1.areaLimitations.valid = true;
                s1.areaLimitations.soundPct = 50.0f;
                runtime.buses().setBusGain(AudioBus::Ambient, 0.5f);
                runtime.update(s1, 0.016, {}, 0.0f, &rtMixer);
                check(near(runtime.weather().currentGainScale(), 0.25f, 1e-3f),
                      "corpus SoundRuntime scales active weather loop by Ambient bus * area soundPct");

                // External backend stop prunes stale weather loop handle cleanly.
                const VoiceHandle wxLoop = runtime.weather().loopVoice();
                check(wxLoop != kInvalidVoice && rtMixer.isPlaying(wxLoop),
                      "corpus weather loop voice is active before external stop");
                rtMixer.stop(wxLoop);
                runtime.update(s1, 0.016, {}, 0.0f, &rtMixer);
                check(runtime.weather().loopVoice() == kInvalidVoice &&
                          runtime.weather().activeElementName().empty() &&
                          near(runtime.weather().effectiveLoopGain(), 0.0f, 1e-4f),
                      "corpus SoundRuntime prunes stale weather loop handle after external stop");

                // ambisounds 0 stops the active weather loop and suppresses thunder/setWeather.
                check(runtime.setWeather("WeatherElementRain", 120.0f),
                      "corpus weather loop restarts before ambisounds 0 check");
                std::string ambiMsg;
                check(runtime.executeConsoleCommand("ambisounds 0", &ambiMsg) &&
                          runtime.weather().loopVoice() == kInvalidVoice &&
                          !runtime.setWeather("WeatherElementRain", 120.0f) &&
                          !runtime.triggerThunder(0.8f).ok(),
                      "corpus ambisounds 0 stops weather loop and suppresses weather playback");

                const auto& st = runtime.stats();
                std::cout << "SOUND_RUNTIME_CORPUS wavs=" << runtime.bank().stats().fileCount
                          << " script_cues=" << runtime.boundScriptCues()
                          << " proj_cues=" << runtime.boundProjectileCues()
                          << " hud_ev=" << st.dispatchedHudEvents
                          << " sched_ev=" << st.firedScheduledEvents
                          << " em_plays=" << st.emitterPlays
                          << " thunder=" << st.playedThunder << "\n";
            }
        }
    }

    if (!texRoot.empty()) {
        pp::hud::HudSpriteCatalog catalog;
        std::vector<std::string> stxErrors;
        const bool catOk = catalog.loadDirectory(texRoot, &stxErrors);
        if (!catOk) {
            for (const auto& e : stxErrors) std::cerr << "STX ERR: " << e << "\n";
        }
        const std::vector<const char*> required = {
            "hud_compass", "tsu", "tsu_map", "tsu_compass", "tsu_beam", "tsu_key",
            "binoculars", "scope", "thermal", "thermal_optics",
            "tsu_blip_dino", "tsu_blip_goal", "tsu_blip_item", "tsu_blip_player",
            "crosshair_indicator", "crosshair_indicator_ring",
            "crosshair_reticle_cross", "crosshair_reticle_green", "crosshair_reticle_red",
            "hud_bar_empty", "hud_bar_full", "hud_bar_solid_empty", "hud_bar_solid_full",
            "hud_icon_health", "hud_icon_bullet", "hud_icon_shell", "hud_icon_tranq",
            "hud_icon_battery", "cover_scent", "binoculars",
            "hud_icon_0", "hud_icon_1", "hud_icon_2", "hud_icon_3", "hud_icon_4",
            "hud_icon_5", "hud_icon_6", "hud_icon_7", "hud_icon_8", "hud_icon_9",
        };
        std::size_t missing = 0;
        for (const char* req : required) {
            const auto* meta = catalog.find(req);
            if (!meta || meta->width == 0 || meta->height == 0) {
                std::cerr << "MISSING/INVALID STX STEM: " << req << "\n";
                ++missing;
            }
        }
        pp::hud::BitmapFontMetrics digitFont{};
        const bool fontOk = catalog.deriveDigitFontMetrics(digitFont, 1.0f);
        const auto* tsuMeta = catalog.find("tsu");
        const auto* compassMeta = catalog.find("hud_compass");
        const auto* crossMeta = catalog.find("crosshair_reticle_cross");
        std::cout << "HUD_STX_CORPUS catalog=" << catalog.size()
                  << " required=" << required.size()
                  << " missing=" << missing
                  << " digit=" << digitFont.glyphWidth << "x" << digitFont.glyphHeight;
        if (tsuMeta) std::cout << " tsu=" << tsuMeta->width << "x" << tsuMeta->height;
        if (compassMeta) std::cout << " compass=" << compassMeta->width << "x" << compassMeta->height;
        if (crossMeta) std::cout << " reticle=" << crossMeta->width << "x" << crossMeta->height;
        std::cout << "\n";
        check(missing == 0 && fontOk,
              "all required HUD/reticle/radar/digit STX metadata loaded with valid dimensions");

        // Verify HudRuntime::loadCatalog preserves readable text metrics instead
        // of overwriting config().font with 64x64 hud_icon_0..9 digit sprite sizes.
        {
            pp::hud::HudRuntime corpusHud;
            check(corpusHud.loadCatalog(texRoot, nullptr),
                  "HudRuntime::loadCatalog succeeds on corpus STX directory");
            check(near(corpusHud.config().font.glyphWidth, 10.0f) &&
                      near(corpusHud.config().font.glyphHeight, 16.0f) &&
                      near(corpusHud.config().font.advanceX, 9.0f),
                  "HudRuntime::loadCatalog preserves readable text metrics after loading 64x64 digits");
            pp::hud::HudSnapshot posSnap{};
            posSnap.vitals.health = 100.0f;
            posSnap.vitals.maxHealth = 100.0f;
            posSnap.weapon.name = "rifle";
            posSnap.weapon.ammoInMag = 8;
            posSnap.weapon.ammoReserve = 24;
            posSnap.showHudTime = true;
            posSnap.missionTimeSeconds = 125.0f;
            posSnap.areaLimitations.valid = true;
            posSnap.areaLimitations.visionPct = 100.0f;
            posSnap.areaLimitations.scentPct = 100.0f;
            posSnap.areaLimitations.soundPct = 100.0f;
            const auto posFrame = corpusHud.update(posSnap, 1.0 / 60.0);
            for (const auto& t : posFrame.mergedTexts) {
                if (t.id == "hud_ammo_text") {
                    check(t.x > 800.0f && t.x < 1024.0f,
                          "corpus hud_ammo_text remains right-aligned on-screen");
                } else if (t.id == "hud_area_limits") {
                    check(t.x > 0.0f && t.x < 600.0f,
                          "corpus hud_area_limits remains centered on-screen");
                }
            }
        }

        pp::hud::BitmapFontAtlas digitAtlas("digits");
        const std::size_t digitCount = digitAtlas.populateDigitsFromCatalog(catalog, 0.5f);
        check(digitCount == 10, "digit atlas populates all 10 hud_icon_0..9 glyphs from corpus");
        const auto* zeroGlyph = digitAtlas.findGlyph('0');
        check(zeroGlyph && zeroGlyph->textureStem == "hud_icon_0" &&
                  near(zeroGlyph->width, digitFont.glyphWidth * 0.5f),
              "digit atlas glyph '0' matches half-scale corpus dimensions");
        pp::hud::TextBoxStyle style{};
        style.alignH = pp::hud::TextAlignH::Right;
        style.wordWrap = false;
        const auto box = digitAtlas.layoutSpriteTextBox("204", {0.0f, 0.0f, 200.0f, 64.0f}, style);
        check(box.spriteCommands.size() == 3 &&
                  box.spriteCommands[0].textureStem == "hud_icon_2" &&
                  box.spriteCommands[1].textureStem == "hud_icon_0" &&
                  box.spriteCommands[2].textureStem == "hud_icon_4",
              "corpus digit atlas lays out sprite commands for '204'");
    }

    if (!waveRoot.empty() && !sssRoot.empty() && !texRoot.empty()) {
        pp::audio::SoftwareAudioMixer mixer(44100);
        pp::audio::AudioHudSession session(mixer);
        std::vector<std::string> sessionErrors;
        const bool loaded = session.loadCorpus(waveRoot, sssRoot, texRoot, &sessionErrors);
        check(loaded, "AudioHudSession::loadCorpus loads waves, scripts, and STX corpus");
        std::string msg;
        check(session.executeConsoleCommand("callbox on", &msg), "session callbox on");
        check(session.executeConsoleCommand("callbox use", &msg), "session callbox use");
        pp::hud::HudSnapshot snap{};
        snap.viewerX = 10.0f;
        snap.viewerZ = 20.0f;
        snap.viewerYawDeg = 90.0f;
        snap.weapon.name = "Shotgun";
        snap.weapon.ammoInMag = 4;
        snap.weapon.ammoReserve = 12;
        pp::audio::HudAudioTriggers triggers{};
        triggers.footstep = true;
        const auto res = session.step(snap, 0.1, {}, triggers, 1.7f, &mixer);
        check(!res.hudFrame.mergedSprites.empty(), "corpus session emits merged HUD sprites");
        check(session.stats().stepCalls == 1 && session.stats().forwardedCallBoxEvents > 0,
              "corpus session forwards callbox audio events");
        check(session.sound().boundPlayerCues() == 12,
              "corpus session binds all 12 authentic PlayerSounds stems");
        check(session.sound().boundWeaponCues() == 21,
              "corpus session binds all 21 authentic WeaponSounds stems");
        check(session.sound().boundWorldUiCues() == 34,
              "corpus session binds all 34 authentic World/Ambient/UI/Hazard stems");
        check(session.sound().boundResidualCues() == 7,
              "corpus session binds all 7 residual CallBox/Weather/Dino stems");
        const auto cov = session.sound().auditCueCoverage();
        if (!cov.allClipsBound()) {
            std::cerr << "UNBOUND_CORPUS_STEMS (" << cov.unboundStems.size() << "):";
            for (const auto& s : cov.unboundStems) std::cerr << " " << s;
            std::cerr << "\n";
        }
        check(cov.totalClips == 118 && cov.boundClips == 118 && cov.allClipsBound(),
              "corpus SoundRuntime binds 118/118 WAV stems");
        {
            const pp::audio::SpatialSoundParams p{};
            auto& snd = session.sound();
            const auto cbSw = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kCallBoxCueSwitch, snd.listener(), p);
            const auto cbLp = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kCallBoxCueLoop, snd.listener(), p);
            const auto wRain = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeatherCueRain, snd.listener(), p);
            const auto wTh1 = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeatherCueThunder, snd.listener(), p);
            const auto wTh2 = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeatherCueThunder, snd.listener(), p);
            const auto dDrop = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kDinoCueDeathDrop, snd.listener(), p);
            const auto qOld = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kDinoCueQuetzalLegacy, snd.listener(), p);
            check(cbSw.ok() && cbSw.stem == "callbox-changecall-switch" &&
                      cbLp.ok() && cbLp.stem == "callbox-loop" &&
                      wRain.ok() && wRain.stem == "rain" &&
                      wTh1.ok() && wTh1.stem == "thunder01" &&
                      wTh2.ok() && wTh2.stem == "thunder02" &&
                      dDrop.ok() && dDrop.stem == "dyno-death-drop" &&
                      qOld.ok() && qOld.stem == "as-quetzalcoatlus-roar3old",
                  "corpus residual CallBox/Weather/Dino cues resolve cleanly");
        }
        // Verify authentic world/ambient/UI/hazard cue bindings resolve to corpus WAVs.
        {
            const pp::audio::SpatialSoundParams p{};
            auto& snd = session.sound();
            const auto v1 = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWorldCueVortex, snd.listener(), p);
            const auto v2 = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWorldCueVortex, snd.listener(), p);
            const auto swamp = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kAmbientCueSwamp, snd.listener(), p);
            const auto lava = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kAmbientCueLava, snd.listener(), p);
            const auto tsuOn = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kUiCueTsuOn, snd.listener(), p);
            const auto quicksand = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kPlayerCueQuicksand, snd.listener(), p);
            check(v1.ok() && v1.stem == "vortex1" &&
                      v2.ok() && v2.stem == "vortex2" &&
                      swamp.ok() && swamp.stem == "swamp" &&
                      lava.ok() && lava.stem == "lava" &&
                      tsuOn.ok() && tsuOn.stem == "tsu-on" &&
                      quicksand.ok() && quicksand.stem == "player-in-quicksand",
                  "corpus world/ambient/ui/hazard cues resolve to authentic WAV stems");
            snd.backend().stopAll();
        }
        // Verify authentic ws-* weapon cue bindings resolve to corpus WAVs.
        {
            const pp::audio::SpatialSoundParams p{};
            auto& snd = session.sound();
            const auto rgLoop = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeaponCueRailgunLoop, snd.listener(), p);
            const auto srLoop = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeaponCueShrinkrayLoop, snd.listener(), p);
            const auto mineBeep = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeaponCueMineBeep, snd.listener(), p);
            const auto sonic = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeaponCueSonicFire, snd.listener(), p);
            const auto erod = pp::audio::playCueAt(
                snd.backend(), snd.bank(), snd.cues(),
                pp::audio::kWeaponCueElectronRodFire, snd.listener(), p);
            check(rgLoop.ok() && rgLoop.stem == "ws-railgun-loop" &&
                      srLoop.ok() && srLoop.stem == "ws-shrinkray-hum-loop" &&
                      mineBeep.ok() && mineBeep.stem == "ws-mine-beep" &&
                      sonic.ok() && sonic.stem == "ws-sonic-fire" &&
                      erod.ok() && erod.stem == "ws-electron-rod",
                  "corpus weapon:* cues resolve to authentic ws-*.wav stems");
            snd.backend().stopAll();
        }
        // Verify mud/stone footsteps, player pain damage edge, and bone crunch resolve to corpus WAVs.
        pp::audio::HudAudioTriggers mudTr{};
        mudTr.footstep = true;
        mudTr.footstepSurface = pp::audio::FootstepSurface::Mud;
        const auto mudRes = session.step(snap, 0.1, {}, mudTr, 1.7f, &mixer);
        check(mudRes.soundEvents.size() == 1 && mudRes.soundEvents[0].ok() &&
                  mudRes.soundEvents[0].stem == "footstep-mud01",
              "corpus mud footstep plays footstep-mud01");
        pp::hud::HudSnapshot hurtSnap = snap;
        hurtSnap.vitals.health = 75.0f;
        pp::audio::HudAudioTriggers hurtTr{};
        hurtTr.footstep = true;
        hurtTr.footstepSurface = pp::audio::FootstepSurface::Stone;
        hurtTr.boneCrunch = true;
        const auto hurtRes = session.step(hurtSnap, 0.1, {}, hurtTr, 1.7f, &mixer);
        check(hurtRes.soundEvents.size() == 3 &&
                  hurtRes.soundEvents[0].stem == "player-pain01" &&
                  hurtRes.soundEvents[1].stem == "footstep-stone01" &&
                  hurtRes.soundEvents[2].stem == "bone crunch",
              "corpus damage/stone/boneCrunch resolve to authentic PlayerSounds WAVs");
        std::cout << "AUDIO_HUD_SESSION_CORPUS sprites=" << res.hudFrame.mergedSprites.size()
                  << " texts=" << res.hudFrame.mergedTexts.size()
                  << " soundEvents=" << res.soundEvents.size()
                  << " callBoxEvents=" << res.callBoxSoundEvents.size()
                  << " playerCues=" << session.sound().boundPlayerCues()
                  << " weaponCues=" << session.sound().boundWeaponCues()
                  << " worldUiCues=" << session.sound().boundWorldUiCues()
                  << " residualCues=" << session.sound().boundResidualCues()
                  << " cov=" << cov.boundClips << "/" << cov.totalClips
                  << " missingCueStems=" << cov.missingCueStems.size() << "\n";

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        // End-to-end corpus integration: load real WAV/SSS/STX corpus into
        // LiveAudioHudIntegration, upload all corpus STX textures into
        // HudD3D11Overlay on a WARP device, run a live FieldTickResult frame,
        // and verify textured HUD overlay draw + non-zero pixel readback.
        {
            pp::audio::LiveAudioHudConfig liveCfg{};
            liveCfg.useWasapiIfAvailable = false;
            liveCfg.viewportWidth = 256.0f;
            liveCfg.viewportHeight = 256.0f;
            pp::audio::LiveAudioHudIntegration live(liveCfg);
            std::vector<std::string> liveErrors;
            check(live.loadCorpus(waveRoot, sssRoot, texRoot, &liveErrors),
                  "corpus LiveAudioHudIntegration::loadCorpus succeeded");

            pp::d3d11::ComRef<ID3D11Device> device;
            pp::d3d11::ComRef<ID3D11DeviceContext> context;
            D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_9_1;
            const HRESULT devHr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0u, nullptr, 0u,
                D3D11_SDK_VERSION, device.put(), &featureLevel, context.put());
            check(SUCCEEDED(devHr) && device && context,
                  "corpus WARP D3D11 device created for STX upload");
            if (SUCCEEDED(devHr) && device && context) {
                pp::d3d11::D3D11Renderer renderer;
                check(SUCCEEDED(renderer.initialize(device.get(), context.get())),
                      "corpus D3D11Renderer initialized on WARP");

                pp::hud::HudD3D11Overlay overlay;
                check(SUCCEEDED(overlay.initialize(device.get())),
                      "corpus HudD3D11Overlay initialized on WARP");

                std::vector<std::string> stxErrors;
                const std::size_t uploaded = overlay.loadStexDirectory(texRoot, &stxErrors);
                check(uploaded >= 300u && stxErrors.empty(),
                      "corpus HudD3D11Overlay::loadStexDirectory uploads STX textures cleanly");
                check(overlay.hasTexture("tsu") &&
                          overlay.hasTexture("hud_compass") &&
                          overlay.hasTexture("hud_icon_0"),
                      "corpus STX cache contains tsu, hud_compass, and hud_icon_0");

                pp::FieldTickResult tick{};
                tick.walk.cameraPose.eye = {5.0f, 1.8f, 10.0f};
                tick.walk.footPosition = {5.0f, 0.0f, 10.0f};
                tick.walk.flyPose.yaw = 0.785398f;
                tick.ammoInMagazine = 4u;
                tick.magazineCapacity = 6u;
                tick.reserveAmmo = 18u;
                tick.sim.aiming = true;
                tick.sim.playerHealth = 1500.0f;
                tick.sim.hurtFlash.active = true;
                tick.sim.hurtFlash.alpha = 0.5f;
                tick.sim.nightVisionActive = true;

                pp::FieldActorSyncState actor{};
                actor.actorId = 7u;
                actor.actorName = "Raptor";
                actor.position = {20.0f, 0.0f, 35.0f};

                pp::audio::LiveAudioHudFrameInputs in{};
                in.weaponName = "Shotgun";
                in.callboxActive = true;
                in.callboxText = "Raptor";
                in.nightVisionActive = true;
                in.extraTriggers.footstep = true;

                const auto frame = live.updateFromFieldTick(tick, {actor}, in);
                check(!frame.overlay.quads.empty(),
                      "corpus LiveAudioHudIntegration emits non-empty HUD overlay");
                check(live.stats().framesProcessed == 1u &&
                          live.stats().listenerUpdates == 1u &&
                          live.stats().overlayQuadsEmitted == frame.overlay.quads.size(),
                      "corpus LiveAudioHudIntegration stats recorded");

                D3D11_TEXTURE2D_DESC rtDesc{};
                rtDesc.Width = 256u;
                rtDesc.Height = 256u;
                rtDesc.MipLevels = 1u;
                rtDesc.ArraySize = 1u;
                rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                rtDesc.SampleDesc.Count = 1u;
                rtDesc.Usage = D3D11_USAGE_DEFAULT;
                rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

                pp::d3d11::ComRef<ID3D11Texture2D> rtTex;
                pp::d3d11::ComRef<ID3D11RenderTargetView> rtv;
                check(SUCCEEDED(device->CreateTexture2D(&rtDesc, nullptr, rtTex.put())) &&
                          SUCCEEDED(device->CreateRenderTargetView(rtTex.get(), nullptr, rtv.put())),
                      "corpus offscreen 256x256 RGBA8 RTV created");

                const float clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                context->ClearRenderTargetView(rtv.get(), clearColor);

                pp::d3d11::OffscreenPassTarget target{};
                target.colorTarget = rtv.get();
                target.viewport = {0.0f, 0.0f, 256.0f, 256.0f, 0.0f, 1.0f};

                const HRESULT drawHr = overlay.draw(renderer, target, frame.overlay);
                check(SUCCEEDED(drawHr),
                      "corpus HudD3D11Overlay::draw succeeded with real STX SRVs");
                check(overlay.lastTexturedQuadCount() > 0u &&
                          overlay.lastSubmittedQuadCount() + overlay.lastSkippedQuadCount() == frame.overlay.quads.size(),
                      "corpus HudD3D11Overlay rendered real textured STX HUD quads");

                D3D11_TEXTURE2D_DESC stageDesc = rtDesc;
                stageDesc.Usage = D3D11_USAGE_STAGING;
                stageDesc.BindFlags = 0u;
                stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                pp::d3d11::ComRef<ID3D11Texture2D> stageTex;
                if (SUCCEEDED(device->CreateTexture2D(&stageDesc, nullptr, stageTex.put()))) {
                    context->CopyResource(stageTex.get(), rtTex.get());
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    if (SUCCEEDED(context->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                        std::size_t litPixels = 0u;
                        const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
                        for (std::uint32_t y = 0; y < 256u; ++y) {
                            const auto* row = base + y * mapped.RowPitch;
                            for (std::uint32_t x = 0; x < 256u; ++x) {
                                if (row[x * 4u + 0u] > 0u ||
                                    row[x * 4u + 1u] > 0u ||
                                    row[x * 4u + 2u] > 0u) {
                                    ++litPixels;
                                }
                            }
                        }
                        context->Unmap(stageTex.get(), 0u);
                        check(litPixels > 500u,
                              "corpus WARP HUD overlay produced non-zero rendered pixels");
                        std::cout << "HUD_D3D11_CORPUS uploaded=" << uploaded
                                  << " stxErrors=" << stxErrors.size()
                                  << " quads=" << overlay.lastSubmittedQuadCount()
                                  << " texturedQuads=" << overlay.lastTexturedQuadCount()
                                  << " drawCalls=" << overlay.lastDrawCallCount()
                                  << " litPixels=" << litPixels << "\n";
                    }
                }
            }
        }
#endif
    }
}

#endif // !PP_AUDIO_WASAPI_SMOKE_ONLY

} // namespace

#if defined(PP_AUDIO_WASAPI_SMOKE_ONLY)

void testWasapiSmoke(bool probeDevice) {
    check(pp::audio::WasapiAudioBackend::isCompiledIn(),
          "WASAPI backend should be compiled in for PreyAudioWasapiSmoke");
    pp::audio::WasapiAudioBackend backend(44100);
    check(backend.outputSampleRate() == 44100, "WASAPI smoke default sample rate");
    check(!backend.isInitialized(), "WASAPI smoke starts uninitialized");
    check(!backend.renderPumpActive(), "WASAPI smoke pump inactive before init");
    check(backend.bufferFrameCount() == 0, "WASAPI smoke buffer frames zero before init");
    check(backend.activeVoiceCount() == 0, "WASAPI smoke zero active voices");
    check(!backend.updateVoiceParams(pp::audio::kInvalidVoice, pp::audio::SpatialSoundParams{}),
          "WASAPI smoke updateVoiceParams(kInvalidVoice) returns false");
    check(!backend.statusMessage().empty(), "WASAPI smoke status message non-empty");

    auto created = pp::audio::createAudioBackend(pp::audio::AudioBackendKind::Wasapi, 48000);
    check(created != nullptr && created->outputSampleRate() == 48000,
          "createAudioBackend(Wasapi) works when linked with PP_AUDIO_ENABLE_WASAPI=1");

    if (probeDevice) {
        const bool ok = backend.initialize();
        std::cout << "WASAPI_PROBE initialized=" << (ok ? 1 : 0)
                  << " status=" << backend.statusMessage() << "\n";
        check(!backend.statusMessage().empty(), "WASAPI probe status populated");
    }
    backend.shutdown();
    check(!backend.isInitialized(), "WASAPI smoke shutdown leaves backend uninitialized");
}

int main(int argc, char** argv) {
    bool probeDevice = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--probe") {
            probeDevice = true;
        }
    }
    testWasapiSmoke(probeDevice);
    if (gFailures != 0) {
        std::cerr << "AUDIO_HUD_WASAPI_SMOKE failed=" << gFailures << "\n";
        return 1;
    }
    std::cout << "AUDIO_HUD_WASAPI_SMOKE passed\n";
    return 0;
}

#else

void testHudAudioBridge() {
    using namespace pp::audio;
    using namespace pp::hud;

    HudSnapshot snap{};
    snap.viewerX = 10.0f;
    snap.viewerZ = 20.0f;
    snap.viewerYawDeg = 0.0f;
    ListenerState north = computeListenerFromHud(snap, 1.7f);
    check(near(north.position.x, 10.0f) && near(north.position.y, 1.7f) &&
              near(north.position.z, 20.0f),
          "computeListenerFromHud position");
    check(near(north.forward.x, 0.0f) && near(north.forward.z, 1.0f),
          "computeListenerFromHud North forward is +Z");
    check(near(north.right.x, 1.0f) && near(north.right.z, 0.0f),
          "computeListenerFromHud North right is +X");

    snap.viewerYawDeg = 90.0f;
    ListenerState east = computeListenerFromHud(snap);
    check(near(east.forward.x, 1.0f) && near(east.forward.z, 0.0f),
          "computeListenerFromHud East forward is +X");
    check(near(east.right.x, 0.0f) && near(east.right.z, -1.0f),
          "computeListenerFromHud East right is -Z");

    snap.viewerYawDeg = 180.0f;
    ListenerState south = computeListenerFromHud(snap);
    check(near(south.forward.x, 0.0f) && near(south.forward.z, -1.0f),
          "computeListenerFromHud South forward is -Z");
    check(near(south.right.x, -1.0f) && near(south.right.z, 0.0f),
          "computeListenerFromHud South right is -X");

    AudioBank bank;
    auto addTone = [&](const char* stem) {
        AudioClip c;
        c.stem = stem;
        c.formatTag = pp::kWaveFormatPcm;
        c.sampleRate = 44100;
        c.pcm.assign(256, 8000);
        bank.addClip(std::move(c));
    };
    addTone("ws-rifle-fire");
    addTone("ws-rifle-reload");
    addTone("ws-noammo");
    addTone("footstep-dirt-1");
    addTone("footstep-water-1");
    addTone("ui-click");

    AudioCueTable cues;
    cues.populateDefaultsFromBank(bank);

    SoftwareAudioMixer mixer(44100);
    HudAudioDispatcher dispatcher;

    // Frame 0: baseline only, no spurious weapon events.
    snap.weapon.slotIndex = 0;
    snap.weapon.ammoInMag = 5;
    snap.weapon.maxMag = 5;
    snap.weapon.reloading = false;
    snap.callboxActive = false;
    auto ev0 = dispatcher.diff(snap);
    check(ev0.empty(), "HudAudioDispatcher baseline emits no spurious events");

    // Frame 1: fire shot (ammo 5 -> 4).
    snap.weapon.ammoInMag = 4;
    auto res1 = dispatcher.dispatch(mixer, bank, cues, snap);
    check(res1.size() == 1 && res1[0].ok() && res1[0].stem == "ws-rifle-fire",
          "HudAudioDispatcher weapon fire plays ws-rifle-fire");

    // Frame 2: switch weapon slot with lower ammo -> must NOT emit WeaponFire.
    snap.weapon.slotIndex = 1;
    snap.weapon.ammoInMag = 2;
    auto ev2 = dispatcher.diff(snap);
    check(ev2.empty(), "HudAudioDispatcher slot switch does not emit WeaponFire");

    // Regression: LiveAudioHudIntegration / FieldTickResult may leave slotIndex == 0
    // when swapping between named weapons (e.g. "[1/2] Rifle" -> "[2/2] Shotgun").
    // Must not emit a false WeaponFire or cock cue.
    {
        HudAudioDispatcher nameSwitchDisp;
        pp::hud::HudSnapshot ws{};
        ws.vitals.health = 100.0f;
        ws.weapon.slotIndex = 0;
        ws.weapon.name = "[1/2] Rifle";
        ws.weapon.ammoInMag = 5;
        ws.weapon.maxMag = 5;
        ws.weapon.reloading = true;
        check(nameSwitchDisp.diff(ws).empty(), "name-switch baseline empty");

        ws.weapon.name = "[2/2] Shotgun";
        ws.weapon.ammoInMag = 2;
        ws.weapon.maxMag = 2;
        ws.weapon.reloading = false;
        const auto evSwitch = nameSwitchDisp.diff(ws);
        check(evSwitch.empty(),
              "HudAudioDispatcher named weapon switch with same slotIndex emits no false fire or cock cue");
    }

    // Frame 3: start reload edge -> emits WeaponReload.
    snap.weapon.reloading = true;
    auto ev3 = dispatcher.diff(snap);
    check(ev3.size() == 1 && ev3[0].category == AudioCueCategory::WeaponReload,
          "HudAudioDispatcher reload edge emits WeaponReload");

    // Frame 4: still reloading -> must NOT re-emit WeaponReload.
    auto ev4 = dispatcher.diff(snap);
    check(ev4.empty(), "HudAudioDispatcher holding reload does not re-emit");

    // Frame 5: dry fire + water footstep + callbox edge.
    snap.weapon.reloading = false;
    snap.callboxActive = true;
    HudAudioTriggers trig{};
    trig.dryFireAttempt = true;
    trig.footstep = true;
    trig.footstepInWater = true;
    auto ev5 = dispatcher.diff(snap, trig);
    check(ev5.size() == 3, "HudAudioDispatcher emits callbox + dryFire + water footstep");
    check(ev5[0].category == AudioCueCategory::UiClick, "HudAudioDispatcher callbox UiClick");
    check(ev5[1].category == AudioCueCategory::WeaponNoAmmo, "HudAudioDispatcher WeaponNoAmmo");
    check(ev5[2].category == AudioCueCategory::FootstepWater, "HudAudioDispatcher FootstepWater");

    // Reset + dirt footstep fallback with empty AudioCueTable.
    dispatcher.reset();
    AudioCueTable emptyCues;
    HudAudioTriggers dirt{};
    dirt.footstep = true;
    dirt.footstepInWater = false;
    auto resFallback = dispatcher.dispatch(mixer, bank, emptyCues, snap, dirt);
    check(resFallback.size() == 1 && resFallback[0].ok() &&
              resFallback[0].stem == "footstep-dirt-1",
          "HudAudioDispatcher falls back to playCategoryAt when cue table is empty");

    // Authentic PrimalPrey.exe PlayerSounds bindings & surface/pain/boneCrunch dispatch.
    AudioBank playerBank;
    const char* kPlayerStems[] = {
        "footstep01",       "footstep02",
        "footstep-water01", "footstep-water02",
        "footstep-mud01",   "footstep-mud02",
        "footstep-stone01", "footstep-stone02",
        "player-pain01",    "player-pain02",    "player-pain03",
        "bone crunch",
    };
    for (const char* stem : kPlayerStems) {
        playerBank.addClip(makeConstClip(stem, 22050, 32, 500));
    }
    AudioCueTable playerCues;
    const std::size_t bound = bindPlayerSoundCues(playerCues, playerBank);
    check(bound == 12, "bindPlayerSoundCues binds all 12 authentic PlayerSounds stems");

    dispatcher.reset();
    HudSnapshot pSnap = snap;
    pSnap.vitals.health = 100.0f;
    (void)dispatcher.diff(pSnap, {}); // baseline

    HudAudioTriggers mudTr{};
    mudTr.footstep = true;
    mudTr.footstepSurface = FootstepSurface::Mud;
    auto mudEv = dispatcher.diff(pSnap, mudTr);
    check(mudEv.size() == 1 && mudEv[0].cueId == kPlayerCueFootMud,
          "HudAudioDispatcher emits player:foot:mud");

    pSnap.vitals.health = 80.0f;
    HudAudioTriggers stoneTr{};
    stoneTr.footstep = true;
    stoneTr.footstepSurface = FootstepSurface::Stone;
    stoneTr.boneCrunch = true;
    auto stoneRes = dispatcher.dispatch(mixer, playerBank, playerCues, pSnap, stoneTr);
    check(stoneRes.size() == 3 &&
              stoneRes[0].ok() && stoneRes[0].stem == "player-pain01" &&
              stoneRes[1].ok() && stoneRes[1].stem == "footstep-stone01" &&
              stoneRes[2].ok() && stoneRes[2].stem == "bone crunch",
          "HudAudioDispatcher dispatches player pain, stone footstep, and bone crunch");

    // Authentic WeaponSounds binding table (PrimalPrey.exe strings_gameplay.txt
    // VAs 0x005F21A8..0x005F464C + corpus ws-*.wav companions).
    AudioBank weaponBank;
    const char* kWeaponStems[] = {
        "ws-electron-rod", "ws-electron-rod-humloop",
        "ws-mine-beep",    "ws-mine-explosion",
        "ws-railgun-fire", "ws-railgun-loop",       "ws-railgun-powerup",
        "ws-rifle-fire01", "ws-rifle-load",         "ws-rifle-cock",
        "ws-shotgun-fire", "ws-shotgun-load",       "ws-shotgun-cock",
        "ws-shrinkray-fire", "ws-shrinkray-hum-loop",
        "ws-sonic-fire",   "ws-stasis-mine",        "ws-stasis-powerup",
        "ws-trank-fire",   "ws-trank_rifle-fire",   "ws-trank-load",
    };
    for (const char* stem : kWeaponStems) {
        weaponBank.addClip(makeConstClip(stem, 22050, 32, 500));
    }
    AudioCueTable weaponCues;
    const std::size_t wBound = bindWeaponSoundCues(weaponCues, weaponBank);
    check(wBound == 21, "bindWeaponSoundCues binds all 21 authentic corpus weapon stems");
    const auto tf1 = playCueAt(mixer, weaponBank, weaponCues, kWeaponCueTrankFire, ListenerState{}, {});
    const auto tf2 = playCueAt(mixer, weaponBank, weaponCues, kWeaponCueTrankFire, ListenerState{}, {});
    check(tf1.ok() && tf1.stem == "ws-trank-fire" && tf2.ok() && tf2.stem == "ws-trank_rifle-fire",
          "weapon:trank:fire cycles between ws-trank-fire and ws-trank_rifle-fire");

    // Per-weapon fire/reload cue mapping (including Tranq Rifle precedence over Rifle).
    check(weaponFireCueForName("Railgun") == kWeaponCueRailgunFire &&
              weaponFireCueForName("SDWRail") == kWeaponCueRailgunFire &&
              weaponFireCueForName("Shotgun") == kWeaponCueShotgunFire &&
              weaponFireCueForName("Shrink Ray") == kWeaponCueShrinkrayFire &&
              weaponFireCueForName("Sonic Cannon") == kWeaponCueSonicFire &&
              weaponFireCueForName("Tranq Rifle") == kWeaponCueTrankFire &&
              weaponFireCueForName("SDWTranqR") == kWeaponCueTrankFire &&
              weaponFireCueForName("ElectronRod") == kWeaponCueElectronRodFire &&
              weaponFireCueForName("Stasis Mine") == kWeaponCueStasisMine &&
              weaponFireCueForName("SDWStasis") == kWeaponCueStasisMine &&
              weaponFireCueForName("Proximity Mine") == kWeaponCueMineBeep &&
              weaponFireCueForName("Hunting Rifle") == kWeaponCueRifleFire &&
              weaponFireCueForName("Unknown") == std::string_view{} &&
              weaponFireCueForName("") == std::string_view{},
          "weaponFireCueForName maps authentic weapon names with Tranq precedence");
    check(weaponReloadCueForName("Shotgun") == kWeaponCueShotgunLoad &&
              weaponReloadCueForName("Tranq Rifle") == kWeaponCueTrankLoad &&
              weaponReloadCueForName("SDWTranqR") == kWeaponCueTrankLoad &&
              weaponReloadCueForName("Foamgun") == kWeaponCueFoamgunLoad &&
              weaponReloadCueForName("Hunting Rifle") == kWeaponCueRifleLoad &&
              weaponReloadCueForName("Railgun") == std::string_view{} &&
              weaponReloadCueForName("") == std::string_view{},
          "weaponReloadCueForName maps authentic weapon names with Tranq precedence");
    check(weaponCockCueForName("Shotgun") == kWeaponCueShotgunCock &&
              weaponCockCueForName("Hunting Rifle") == kWeaponCueRifleCock &&
              weaponCockCueForName("Tranq Rifle") == std::string_view{} &&
              weaponCockCueForName("SDWTranqR") == std::string_view{} &&
              weaponCockCueForName("Railgun") == std::string_view{} &&
              weaponCockCueForName("") == std::string_view{},
          "weaponCockCueForName maps rifle/shotgun with Tranq precedence");
    check(weaponPowerupCueForName("Railgun") == kWeaponCueRailgunPowerup &&
              weaponPowerupCueForName("SDWRail") == kWeaponCueRailgunPowerup &&
              weaponPowerupCueForName("Stasis Mine") == kWeaponCueStasisPowerup &&
              weaponPowerupCueForName("SDWStasis") == kWeaponCueStasisPowerup &&
              weaponPowerupCueForName("Shotgun") == std::string_view{} &&
              weaponPowerupCueForName("") == std::string_view{},
          "weaponPowerupCueForName maps Railgun and Stasis power-up cues");

    // HudAudioDispatcher routes weapon-specific fire/reload/cock/powerup cues and lethal death cue.
    {
        AudioBank fullBank = weaponBank;
        fullBank.addClip(makeConstClip("player-death", 22050, 32, 500));
        AudioCueTable fullCues = weaponCues;
        bindWorldAndUiSoundCues(fullCues, fullBank);

        HudAudioDispatcher wDisp;
        pp::hud::HudSnapshot wSnap{};
        wSnap.vitals.health = 100.0f;
        wSnap.weapon.slotIndex = 0;
        wSnap.weapon.name = "Shotgun";
        wSnap.weapon.ammoInMag = 6;
        (void)wDisp.diff(wSnap);

        wSnap.weapon.ammoInMag = 5;
        auto fireRes = wDisp.dispatch(mixer, fullBank, fullCues, wSnap);
        check(fireRes.size() == 1 && fireRes[0].ok() && fireRes[0].stem == "ws-shotgun-fire",
              "HudAudioDispatcher dispatches weapon-specific Shotgun fire cue");

        wSnap.weapon.reloading = true;
        auto reloadRes = wDisp.dispatch(mixer, fullBank, fullCues, wSnap);
        check(reloadRes.size() == 1 && reloadRes[0].ok() && reloadRes[0].stem == "ws-shotgun-load",
              "HudAudioDispatcher dispatches weapon-specific Shotgun reload cue");

        wSnap.weapon.reloading = false;
        auto cockEv = wDisp.diff(wSnap);
        check(cockEv.size() == 1 && cockEv[0].cueId == kWeaponCueShotgunCock,
              "HudAudioDispatcher emits weapon:shotgun:cock when reload finishes");

        wSnap.weapon.slotIndex = 2;
        wSnap.weapon.name = "Railgun";
        wSnap.weapon.ammoInMag = 1;
        auto railEquipEv = wDisp.diff(wSnap);
        check(railEquipEv.size() == 1 && railEquipEv[0].cueId == kWeaponCueRailgunPowerup,
              "HudAudioDispatcher emits weapon:railgun:powerup on slot switch");

        wSnap.weapon.slotIndex = 3;
        wSnap.weapon.name = "SDWStasis";
        wSnap.weapon.ammoInMag = 2;
        auto stasisEquipEv = wDisp.diff(wSnap);
        check(stasisEquipEv.size() == 1 && stasisEquipEv[0].cueId == kWeaponCueStasisPowerup,
              "HudAudioDispatcher emits weapon:stasis:powerup on slot switch");

        wSnap.weapon.ammoInMag = 1;
        auto stasisFireEv = wDisp.diff(wSnap);
        check(stasisFireEv.size() == 1 && stasisFireEv[0].cueId == kWeaponCueStasisMine,
              "HudAudioDispatcher emits weapon:stasis:mine on stasis deploy");

        wSnap.weapon.slotIndex = 1;
        wSnap.weapon.name = "Tranq Rifle";
        wSnap.weapon.ammoInMag = 4;
        (void)wDisp.diff(wSnap);

        wSnap.weapon.ammoInMag = 3;
        auto trankFireEv = wDisp.diff(wSnap);
        check(trankFireEv.size() == 1 && trankFireEv[0].cueId == kWeaponCueTrankFire,
              "HudAudioDispatcher emits weapon:trank:fire for Tranq Rifle");

        HudAudioTriggers aliveTriggers{};
        aliveTriggers.quicksand = true;
        aliveTriggers.mineBeep = true;
        aliveTriggers.mineExplosion = true;
        aliveTriggers.vortexClaim = true;
        aliveTriggers.tsuOn = true;
        aliveTriggers.tsuOff = true;
        auto hazardEv = wDisp.diff(wSnap, aliveTriggers);
        check(hazardEv.size() == 6 &&
                  hazardEv[0].cueId == kPlayerCueQuicksand &&
                  hazardEv[1].cueId == kWeaponCueMineBeep &&
                  hazardEv[2].cueId == kWeaponCueMineExplosion &&
                  hazardEv[3].cueId == kWorldCueVortexClaim &&
                  hazardEv[4].cueId == kUiCueTsuOn &&
                  hazardEv[4].category == AudioCueCategory::UiClick &&
                  hazardEv[5].cueId == kUiCueTsuOff &&
                  hazardEv[5].category == AudioCueCategory::UiClick,
              "HudAudioDispatcher emits quicksand, mine, vortex_claim, and TSU toggle triggers while alive");

        wSnap.vitals.health = 0.0f;
        auto deathRes = wDisp.dispatch(mixer, fullBank, fullCues, wSnap);
        check(deathRes.size() == 1 && deathRes[0].ok() && deathRes[0].stem == "player-death",
              "HudAudioDispatcher dispatches player:death when health transitions to 0");

        // While dead, alive-only diffs/triggers (weapon, callbox, dryFire, footstep, TSU)
        // are suppressed while world/hazard cues still emit.
        wSnap.weapon.ammoInMag = std::max(0, wSnap.weapon.ammoInMag - 1);
        wSnap.weapon.reloading = true;
        wSnap.callboxActive = true;
        HudAudioTriggers deadTriggers{};
        deadTriggers.dryFireAttempt = true;
        deadTriggers.footstep = true;
        deadTriggers.tsuOn = true;
        deadTriggers.tsuOff = true;
        deadTriggers.quicksand = true;
        deadTriggers.mineBeep = true;
        deadTriggers.mineExplosion = true;
        deadTriggers.vortexClaim = true;
        deadTriggers.boneCrunch = true;
        auto deadEv = wDisp.diff(wSnap, deadTriggers);
        check(deadEv.size() == 5 &&
                  deadEv[0].cueId == kPlayerCueBoneCrunch &&
                  deadEv[1].cueId == kPlayerCueQuicksand &&
                  deadEv[2].cueId == kWeaponCueMineBeep &&
                  deadEv[3].cueId == kWeaponCueMineExplosion &&
                  deadEv[4].cueId == kWorldCueVortexClaim,
              "HudAudioDispatcher suppresses alive-only audio while dead and retains world/hazard cues");

        // Further negative health while already dead does not emit pain or death.
        wSnap.vitals.health = -10.0f;
        auto overkillEv = wDisp.diff(wSnap);
        check(overkillEv.empty(),
              "HudAudioDispatcher suppresses pain/death cues when already dead");

        // Respawning re-baselines weapon/callbox diffs while still emitting live triggers.
        wSnap.vitals.health = 100.0f;
        wSnap.weapon.reloading = false;
        wSnap.weapon.ammoInMag = 0;
        wSnap.callboxActive = false;
        HudAudioTriggers respawnTriggers{};
        respawnTriggers.tsuOn = true;
        auto respawnEv = wDisp.diff(wSnap, respawnTriggers);
        check(respawnEv.size() == 1 && respawnEv[0].cueId == kUiCueTsuOn,
              "HudAudioDispatcher resumes alive-only cues and re-baselines on respawn");

        // First post-respawn alive->alive frame resumes normal diffing.
        wSnap.weapon.reloading = true;
        auto postRespawnEv = wDisp.diff(wSnap);
        check(postRespawnEv.size() == 1 &&
                  postRespawnEv[0].category == AudioCueCategory::WeaponReload,
              "HudAudioDispatcher resumes weapon reload diffing after respawn");
    }

    // World / Ambient / Vortex / UI / Player-Hazard explicit cue bindings.
    AudioBank worldBank;
    const char* kWorldStems[] = {
        "player-death",    "player-in-quicksand",
        "as-water-loop",   "swamp",           "lava",          "wildlifeloop",
        "an-dragonfly",    "anphibian",       "anphibian02",   "anphibian03",
        "as-insect-01",    "as-insect-02",
        "as-smalldino01",  "as-smalldino02",  "as-smalldino03",
        "bird-call01",     "bird-call02",     "bird-call03",
        "frogs01",         "frogs02",         "frogs03",
        "jungle-animal01", "jungle-animal02",
        "vortex1",         "vortex2",         "claimvortex",
        "ms-mouseclick",   "ms-mouseover",    "tsu-on",        "tsu-off",
        "transition-in",   "transition-out",  "dynointro",     "dyno",
    };
    for (const char* stem : kWorldStems) {
        worldBank.addClip(makeConstClip(stem, 22050, 32, 500));
    }
    AudioCueTable worldCues;
    const std::size_t wuBound = bindWorldAndUiSoundCues(worldCues, worldBank);
    check(wuBound == 34, "bindWorldAndUiSoundCues binds all 34 authentic world/ambient/ui/hazard stems");
    const auto amph1 = playCueAt(mixer, worldBank, worldCues, kAmbientCueAmphibian, ListenerState{}, {});
    const auto amph2 = playCueAt(mixer, worldBank, worldCues, kAmbientCueAmphibian, ListenerState{}, {});
    const auto amph3 = playCueAt(mixer, worldBank, worldCues, kAmbientCueAmphibian, ListenerState{}, {});
    check(amph1.ok() && amph1.stem == "anphibian" &&
              amph2.ok() && amph2.stem == "anphibian02" &&
              amph3.ok() && amph3.stem == "anphibian03",
          "ambient:amphibian cycles across anphibian/02/03");

    // Residual CallBox / Weather / Dino death-drop / legacy vocal bindings + coverage audit.
    AudioBank resBank;
    for (const char* stem : {
             "callbox-changecall-switch", "callbox-loop",
             "rain", "thunder01", "thunder02",
             "dyno-death-drop", "as-quetzalcoatlus-roar3old",
         }) {
        resBank.addClip(makeConstClip(stem, 22050, 32, 500));
    }
    AudioCueTable resCues;
    const auto emptyCov = auditBankCueCoverage(resBank, resCues);
    check(emptyCov.totalClips == 7 && emptyCov.boundClips == 0 && !emptyCov.allClipsBound(),
          "auditBankCueCoverage reports unbound clips before binding");
    const std::size_t resBound = bindCorpusResidualSoundCues(resCues, resBank);
    check(resBound == 7, "bindCorpusResidualSoundCues binds all 7 residual corpus stems");
    const auto fullCov = auditBankCueCoverage(resBank, resCues);
    check(fullCov.complete() && fullCov.boundClips == 7 && resCues.containsStem("thunder02"),
          "auditBankCueCoverage reports complete coverage after binding");
    resCues.bind("bogus:missing", "does-not-exist");
    const auto missCov = auditBankCueCoverage(resBank, resCues);
    check(missCov.allClipsBound() && !missCov.complete() &&
              missCov.missingCueStems.size() == 1 &&
              missCov.missingCueStems[0] == "does-not-exist",
          "auditBankCueCoverage reports missing cue stems");
}

void testWeatherAudio() {
    using namespace pp::audio;

    check(extractSoundStem("Ambient:rain") == "rain", "extractSoundStem Ambient:rain");
    check(extractSoundStem("[Weather:thunder01]") == "thunder01",
          "extractSoundStem [Weather:thunder01]");
    check(extractSoundStem("Weather:THUNDER02.WAV") == "thunder02",
          "extractSoundStem uppercase with .wav");
    check(extractSoundStem("") == "", "extractSoundStem empty");

    const char* kSampleWeather = R"(
object Weather
{
    set Thunder00 "0.2:1.0:[Weather:thunder01]"
    set Thunder01 "0.5:1.0:[Weather:thunder02]"
}
object WeatherElement
{
    set LoopMinVolume -10000
    set HasThunder 0
    set IsWet 0
    set VoiceClass "base"
}
object WeatherElementRain:WeatherElement
{
    set MinElements 80
    set MaxElements 240
    set LoopSound "Ambient:rain"
    set LoopMinVolume -2000
    set HasThunder 1
    set IsWet 1
    set VoiceClass "rain"
}
object WeatherElementSnow:WeatherElement
{
    set MinElements 100
    set MaxElements 300
    set VoiceClass "snow"
}
)";
    const auto cfg = parseWeatherAudioConfig(pp::sss::parse(kSampleWeather));
    check(cfg.thunder.size() == 2, "parseWeatherAudioConfig thunder count");
    const auto* rain = cfg.findElement("WeatherElementRain");
    const auto* snow = cfg.findElement("WeatherElementSnow");
    check(rain != nullptr && snow != nullptr, "parseWeatherAudioConfig rain & snow");
    if (rain) {
        check(computeWeatherLoopMillibels(*rain, 0.0f) == -2000, "rain 0 elements == -2000 mB");
        check(computeWeatherLoopMillibels(*rain, 120.0f) == -1000, "rain half elements == -1000 mB");
        check(computeWeatherLoopMillibels(*rain, 240.0f) == 0, "rain max elements == 0 mB");
        check(computeWeatherLoopMillibels(*rain, 500.0f) == 0, "rain over-max clamped to 0 mB");
        check(computeWeatherLoopMillibels(*rain, std::numeric_limits<float>::quiet_NaN()) == -2000,
              "rain NaN elements falls back to loopMinVolumeMb");
        check(near(computeWeatherLoopGain(*rain, 0.0f), millibelsToLinear(-2000), 1e-4f),
              "rain 0 gain matches millibelsToLinear(-2000)");
        check(near(computeWeatherLoopGain(*rain, 240.0f), 1.0f, 1e-4f),
              "rain max gain == 1.0");
    }
    {
        constexpr const char* kBadWeather = R"(
object WeatherElementBad:WeatherElement
{
    set LoopMinVolume 1e400
    set MinElements -1e400
    set MaxElements 1e30
    set Thunder00 1e40:1.0:[Weather:thunder_bad]
    set Thunder01 nan:1.0:[Weather:thunder_nan]
}
)";
        const auto badCfg = parseWeatherAudioConfig(pp::sss::parse(kBadWeather));
        const auto* badElem = badCfg.findElement("WeatherElementBad");
        check(badElem != nullptr &&
                  badElem->loopMinVolumeMb == kMinMillibels &&
                  badElem->minElements == 0 &&
                  badElem->maxElements == 0,
              "parseWeatherAudioConfig ignores non-finite and out-of-range double fields");
        check(badCfg.thunder.empty(),
              "parseWeatherAudioConfig rejects non-finite thunder precipitation bounds");
    }
    if (snow) {
        check(snow->loopMinVolumeMb == -10000, "snow inherits LoopMinVolume=-10000");
        check(snow->loopSoundStem.empty() && !snow->hasThunder && !snow->isWet,
              "snow inherits default flags");
    }

    check(cfg.eligibleThunder(0.1f).empty(), "no thunder below 0.2");
    check(cfg.eligibleThunder(0.3f).size() == 1, "one thunder at 0.3");
    check(cfg.eligibleThunder(0.8f).size() == 2, "two thunder entries at 0.8");

    AudioBank bank;
    auto addTone = [&](const char* stem, std::int16_t amp) {
        AudioClip c;
        c.stem = stem;
        c.formatTag = pp::kWaveFormatPcm;
        c.sampleRate = 44100;
        c.pcm.assign(512, amp);
        bank.addClip(std::move(c));
    };
    addTone("rain", 10000);
    addTone("thunder01", 12000);
    addTone("thunder02", 14000);

    SoftwareAudioMixer mixer(44100);
    WeatherAudioController ctrl(cfg);

    check(ctrl.setActiveElement(mixer, bank, "WeatherElementRain", 0.0f),
          "WeatherAudioController starts rain loop");
    check(ctrl.loopVoice() != kInvalidVoice, "WeatherAudioController valid loop voice");
    std::vector<float> quietBuf;
    mixer.mixFloat(64, quietBuf);
    const float quietAbs = std::fabs(quietBuf[0]);

    const float loudGain = ctrl.updateElementCount(240.0f, &mixer);
    check(near(loudGain, 1.0f, 1e-4f), "WeatherAudioController updates gain to 1.0");
    std::vector<float> loudBuf;
    mixer.mixFloat(64, loudBuf);
    const float loudAbs = std::fabs(loudBuf[0]);
    check(quietAbs > 0.0f && loudAbs > quietAbs * 5.0f,
          "WeatherAudioController live volume fade increases mixed amplitude");

    // External gain scale (bus/duck/AreaLimitations) scales effectiveLoopGain & mixer output
    // without altering the underlying weather-intensity millibels/gain.
    const float rawGain = ctrl.currentLoopGain();
    const float scaledGain = ctrl.applyLoopGainScale(0.25f, &mixer);
    check(near(ctrl.currentLoopGain(), rawGain, 1e-4f) &&
              near(ctrl.currentGainScale(), 0.25f, 1e-4f) &&
              near(scaledGain, rawGain * 0.25f, 1e-4f) &&
              near(ctrl.effectiveLoopGain(), rawGain * 0.25f, 1e-4f),
          "WeatherAudioController::applyLoopGainScale scales effective gain while preserving raw gain");
    std::vector<float> scaledBuf;
    mixer.mixFloat(64, scaledBuf);
    const float scaledAbs = std::fabs(scaledBuf[0]);
    check(scaledAbs > 0.0f && scaledAbs < loudAbs * 0.5f,
          "WeatherAudioController::applyLoopGainScale attenuates mixed amplitude");

    const float nanScaled = ctrl.applyLoopGainScale(std::numeric_limits<float>::quiet_NaN(), &mixer);
    check(near(nanScaled, 0.0f) && near(ctrl.currentGainScale(), 0.0f),
          "WeatherAudioController::applyLoopGainScale clamps NaN gainScale to 0");

    ctrl.stopLoop(mixer);
    check(ctrl.loopVoice() == kInvalidVoice && mixer.activeVoiceCount() == 0,
          "WeatherAudioController stopLoop clears voice");

    ListenerState listener{};
    auto t0 = ctrl.triggerThunder(mixer, bank, 0.8f, listener);
    auto t1 = ctrl.triggerThunder(mixer, bank, 0.8f, listener);
    auto t2 = ctrl.triggerThunder(mixer, bank, 0.8f, listener);
    check(t0.ok() && t0.stem == "thunder01", "thunder round-robin 0 == thunder01");
    check(t1.ok() && t1.stem == "thunder02", "thunder round-robin 1 == thunder02");
    check(t2.ok() && t2.stem == "thunder01", "thunder round-robin wraps to thunder01");
    auto tNone = ctrl.triggerThunder(mixer, bank, 0.05f, listener);
    check(!tNone.ok(), "thunder suppressed below minPrecip");
}

void testScriptAudio() {
    using namespace pp::audio;

    const std::string equipSrc = R"(
object BaseWeapon
{
    set Sound_NoAmmo "[Weapon:dryfire]"
}
object Rifle:BaseWeapon
{
    set Sound_Use "[Weapon:rifle_shot]"
}
object SilentItem
{
    set Sound_Use ""
}
)";
    const std::string dinoSrc = R"(
object BaseDino
{
    set DeathDropSoundDelay 0.75
    set FootSound00 "[Dino:step_a]"
    set FootSound01 "[Dino:step_b]"
    set SplashSound00 "[Water:splash_a]"
}
object Raptor:BaseDino
{
    set PainSound00 "[Dino:raptor_pain]"
    set DeathSound00 "[Dino:raptor_die]"
    set UnusedSound "none"
}
)";

    ScriptAudioConfig cfg;
    cfg.equip = parseEquipAudio(pp::sss::parse(equipSrc));
    cfg.dinos = parseDinoAudio(pp::sss::parse(dinoSrc));

    check(cfg.equip.size() == 2, "parseEquipAudio skips empty entry and keeps BaseWeapon + Rifle");
    const auto* rifle = cfg.findEquip("rifle");
    check(rifle != nullptr, "findEquip is case-insensitive");
    if (rifle) {
        check(rifle->parentName == "BaseWeapon", "Rifle parentName is BaseWeapon");
        check(rifle->soundUseStem == "rifle_shot", "Rifle Sound_Use stem");
        check(rifle->soundNoAmmoStem == "dryfire", "Rifle inherits Sound_NoAmmo stem");
    }

    check(cfg.dinos.size() == 2, "parseDinoAudio keeps BaseDino + Raptor");
    const auto* raptor = cfg.findDino("RAPTOR");
    check(raptor != nullptr, "findDino is case-insensitive");
    if (raptor) {
        check(near(raptor->deathDropSoundDelaySec, 0.75f), "Raptor inherits DeathDropSoundDelay");
        check(raptor->footSoundStems.size() == 2 &&
                  raptor->footSoundStems[0] == "step_a" &&
                  raptor->footSoundStems[1] == "step_b",
              "Raptor inherits FootSound00/01");
        check(raptor->splashSoundStems.size() == 1 && raptor->splashSoundStems[0] == "splash_a",
              "Raptor inherits SplashSound00");
        check(raptor->otherSoundStems.count("pain") == 1 &&
                  raptor->otherSoundStems.at("pain")[0] == "raptor_pain",
              "Raptor PainSound00 grouped under pain");
        check(raptor->otherSoundStems.count("death") == 1 &&
                  raptor->otherSoundStems.at("death")[0] == "raptor_die",
              "Raptor DeathSound00 grouped under death");
        check(raptor->otherSoundStems.count("unused") == 0,
              "Raptor ignores 'none' sound value");
    }

    {
        constexpr const char* kBadDinoSrc = R"(
object BadDino
{
    set DeathDropSoundDelay "1e40"
    set DeathSound00 "raptor_die"
}
)";
        const auto badDinos = parseDinoAudio(pp::sss::parse(kBadDinoSrc));
        check(badDinos.size() == 1 && near(badDinos[0].deathDropSoundDelaySec, 0.0f),
              "parseDinoAudio ignores non-finite float string fields");
    }

    AudioCueTable cues;
    const std::size_t bound = bindScriptAudioCues(cues, cfg);
    check(bound >= 10, "bindScriptAudioCues registers equip and dino cues");
    check(cues.nextVariant("equip:rifle:use") == "rifle_shot", "cue equip:rifle:use");
    check(cues.nextVariant("equip:rifle:noammo") == "dryfire", "cue equip:rifle:noammo");
    check(cues.nextVariant("dino:raptor:foot") == "step_a", "cue dino:raptor:foot #0");
    check(cues.nextVariant("dino:raptor:foot") == "step_b", "cue dino:raptor:foot #1");
    check(cues.nextVariant("dino:raptor:foot") == "step_a", "cue dino:raptor:foot wraps");
    check(cues.nextVariant("dino:raptor:pain") == "raptor_pain", "cue dino:raptor:pain");

    AudioBank bank;
    for (const auto& stem : cfg.allReferencedStems()) {
        if (stem != "raptor_die") {
            AudioClip clip;
            clip.stem = stem;
            clip.formatTag = pp::kWaveFormatPcm;
            clip.sampleRate = 44100;
            clip.pcm.assign(64, 1000);
            bank.addClip(std::move(clip));
        }
    }
    const auto missing = findMissingScriptAudioStems(cfg, bank);
    check(missing.size() == 1 && missing[0] == "raptor_die",
          "findMissingScriptAudioStems reports exact missing stem");

    // Projectiles.sss collision scheme parsing & cue binding
    const std::string projSrc = R"(
object ProjectileCollision
{
    set Sound00 "water:[Projectile:base_splash]"
}
object ProjBullet:ProjectileCollision
{
    set Sound00 "dirt:[Projectile:ps-bhit-dirt01]"
    set Sound01 "dirt:[Projectile:ps-bhit-dirt02]"
    set Sound02 "generic:[Projectile:ps-bric01]"
    set Sound03 "empty:[]"
}
object EmptyProj:Projectile
{
    set Velocity 500
}
)";
    cfg.projectileCollisions = parseProjectileCollisionAudio(pp::sss::parse(projSrc));
    check(cfg.projectileCollisions.size() == 2,
          "parseProjectileCollisionAudio skips non-audio object");
    const auto* bullet = cfg.findProjectileCollision("projbullet");
    check(bullet != nullptr, "findProjectileCollision is case-insensitive");
    if (bullet) {
        check(bullet->parentName == "ProjectileCollision",
              "ProjBullet inherits parentName ProjectileCollision");
        check(bullet->stemsByMaterial.count("water") == 1 &&
                  bullet->stemsByMaterial.at("water")[0] == "base_splash",
              "ProjBullet inherits water sound from parent");
        check(bullet->stemsByMaterial.count("dirt") == 1 &&
                  bullet->stemsByMaterial.at("dirt").size() == 2,
              "ProjBullet parses two dirt impact stems");
        check(bullet->stemsByMaterial.count("empty") == 0,
              "ProjBullet ignores empty [] material sound");
    }
    AudioCueTable projCues;
    const std::size_t projBound = bindProjectileCollisionCues(projCues, cfg.projectileCollisions);
    check(projBound == 5, "bindProjectileCollisionCues registers 5 impact entries");
    check(projCues.nextVariant("proj:projbullet:dirt") == "ps-bhit-dirt01",
          "proj:projbullet:dirt #0");
    check(projCues.nextVariant("proj:projbullet:dirt") == "ps-bhit-dirt02",
          "proj:projbullet:dirt #1");
    check(projCues.nextVariant("proj:projbullet:dirt") == "ps-bhit-dirt01",
          "proj:projbullet:dirt wraps");
    const auto projMissing = findMissingProjectileStems(cfg, bank);
    check(projMissing.size() == 4,
          "findMissingProjectileStems reports all 4 missing projectile stems");
}

void testSoundScene() {
    using namespace pp::audio;

    // Area Limitations sound percentage scaling (VA 0x005F331C).
    SpatialSoundParams base{};
    base.baseGain = 0.8f;
    check(near(applyAreaSoundLimitation(base, 100.0f).baseGain, 0.8f),
          "soundPct 100% preserves baseGain");
    check(near(applyAreaSoundLimitation(base, 50.0f).baseGain, 0.4f),
          "soundPct 50% halves baseGain");
    check(near(applyAreaSoundLimitation(base, 0.0f).baseGain, 0.0f),
          "soundPct 0% silences baseGain");
    check(near(applyAreaSoundLimitation(base, 150.0f).baseGain, 0.8f),
          "soundPct >100% clamped to 100%");
    check(near(applyAreaSoundLimitation(base, -10.0f).baseGain, 0.0f),
          "soundPct <0% clamped to 0%");
    check(near(applyAreaSoundLimitation(base, std::numeric_limits<float>::quiet_NaN()).baseGain,
               0.0f),
          "soundPct NaN clamped to 0%");

    pp::hud::AreaLimitations limits{};
    limits.valid = false;
    limits.soundPct = 10.0f;
    check(near(applyAreaSoundLimitation(base, limits).baseGain, 0.8f),
          "invalid AreaLimitations leaves baseGain unchanged");
    limits.valid = true;
    limits.soundPct = 25.0f;
    check(near(applyAreaSoundLimitation(base, limits).baseGain, 0.2f),
          "valid AreaLimitations scales baseGain by soundPct");
    limits.soundPct = std::numeric_limits<float>::quiet_NaN();
    {
        SoftwareAudioMixer areaBackend(44100);
        SoundRuntime areaRt(areaBackend);
        pp::hud::HudSnapshot nanSnap{};
        nanSnap.areaLimitations = limits;
        areaRt.update(nanSnap, 0.016);
        check(!areaRt.executeConsoleCommand("sound master 1e300", nullptr),
              "sound master rejects overflowing float token");
        check(!areaRt.executeConsoleCommand("sound master nan", nullptr),
              "sound master rejects NaN float token");
        AudioClip clip = makeConstClip("area_nan_clip", 44100, 128, 6000);
        areaRt.bank().addClip(clip);
        auto res = areaRt.playCueById("area_nan_clip");
        check(res.ok() && near(areaBackend.voiceGain(res.handle), 0.0f),
              "SoundRuntime playCueById silences voice on NaN AreaLimitations soundPct");
    }

    AudioBank bank;
    auto addClip = [&](std::string stem, AudioCueCategory cat = AudioCueCategory::Unknown) {
        AudioClip clip = makeConstClip(std::move(stem), 44100, 128, 6000);
        clip.category = cat;
        bank.addClip(std::move(clip));
    };
    addClip("raptor_step", AudioCueCategory::FootstepDirt);
    addClip("generic_death", AudioCueCategory::DinoDeath);
    addClip("generic_step", AudioCueCategory::FootstepDirt);
    addClip("ps-bhit-dirt01");
    addClip("ps-bhit-default");

    ScriptAudioConfig cfg;
    DinoAudioEntry raptor{};
    raptor.name = "Utahraptor";
    raptor.deathDropSoundDelaySec = 0.5f;
    raptor.footSoundStems = {"raptor_step"};
    cfg.dinos.push_back(raptor);

    ProjectileCollisionAudio bullet{};
    bullet.name = "ProjBullet";
    bullet.stemsByMaterial["dirt"] = {"ps-bhit-dirt01"};
    bullet.stemsByMaterial["default"] = {"ps-bhit-default"};
    cfg.projectileCollisions.push_back(bullet);

    AudioCueTable cues;
    bindScriptAudioCues(cues, cfg);
    bindProjectileCollisionCues(cues, cfg.projectileCollisions);

    SoftwareAudioMixer mixer(44100);
    ListenerState listener{};
    SpatialSoundParams p{};
    p.position = {3.0f, 0.0f, 0.0f};

    auto r0 = playDinoCue(mixer, bank, cues, "UTAHRAPTOR", DinoCueKind::Foot, listener, p);
    check(r0.ok() && r0.stem == "raptor_step", "playDinoCue resolves case-insensitive dino cue");
    auto r1 = playDinoCue(mixer, bank, cues, "UnknownDino", DinoCueKind::Death, listener, p);
    check(r1.ok() && r1.stem == "generic_death",
          "playDinoCue falls back to DinoDeath category");

    auto p0 = playProjectileImpact(mixer, bank, cues, "ProjBullet", "DIRT", listener, p);
    check(p0.ok() && p0.stem == "ps-bhit-dirt01",
          "playProjectileImpact resolves exact material");
    auto p1 = playProjectileImpact(mixer, bank, cues, "ProjBullet", "metal", listener, p);
    check(p1.ok() && p1.stem == "ps-bhit-default",
          "playProjectileImpact falls back to scheme default");

    ScheduledSoundQueue q;
    q.scheduleDinoDeathDrop(cfg, "Utahraptor", p);
    check(q.pendingCount() == 1, "scheduleDinoDeathDrop queues one pending event");
    auto noneYet = q.tick(0.25, mixer, bank, cues, listener);
    check(noneYet.empty() && q.pendingCount() == 1,
          "ScheduledSoundQueue holds event before delay expires");
    auto due = q.tick(0.30, mixer, bank, cues, listener);
    check(due.size() == 1 && due[0].ok() && due[0].stem == "generic_death" &&
              q.pendingCount() == 0,
          "ScheduledSoundQueue fires death-drop when delay expires");
}

void testSoundRuntimeAndWindConstants() {
    using namespace pp::audio;
    using namespace pp::hud;

    // Exact SWeather::vtable[1] wind conversion constants (0x005C4930 / 0x005C4928).
    check(near(static_cast<float>(kSecondsPerHour), 3600.0f), "kSecondsPerHour == 3600");
    check(near(static_cast<float>(kMetersPerMile), 1609.344f), "kMetersPerMile == 1609.344");
    const float mph = mpsToMph(10.0f);
    check(near(mph, 22.36936f, 1e-3f), "mpsToMph(10) matches SWeather exact ratio");
    check(near(mphToMps(mph), 10.0f, 1e-4f), "mphToMps round-trip");

    // 8-point cardinal wind labels including wraparound.
    check(std::string(windDirectionCardinal(0.0f)) == "N", "wind 0 -> N");
    check(std::string(windDirectionCardinal(350.0f)) == "N", "wind 350 -> N");
    check(std::string(windDirectionCardinal(45.0f)) == "NE", "wind 45 -> NE");
    check(std::string(windDirectionCardinal(90.0f)) == "E", "wind 90 -> E");
    check(std::string(windDirectionCardinal(135.0f)) == "SE", "wind 135 -> SE");
    check(std::string(windDirectionCardinal(180.0f)) == "S", "wind 180 -> S");
    check(std::string(windDirectionCardinal(225.0f)) == "SW", "wind 225 -> SW");
    check(std::string(windDirectionCardinal(270.0f)) == "W", "wind 270 -> W");
    check(std::string(windDirectionCardinal(315.0f)) == "NW", "wind 315 -> NW");

    SoftwareAudioMixer mixer(44100);
    SoundRuntime rt(mixer);
    auto addClip = [&](const char* stem, AudioCueCategory cat) {
        AudioClip c;
        c.stem = stem;
        c.category = cat;
        c.formatTag = pp::kWaveFormatPcm;
        c.sampleRate = 44100;
        c.pcm.assign(128, 9000);
        rt.bank().addClip(std::move(c));
    };
    addClip("rifle_fire", AudioCueCategory::WeaponFire);
    addClip("step_dirt", AudioCueCategory::FootstepDirt);
    addClip("dino_die", AudioCueCategory::DinoDeath);
    addClip("dino_step", AudioCueCategory::FootstepDirt);
    addClip("ps-bhit-rock01", AudioCueCategory::Unknown);
    rt.populateDefaultCues();

    DinoAudioEntry dino{};
    dino.name = "Raptor";
    dino.deathDropSoundDelaySec = 0.4f;
    dino.footSoundStems = {"dino_step"};
    rt.scriptConfig().dinos.push_back(dino);

    ProjectileCollisionAudio proj{};
    proj.name = "ProjBullet";
    proj.stemsByMaterial["rock"] = {"ps-bhit-rock01"};
    rt.scriptConfig().projectileCollisions.push_back(proj);

    bindScriptAudioCues(rt.cues(), rt.scriptConfig());
    bindProjectileCollisionCues(rt.cues(), rt.scriptConfig().projectileCollisions);

    HudSnapshot snap0{};
    snap0.viewerX = 10.0f;
    snap0.viewerZ = 20.0f;
    snap0.viewerYawDeg = 90.0f;
    snap0.weapon.name = "Rifle";
    snap0.weapon.ammoInMag = 5;
    snap0.areaLimitations = {true, 100.0f, 100.0f, 50.0f};

    auto f0 = rt.update(snap0, 0.016);
    check(f0.empty(), "SoundRuntime baseline update emits no weapon events");
    check(near(rt.listener().position.x, 10.0f) && near(rt.listener().position.z, 20.0f),
          "SoundRuntime syncs listener position");
    check(near(rt.listener().forward.x, 1.0f, 1e-4f) &&
              near(rt.listener().forward.z, 0.0f, 1e-4f),
          "SoundRuntime syncs listener forward for yaw 90");

    HudSnapshot snap1 = snap0;
    snap1.weapon.ammoInMag = 4;
    auto f1 = rt.update(snap1, 0.016);
    check(f1.size() == 1 && f1[0].ok(), "SoundRuntime emits weapon fire on ammo drop");
    check(f1[0].gains.leftGain <= 0.51f && f1[0].gains.rightGain <= 0.51f &&
              f1[0].gains.leftGain > 0.0f && f1[0].gains.rightGain > 0.0f,
          "SoundRuntime applies 50% AreaLimitations scaling to weapon fire");

    SpatialSoundParams p{};
    p.position = {10.0f, 0.0f, 20.0f};
    auto dc = rt.playDinoCueAt("Raptor", DinoCueKind::Foot, p);
    check(dc.ok() && dc.stem == "dino_step", "SoundRuntime plays dino cue");
    check(dc.gains.leftGain <= 0.51f && dc.gains.rightGain <= 0.51f &&
              dc.gains.leftGain > 0.0f && dc.gains.rightGain > 0.0f,
          "SoundRuntime scales dino cue by AreaLimitations");

    auto pi = rt.playProjectileImpactAt("ProjBullet", "rock", p);
    check(pi.ok() && pi.stem == "ps-bhit-rock01", "SoundRuntime plays projectile impact");

    rt.scheduleDinoDeathDrop("Raptor", p);
    check(rt.scheduler().pendingCount() == 1, "SoundRuntime schedules death-drop");
    auto noneYet = rt.update(snap1, 0.2);
    check(noneYet.empty() && rt.scheduler().pendingCount() == 1,
          "SoundRuntime holds death-drop before delay");
    auto fired = rt.update(snap1, 0.25);
    check(fired.size() == 1 && fired[0].ok() && fired[0].stem == "dino_die",
          "SoundRuntime fires scheduled death-drop");

    // Stale weather loop handle pruning after external backend stop.
    {
        SoundRuntime wxRt(mixer);
        AudioClip rainClip;
        rainClip.stem = "rain";
        rainClip.category = AudioCueCategory::AmbientLoop;
        rainClip.formatTag = pp::kWaveFormatPcm;
        rainClip.sampleRate = 44100;
        rainClip.pcm.assign(256, 4000);
        wxRt.bank().addClip(rainClip);
        WeatherAudioConfig wcfg;
        WeatherElementAudio rainElem;
        rainElem.name = "WeatherElementRain";
        rainElem.loopSoundStem = "rain";
        rainElem.loopMinVolumeMb = -2000;
        rainElem.minElements = 0;
        rainElem.maxElements = 100;
        wcfg.elements.push_back(rainElem);
        wxRt.weather().setConfig(wcfg);
        check(wxRt.setWeather("WeatherElementRain", 100.0f),
              "synthetic weather loop starts for stale handle pruning check");
        const VoiceHandle wxVoice = wxRt.weather().loopVoice();
        check(wxVoice != kInvalidVoice && mixer.isPlaying(wxVoice),
              "synthetic weather loop voice is active");
        mixer.stop(wxVoice);
        wxRt.update(snap1, 0.016, {}, 0.0f, &mixer);
        check(wxRt.weather().loopVoice() == kInvalidVoice &&
                  wxRt.weather().activeElementName().empty() &&
                  near(wxRt.weather().effectiveLoopGain(), 0.0f, 1e-4f),
              "SoundRuntime::update prunes stale weather loop handle after external stop");
    }

    // Fire-time scaling for scheduled death-drops: change soundPct, Sfx bus, and 3D flag after scheduling.
    {
        HudSnapshot s2 = snap1;
        s2.areaLimitations.valid = true;
        s2.areaLimitations.soundPct = 100.0f;
        rt.update(s2, 0.0);
        SpatialSoundParams rawP{};
        rawP.position = {10.0f, 0.0f, 0.0f};
        rawP.minDistance = 1.0f;
        rawP.maxDistance = 50.0f;
        rawP.baseGain = 1.0f;
        rt.scheduleDinoDeathDrop("Raptor", rawP);
        // Modify live state before the 0.4s delay expires.
        s2.areaLimitations.soundPct = 50.0f;
        rt.buses().setBusGain(AudioBus::Sfx, 0.5f);
        rt.setSound3DEnabled(false);
        auto firedScaled = rt.update(s2, 0.45);
        check(firedScaled.size() == 1 && firedScaled[0].ok() &&
                  near(firedScaled[0].gains.leftGain, 0.25f, 1e-3f) &&
                  near(firedScaled[0].gains.rightGain, 0.25f, 1e-3f),
              "SoundRuntime scales scheduled death-drop at fire time (bus * area * 3D toggle)");
        rt.buses().setBusGain(AudioBus::Sfx, 1.0f);
        rt.setSound3DEnabled(true);
    }

    // Backend-agnostic live voice updates via IAudioBackend::updateVoiceParams
    // (mixer == nullptr) + stopAllSounds stale weather handle cleanup.
    {
        NullAudioBackend nullBackend;
        SpatialSoundParams dummy{};
        check(!nullBackend.updateVoiceParams(kInvalidVoice, dummy),
              "NullAudioBackend::updateVoiceParams returns false");
        WasapiAudioBackend wasapiStub(44100);
        check(!wasapiStub.updateVoiceParams(kInvalidVoice, dummy),
              "WasapiAudioBackend stub updateVoiceParams returns false");

        SoftwareAudioMixer liveMixer(44100);
        SoundRuntime liveRt(liveMixer);
        AudioClip tone;
        tone.stem = "rain_live";
        tone.category = AudioCueCategory::AmbientLoop;
        tone.formatTag = pp::kWaveFormatPcm;
        tone.sampleRate = 44100;
        tone.pcm.assign(512, 16000);
        liveRt.bank().addClip(tone);
        WeatherAudioConfig wcfg;
        WeatherElementAudio elem;
        elem.name = "WeatherElementRain";
        elem.loopSoundStem = "rain_live";
        elem.loopMinVolumeMb = -2000;
        elem.minElements = 0;
        elem.maxElements = 100;
        wcfg.elements.push_back(elem);
        liveRt.weather().setConfig(wcfg);

        check(liveRt.setWeather("WeatherElementRain", 100.0f),
              "backend-agnostic weather loop starts");
        const VoiceHandle hv = liveRt.weather().loopVoice();
        check(hv != kInvalidVoice && liveMixer.isPlaying(hv),
              "backend-agnostic weather loop is active");
        check(!liveMixer.updateVoiceParams(kInvalidVoice, dummy),
              "SoftwareAudioMixer::updateVoiceParams rejects invalid handle");

        std::vector<float> loudBuf;
        liveMixer.mixFloat(64, loudBuf);
        float loudPeak = 0.0f;
        for (float s : loudBuf) loudPeak = std::max(loudPeak, std::fabs(s));

        // Update with mixer == nullptr so scaling MUST flow through IAudioBackend::updateVoiceParams.
        HudSnapshot sLive = snap1;
        sLive.areaLimitations.valid = true;
        sLive.areaLimitations.soundPct = 25.0f;
        liveRt.update(sLive, 0.016);
        std::vector<float> quietBuf;
        liveMixer.mixFloat(64, quietBuf);
        float quietPeak = 0.0f;
        for (float s : quietBuf) quietPeak = std::max(quietPeak, std::fabs(s));
        check(loudPeak > 0.1f && quietPeak < loudPeak * 0.4f &&
                  near(liveRt.weather().effectiveLoopGain(), 0.25f, 1e-3f),
              "SoundRuntime::update live-scales weather loop via IAudioBackend without raw mixer ptr");

        // Stop voice externally so activeVoiceCount()==0, then ensure stopAllSounds() cleans stale handle.
        liveMixer.stop(hv);
        check(liveMixer.activeVoiceCount() == 0 && liveRt.weather().loopVoice() != kInvalidVoice,
              "setup stale weather handle with zero active voices");
        liveRt.stopAllSounds();
        check(liveRt.weather().loopVoice() == kInvalidVoice &&
                  liveRt.weather().activeElementName().empty(),
              "SoundRuntime::stopAllSounds cleans stale weather handle when activeVoiceCount == 0");
    }

    const auto& st = rt.stats();
    check(st.updateCalls == 6 && st.dispatchedHudEvents == 1 &&
              st.firedScheduledEvents == 2 && st.playedDinoCues == 1 &&
              st.playedProjectileImpacts == 1,
          "SoundRuntimeStats counters match");

    rt.reset();
    check(rt.stats().updateCalls == 0 && rt.scheduler().pendingCount() == 0,
          "SoundRuntime::reset clears stats and pending queue");
}

void testSoundEmittersAndDiagnostics() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100);
    SoundRuntime rt(mixer);
    auto addClip = [&](const char* stem, AudioCueCategory cat) {
        AudioClip c;
        c.stem = stem;
        c.category = cat;
        c.formatTag = pp::kWaveFormatPcm;
        c.sampleRate = 44100;
        c.pcm.assign(256, 8000);
        rt.bank().addClip(std::move(c));
    };
    addClip("ambient_wind", AudioCueCategory::AmbientLoop);
    addClip("bird_call", AudioCueCategory::DinoVocal);
    rt.populateDefaultCues();

    check(!rt.addEmitter(AmbientEmitter{}), "addEmitter rejects empty id");

    // Looping emitter with range culling.
    AmbientEmitter loopEm{};
    loopEm.id = "wind_ridge";
    loopEm.cueOrStem = "ambient_wind";
    loopEm.params.position = {50.0f, 0.0f, 0.0f};
    loopEm.params.minDistance = 2.0f;
    loopEm.params.maxDistance = 30.0f;
    loopEm.params.baseGain = 0.8f;
    loopEm.params.loop = true;
    check(rt.addEmitter(loopEm), "addEmitter accepts looping emitter");

    // Periodic one-shot emitter.
    AmbientEmitter birdEm{};
    birdEm.id = "bird_tree";
    birdEm.cueOrStem = "bird_call";
    birdEm.params.position = {5.0f, 0.0f, 0.0f};
    birdEm.params.minDistance = 1.0f;
    birdEm.params.maxDistance = 40.0f;
    birdEm.params.baseGain = 0.6f;
    birdEm.params.loop = false;
    birdEm.intervalSec = 1.0;
    check(rt.addEmitter(birdEm), "addEmitter accepts periodic one-shot emitter");

    HudSnapshot snap{};
    snap.viewerX = 0.0f;
    snap.viewerZ = 0.0f;
    snap.areaLimitations = {true, 100.0f, 100.0f, 50.0f};

    // Frame 1: wind_ridge is 50m away (> 30m maxDistance) -> culled; bird_tree fires immediately.
    auto r1 = rt.update(snap, 0.1, {}, 0.0f, &mixer);
    check(r1.size() == 1 && r1[0].ok() && r1[0].stem == "bird_call",
          "periodic emitter fires in range while far loop is culled");
    check(r1[0].gains.leftGain <= 0.6f && r1[0].gains.rightGain <= 0.6f,
          "emitter obeys AreaLimitations scaling");
    const auto* wPtr = rt.findEmitter("wind_ridge");
    check(wPtr && wPtr->activeVoice == kInvalidVoice && wPtr->playCount == 0,
          "culled looping emitter holds no voice");

    // Move player into wind_ridge range (40m -> dist 10m < 30m).
    snap.viewerX = 40.0f;
    auto r2 = rt.update(snap, 0.5, {}, 0.0f, &mixer);
    check(r2.size() == 1 && r2[0].ok() && r2[0].stem == "ambient_wind",
          "looping emitter starts upon entering range");
    wPtr = rt.findEmitter("wind_ridge");
    check(wPtr && wPtr->activeVoice != kInvalidVoice && wPtr->playCount == 1,
          "looping emitter tracks activeVoice and playCount");
    check(rt.stats().activeEmitters == 2,
          "activeEmitters reflects both running wind loop and unmixed bird one-shot");

    // Live update while still inside range does not restart the looping voice.
    const VoiceHandle windVoice = wPtr->activeVoice;
    snap.viewerX = 45.0f;
    auto r3 = rt.update(snap, 0.1, {}, 0.0f, &mixer);
    check(r3.empty(), "staying in range keeps looping emitter without restarting");
    check(rt.findEmitter("wind_ridge")->activeVoice == windVoice,
          "looping emitter preserves voice handle on live update");

    // Deactivate wind_ridge -> stops voice.
    check(rt.setEmitterActive("wind_ridge", false), "setEmitterActive returns true for known id");
    check(rt.findEmitter("wind_ridge")->activeVoice == kInvalidVoice &&
              !mixer.isPlaying(windVoice),
          "deactivating emitter stops its active voice");

    // Re-enable, advance past bird_tree cooldown while moving back near bird.
    check(rt.setEmitterActive("wind_ridge", true), "re-activate wind_ridge");
    snap.viewerX = 0.0f;
    auto r4 = rt.update(snap, 0.5, {}, 0.0f, &mixer);
    check(r4.size() == 1 && r4[0].stem == "bird_call" &&
              rt.findEmitter("bird_tree")->playCount == 2,
          "periodic emitter fires again after cooldown expires");

    // Diagnostics formatting (SHOW / SHOWEMITTER).
    const std::string status = rt.formatSoundStatus();
    const std::string list = rt.formatSoundEmitters();
    check(status.find("SOUND SHOW") == 0 && status.find("emitters=") != std::string::npos,
          "formatSoundStatus prints SOUND SHOW header and emitters count");
    check(list.find("SOUND SHOWEMITTER count=2") == 0 &&
              list.find("id=wind_ridge") != std::string::npos &&
              list.find("id=bird_tree") != std::string::npos,
          "formatSoundEmitters lists both emitters");

    check(rt.removeEmitter("bird_tree"), "removeEmitter removes known emitter");
    check(!rt.removeEmitter("nonexistent"), "removeEmitter returns false for unknown id");
    rt.reset();
    check(rt.emitters().empty() && rt.stats().activeEmitters == 0,
          "reset clears all emitters and activeEmitters");
}

void testHudScreensAndDialogs() {
    using namespace pp::hud;

    // Descriptor & command formatting / parsing round-trip.
    const std::string showMission =
        formatLayoutCommand(ScreenCommandOp::Show, ScreenLayoutSlot::MissionDialog);
    check(showMission == "layout s gameinfo screens.scr:missiondialog",
          "formatLayoutCommand matches PrimalPrey.exe missiondialog string");
    const std::string hideBinoc =
        formatLayoutCommand(ScreenCommandOp::Hide, ScreenLayoutSlot::BinocInfoHiRes);
    check(hideBinoc == "layout h binocinfo screens.scr:hiresbinoc",
          "formatLayoutCommand matches PrimalPrey.exe hiresbinoc string");
    check(formatLayoutCommand(ScreenCommandOp::Show, ScreenLayoutSlot::PrizeDialog) ==
              "layout s gameinfo screens.scr:prizedialog",
          "formatLayoutCommand matches prizedialog (0x005F5EA0)");
    check(std::string(screenSlotTarget(ScreenLayoutSlot::ItemUsedDialog)) ==
              "screens.scr:itemuseddialog",
          "ItemUsedDialog matches 0x005F21C0");
    check(std::string(screenSlotTarget(ScreenLayoutSlot::OutOfBounds)) ==
              "screens.scr:outofbounds",
          "OutOfBounds matches 0x005FB3A0");
    check(findScreenSlot("gameinfo", "screens.scr:prizedialog") == ScreenLayoutSlot::PrizeDialog,
          "findScreenSlot resolves PrizeDialog");
    check(findScreenSlot("hud", "screens.scr:outofbounds") == ScreenLayoutSlot::OutOfBounds,
          "findScreenSlot resolves OutOfBounds");

    // SPlayer::vtable[26] (0x004B6AED..0x004B6C39) collision priority & out-of-bounds toast.
    const auto staticHit = planPlayerCollisionToast(
        kPlayerCollisionStaticActor | kPlayerCollisionTerrain, true, false);
    check(staticHit.matchedFlag == kPlayerCollisionStaticActor &&
              std::string(staticHit.debugLabel) == "Collided with static actor" &&
              !staticHit.showOutOfBoundsToast,
          "static actor flag takes priority over terrain");
    const auto oobShow = planPlayerCollisionToast(kPlayerCollisionTerrain, true, false);
    check(oobShow.matchedFlag == kPlayerCollisionTerrain &&
              oobShow.showOutOfBoundsToast &&
              oobShow.toastDurationMs == kHudToastDefaultDurationMs &&
              std::string(oobShow.toastTarget) == "screens.scr:outofbounds",
          "terrain + OOB byte shows screens.scr:outofbounds for 5000 ms");
    const auto oobSuppressed = planPlayerCollisionToast(kPlayerCollisionTerrain, true, true);
    check(oobSuppressed.matchedFlag == kPlayerCollisionTerrain &&
              !oobSuppressed.showOutOfBoundsToast,
          "OOB toast suppressed when already active");
    const auto waterHit = planPlayerCollisionToast(
        kPlayerCollisionWater | kPlayerCollisionOtherActor, false, false);
    check(waterHit.matchedFlag == kPlayerCollisionWater &&
              std::string(waterHit.debugLabel) == "Collided with water",
          "water flag takes priority over other actor");
    const auto noHit = planPlayerCollisionToast(0u, false, false);
    check(noHit.matchedFlag == 0u && noHit.debugLabel == nullptr && !noHit.showOutOfBoundsToast,
          "zero collision flags produce empty toast plan");

    ScreenLayoutCommand parsed{};
    check(parseLayoutCommand("layout h binocinfo", parsed) &&
              parsed.op == ScreenCommandOp::Hide &&
              parsed.layer == "binocinfo" &&
              parsed.target.empty(),
          "parseLayoutCommand accepts targetless 'layout h binocinfo'");
    check(parseLayoutCommand("layout sm gameinfo screens.scr:windialog", parsed) &&
              parsed.op == ScreenCommandOp::ShowModal &&
              parsed.layer == "gameinfo" &&
              parsed.target == "screens.scr:windialog",
          "parseLayoutCommand parses modal 'layout sm'");
    check(!parseLayoutCommand("layout s gameinfo", parsed),
          "parseLayoutCommand rejects 'layout s' without target");
    check(!parseLayoutCommand("other command", parsed),
          "parseLayoutCommand rejects non-layout commands");

    // HudScreenState per-layer exclusivity and command log.
    HudScreenState state(4);
    state.show(ScreenLayoutSlot::HudWeapon);
    state.show(ScreenLayoutSlot::MissionDialog, true);
    check(state.isVisible(ScreenLayoutSlot::HudWeapon), "HudWeapon visible");
    check(state.isVisible(ScreenLayoutSlot::MissionDialog), "MissionDialog visible");
    check(state.hasModalDialog(), "modal dialog reported active");

    // Showing WinDialog on gameinfo replaces MissionDialog.
    check(state.executeCommand("layout s gameinfo screens.scr:windialog"),
          "executeCommand accepts windialog");
    check(!state.isVisible(ScreenLayoutSlot::MissionDialog) &&
              state.isVisible(ScreenLayoutSlot::WinDialog) &&
              !state.hasModalDialog(),
          "showing WinDialog replaces MissionDialog in gameinfo layer");

    // Binoc high-res vs low-res selection.
    state.setBinocVisible(true, 1024.0f);
    check(state.isVisible(ScreenLayoutSlot::BinocInfoHiRes) &&
              !state.isVisible(ScreenLayoutSlot::BinocInfoLowRes),
          "1024px viewport selects BinocInfoHiRes");
    state.setBinocVisible(true, 640.0f);
    check(state.isVisible(ScreenLayoutSlot::BinocInfoLowRes) &&
              !state.isVisible(ScreenLayoutSlot::BinocInfoHiRes),
          "640px viewport selects BinocInfoLowRes");
    check(state.executeCommand("layout h binocinfo"),
          "targetless hide closes binocinfo layer");
    check(!state.activeInLayer("binocinfo").has_value(),
          "binocinfo layer empty after hide");

    // Command log ring bound (maxLogEntries = 4).
    check(state.commandLog().size() == 4, "HudScreenState caps command log length");
    check(!state.executeCommand("layout s unknown screens.scr:bogus"),
          "executeCommand rejects unknown slot");

    // Word wrapping and gameinfo dialog panel builder.
    BitmapFontMetrics font{};
    const auto wrapped = wrapHudText("Locate and tag the alpha velociraptor near the north ridge",
                                     font,
                                     180.0f,
                                     1.0f);
    check(wrapped.size() >= 2, "wrapHudText splits long briefing line");
    for (const auto& line : wrapped) {
        check(font.measureTextWidth(line, 1.0f) <= 180.0f,
              "wrapped line fits within maxWidthPixels");
    }

    HudDialogContent content{};
    content.bodyLines = {"Track the target downwind and deploy a stasis mine."};
    content.footerHint = "Press ENTER to continue";
    content.showStats = true;
    content.elapsedSeconds = 185.0f;
    content.trophyWeightKg = 42.5f;
    content.missionScore = 1250;
    content.font = font;

    const auto panel = buildGameInfoPanel(1024.0f, 768.0f, ScreenLayoutSlot::MissionCompleteDialog, content);
    check(panel.bounds.x > 0.0f && panel.bounds.y > 0.0f &&
              panel.bounds.right() < 1024.0f && panel.bounds.bottom() < 768.0f,
          "gameinfo panel centered inside viewport");
    bool sawTitle = false, sawStats = false, sawFooter = false;
    for (const auto& t : panel.texts) {
        if (t.id == "panel_title" && t.text == "MISSION COMPLETE") sawTitle = true;
        if (t.id == "panel_stats" && t.text.find("03:05") != std::string::npos &&
            t.text.find("1250") != std::string::npos &&
            t.text.find("42.5 kg") != std::string::npos) {
            sawStats = true;
        }
        if (t.id == "panel_footer" && t.text == "Press ENTER to continue") sawFooter = true;
    }
    check(sawTitle && sawStats && sawFooter, "gameinfo panel emits title, stats, and footer");

    // TSU key legend uses authentic tsu_key + tsu_blip_* stems.
    const auto legend = computeTsuKeyLegend(TsuKeyLegendConfig{});
    check(legend.sprites.size() == 5 && legend.sprites[0].textureStem == "tsu_key",
          "TSU key legend emits tsu_key backdrop and 4 blip icons");
    check(legend.texts.size() == 4, "TSU key legend emits 4 labels");

    // Layer sort orders back-to-front deterministically.
    std::vector<HudSpriteCommand> unsorted = {
        {"top", "a", {}, {}, CrosshairBlendMode::AlphaBlend, 0.0f, 1.0f, 1.0f, 20},
        {"mid1", "b", {}, {}, CrosshairBlendMode::AlphaBlend, 0.0f, 1.0f, 1.0f, 5},
        {"mid2", "c", {}, {}, CrosshairBlendMode::AlphaBlend, 0.0f, 1.0f, 1.0f, 5},
        {"bg", "d", {}, {}, CrosshairBlendMode::AlphaBlend, 0.0f, 1.0f, 1.0f, 0},
    };
    sortHudSpritesByLayer(unsorted);
    check(unsorted[0].id == "bg" && unsorted[1].id == "mid1" &&
              unsorted[2].id == "mid2" && unsorted[3].id == "top",
          "sortHudSpritesByLayer stably sorts ascending by layer");
}

void testHudOptics() {
    using namespace pp::hud;

    // Grounded SDEBinoc constants.
    check(kBinocMaxRangeMeters == 10240.0f, "SDEBinoc max range matches 0x005C19C8");
    check(kBinocDefaultZoom == 2.0, "SDEBinoc default zoom matches 0x005C1A30");
    check(std::fabs(kBinocOverlayAlphaScale - 0.85f) < 1e-5f,
          "SDEBinoc overlay alpha matches 0x005C1A20");

    OpticsState optics;
    optics.setBaseFovDeg(64.0f);
    check(optics.mode() == OpticsMode::None && optics.showsWeapon() &&
              optics.activeReticleMode() == ReticleMode::Default,
          "initial optics state is None with weapon shown");

    // Console commands: setbinoc, nightvision, usebinoculars.
    check(optics.executeConsoleCommand("setbinoc 1"), "setbinoc 1 succeeds");
    check(optics.mode() == OpticsMode::Binoculars && optics.isBinocActive() &&
              !optics.showsWeapon() && optics.activeReticleMode() == ReticleMode::Binoculars,
          "setbinoc 1 activates Binoculars and hides weapon");
    check(std::fabs(optics.effectiveZoomFactor() - 2.0f) < 1e-4f,
          "binoculars default to 2x zoom");
    check(optics.executeConsoleCommand("setbinoc 1 nightvision") &&
              optics.isNightVisionActive() &&
              optics.mode() == OpticsMode::NightVisionBinocs,
          "setbinoc 1 nightvision activates NightVisionBinocs");

    // Screen sync: hi-res vs low-res binocinfo and hudweapon hiding.
    HudScreenState screens;
    optics.syncScreenState(screens, 1024.0f);
    check(screens.isVisible(ScreenLayoutSlot::BinocInfoHiRes) &&
              !screens.isVisible(ScreenLayoutSlot::HudWeapon),
          "syncScreenState shows BinocInfoHiRes and hides HudWeapon");
    optics.syncScreenState(screens, 640.0f);
    check(screens.isVisible(ScreenLayoutSlot::BinocInfoLowRes) &&
              !screens.isVisible(ScreenLayoutSlot::HudWeapon),
          "syncScreenState switches to BinocInfoLowRes at 640px");

    // Target telemetry + overlay layout.
    optics.setTargetTelemetry(true, "Triceratops", 142.4f, 365.0f);
    const auto nvOverlay = optics.buildOverlayLayout(1024.0f, 768.0f);
    check(nvOverlay.sprites.size() == 1 &&
              nvOverlay.sprites[0].textureStem == kBinocularsOverlayStem &&
              nvOverlay.sprites[0].blend == CrosshairBlendMode::Multiply,
          "night vision overlay uses binoculars STX with Multiply blend");
    bool sawZoom = false, sawTarget = false, sawRange = false;
    for (const auto& t : nvOverlay.texts) {
        if (t.id == "optics_zoom" && t.text.find("2.0x") != std::string::npos) sawZoom = true;
        if (t.id == "optics_target" && t.text == "Triceratops") sawTarget = true;
        if (t.id == "optics_range" && t.text.find("142m") != std::string::npos &&
            t.text.find("5 deg N") != std::string::npos) {
            sawRange = true;
        }
    }
    check(sawZoom && sawTarget && sawRange, "optics overlay emits zoom, target, and range/bearing");

    OpticsState nanOptics;
    nanOptics.setTargetTelemetry(true, "Raptor",
                                 std::numeric_limits<float>::quiet_NaN(),
                                 std::numeric_limits<float>::quiet_NaN());
    check(near(nanOptics.targetDistanceMeters(), 0.0f) && near(nanOptics.targetBearingDeg(), 0.0f),
          "OpticsState::setTargetTelemetry sanitizes NaN distance and bearing");
    check(dispatchEquipAmmoReadout(false, 0, std::numeric_limits<float>::quiet_NaN()) == 0 &&
              dispatchEquipAmmoReadout(false, 0, std::numeric_limits<float>::infinity()) == 0,
          "dispatchEquipAmmoReadout returns 0 for non-finite energy");
    check(pp::audio::computeDinoSoundMillibels(10.0f, std::numeric_limits<float>::quiet_NaN(), 100.0f) ==
                  pp::audio::kMinMillibels &&
              pp::audio::computeDinoSoundMillibels(10.0f, 1.0f, std::numeric_limits<float>::infinity()) ==
                  pp::audio::kMinMillibels,
          "computeDinoSoundMillibels returns kMinMillibels for non-finite bounds");
    {
        pp::audio::ListenerState nanListener;
        nanListener.position.x = std::numeric_limits<float>::quiet_NaN();
        pp::audio::SpatialSoundParams nanParams;
        nanParams.positional = true;
        nanParams.baseGain = 1.0f;
        const auto nanGains = pp::audio::computeSpatialGains(nanListener, nanParams);
        check(near(nanGains.distance, 0.0f) && near(nanGains.attenuation, 0.0f) &&
                  near(nanGains.pan, 0.0f) && near(nanGains.leftGain, 0.0f) &&
                  near(nanGains.rightGain, 0.0f),
              "computeSpatialGains mutes non-finite listener/source distance");
    }

    // Toggle binoculars off via usebinoculars.
    check(optics.executeConsoleCommand("usebinoculars") &&
              optics.mode() == OpticsMode::None && optics.showsWeapon(),
          "usebinoculars toggles optics off");

    // ThermalOptics (VA 0x005F4A28) & usethermal (VA 0x005EF5FC).
    check(optics.executeConsoleCommand("usethermal 1") &&
              optics.mode() == OpticsMode::ThermalOptics &&
              optics.isThermalActive() && optics.isBinocActive() &&
              !optics.showsWeapon() &&
              optics.activeReticleMode() == ReticleMode::Binoculars,
          "usethermal 1 activates ThermalOptics and hides weapon");
    const auto thermalOverlay = optics.buildOverlayLayout(1024.0f, 768.0f);
    check(thermalOverlay.sprites.size() == 1 &&
              thermalOverlay.sprites[0].id == "optics_thermal_overlay" &&
              thermalOverlay.sprites[0].textureStem == kThermalOverlayStem,
          "thermal overlay uses thermal_optics STX stem");
    check(optics.executeConsoleCommand("usethermal") &&
              optics.mode() == OpticsMode::None && optics.showsWeapon(),
          "usethermal toggles ThermalOptics off");
    check(!optics.executeConsoleCommand("usethermal bogus"),
          "usethermal rejects invalid argument");
    optics.syncScreenState(screens, 1024.0f);
    check(!screens.activeInLayer("binocinfo").has_value() &&
              screens.isVisible(ScreenLayoutSlot::HudWeapon),
          "clearing optics hides binocinfo and restores HudWeapon");

    // Scope commands, unusescope (VA 0x005FAF88) & FOV clamping.
    check(optics.executeConsoleCommand("cl_scopeindex 2") && optics.scopeIndex() == 2,
          "cl_scopeindex updates scope index");
    check(optics.executeConsoleCommand("setscope 1") && optics.isScopeActive() &&
              optics.activeReticleMode() == ReticleMode::Scope && !optics.showsWeapon(),
          "setscope 1 activates scope reticle and hides weapon");
    check(optics.executeConsoleCommand("unusescope") &&
              !optics.isScopeActive() && optics.mode() == OpticsMode::None,
          "unusescope disables active scope");
    check(optics.executeConsoleCommand("setscope 1") && optics.isScopeActive(),
          "setscope 1 re-enables scope after unusescope");
    check(optics.executeConsoleCommand("setscopefov 16") &&
              optics.scopeFovInt() == 16 &&
              std::fabs(optics.effectiveFovDeg() - 16.0f) < 1e-4f &&
              std::fabs(optics.effectiveZoomFactor() - 4.0f) < 1e-4f,
          "setscopefov 16 on 64 base FOV yields 4.0x zoom and scopeFovInt=16");
    check(optics.executeConsoleCommand("setscopefov 16.9") &&
              optics.scopeFovInt() == 16 &&
              std::fabs(optics.effectiveFovDeg() - 16.0f) < 1e-4f,
          "setscopefov parses integer via atoi matching SDECrosshair::vtable[2] [this+0xc8]");
    check(optics.executeConsoleCommand("setscopefov 0.5") &&
              optics.scopeFovInt() == 0 &&
              optics.effectiveFovDeg() == 2.0f,
          "setscopefov 0.5 yields atoi=0 and clamps effective FOV to 2.0 deg");
    check(!optics.executeConsoleCommand("unknown_cmd 1"),
          "executeConsoleCommand rejects unknown commands");

    // Shared vtable[6] readout parity (0x0045F194..0x0045F1EF, 0x005C0FBC = 10.0f).
    check(kEquipBaseReadoutScale == 10.0f && kBinocZoomStepRef == 10.0f,
          "kEquipBaseReadoutScale matches 0x005C0FBC (10.0f)");
    check(computeEquipReadoutValue(true, 7, 9.9f) == 7 &&
              computeEquipReadoutValue(true, 0, 9.9f) == 0 &&
              computeEquipReadoutValue(true, -3, 9.9f) == 0,
          "computeEquipReadoutValue override path ([+0x174]==1) clamps <=0 to 0");
    check(computeEquipReadoutValue(false, 7, 2.79f) == 27 &&
              computeEquipReadoutValue(false, 0, -1.29f) == -12 &&
              computeEquipReadoutValue(false, 0, 0.0f) == 0,
          "computeEquipReadoutValue float path truncates rawValue*10.0f via _ftol semantics");

    // Shared vtable[2] "maxammo?" / "solidbar?" parity (0x00461156..0x00461214).
    check(kEquipContinuousMaxAmmo == 10 &&
              computeEquipMaxAmmo(true, 24) == 24 &&
              computeEquipMaxAmmo(false, 24) == 10,
          "computeEquipMaxAmmo returns maxAmmo for solidbar=1 else 10");

    // Shared vtable[13] use-blocked gating parity (0x00461E4E..0x00461EF3).
    check(isEquipUseBlocked(true, 0.2f, 0.5f, 5, 1.0f, 0.2f) &&
              isEquipUseBlocked(true, 0.5f, 0.5f, 0, 1.0f, 0.2f) &&
              !isEquipUseBlocked(true, 0.5f, 0.5f, 1, 0.0f, 1.0f),
          "isEquipUseBlocked enforces cooldown and ammo>0 in solidbar mode");
    check(isEquipUseBlocked(false, 0.1f, 0.5f, 5, 1.0f, 0.2f) &&
              isEquipUseBlocked(false, 0.5f, 0.5f, 5, 0.19f, 0.2f) &&
              !isEquipUseBlocked(false, 0.5f, 0.5f, 0, 0.2f, 0.2f),
          "isEquipUseBlocked enforces cooldown and charge>=cost in continuous mode");

    // Shared vtable[4] timer bank tick & saturation parity (0x0045FF5E..0x00460115).
    {
        EquipTimerBank bank{};
        bank.timers = {0.0f, 1.0f, 2.0f, 0.5f, 3.0f};
        bank.limits = {1.0f, 1.0f, 1.0f, 0.25f, 3.0f};
        tickEquipTimers(bank, false, 0.5f);
        check(bank.timers[0] == 0.0f && bank.timers[2] == 2.0f,
              "tickEquipTimers early-outs when inactive ([+0x4]==0)");
        tickEquipTimers(bank, true, 0.25f);
        check(std::fabs(bank.timers[0] - 0.25f) < 1e-6f &&
                  std::fabs(bank.timers[1] - 1.25f) < 1e-6f &&
                  bank.timers[2] == kEquipTimerSaturated &&
                  bank.timers[3] == kEquipTimerSaturated &&
                  std::fabs(bank.timers[4] - 3.25f) < 1e-6f,
              "tickEquipTimers advances <= limit and saturates > limit to FLT_MAX");
    }

    // Shared vtable[19] reload completion parity (0x00462A79..0x00462AC9).
    {
        std::uint32_t flags = 0x05u | kEquipFlagReloading;
        float reloadTimer = 1.75f;
        const bool full = finishEquipReload(flags, 8, 8, reloadTimer);
        check(full && (flags & kEquipFlagReloading) == 0 && (flags & 0x05u) == 0x05u &&
                  std::fabs(reloadTimer - 1.75f) < 1e-6f,
              "finishEquipReload clears reloading bit and returns true when ammo>=maxAmmo");
        flags |= kEquipFlagReloading;
        const bool needReload = finishEquipReload(flags, 3, 8, reloadTimer);
        check(!needReload && (flags & kEquipFlagReloading) == 0 && reloadTimer == 0.0f,
              "finishEquipReload clears reloading bit, zeros timer, and returns false when ammo<maxAmmo");
    }

    // Deployable equipment & static-readout parity:
    // - SDECrosshair/SDEMap::vtable[6] (0x0043F7E0): constant 10
    // - SDEDinoBait/SDEStasisMine::vtable[6] (0x00441EC8 / 0x0044317F): raw [this + 0x16c]
    // - SDEDinoBait::vtable[13] (0x00441A60..0x00441AE5): slot = 3 - remaining
    // - SDEStasisMine::vtable[13] (0x00442CFE..0x00442D73): itemuseddialog for 5000 ms when empty
    {
        check(kCrosshairStaticReadout == 10,
              "SDECrosshair/SDEMap static vtable[6] readout is 10");
        check(computeDeployableReadout(3) == 3 && computeDeployableReadout(0) == 0 &&
                  computeDeployableReadout(-1) == -1,
              "computeDeployableReadout returns raw [this + 0x16c] without clamping");

        int baitCount = kDinoBaitMaxCount;
        const auto d0 = tryConsumeDeployableItem(baitCount, kDinoBaitMaxCount, false);
        const auto d1 = tryConsumeDeployableItem(baitCount, kDinoBaitMaxCount, false);
        const auto d2 = tryConsumeDeployableItem(baitCount, kDinoBaitMaxCount, false);
        const auto d3 = tryConsumeDeployableItem(baitCount, kDinoBaitMaxCount, false);
        check(d0.deployed && d0.slotIndex == 0 &&
                  d1.deployed && d1.slotIndex == 1 &&
                  d2.deployed && d2.slotIndex == 2 &&
                  !d3.deployed && d3.dialogId == nullptr && baitCount == 0,
              "DinoBait deployable consumes 3 slots in order 0,1,2 and blocks at 0");

        int mineCount = 1;
        const auto m0 = tryConsumeDeployableItem(mineCount, 1, true);
        const auto m1 = tryConsumeDeployableItem(mineCount, 1, true);
        check(m0.deployed && m0.slotIndex == 0 && mineCount == 0 &&
                  !m1.deployed && m1.dialogId != nullptr &&
                  std::string_view(m1.dialogId) == kDeployableItemUsedDialog &&
                  m1.dialogDurationMs == kDeployableItemUsedDialogMs,
              "StasisMine empty deployable emits screens.scr:itemuseddialog for 5000 ms");
    }

    // SDECrosshair::vtable[13] (0x004400E9) active flag & vtable[14] (0x004413AD) rangefinder throttle.
    {
        check(!isCrosshairFlagActive(0x0u) && !isCrosshairFlagActive(0x2u) &&
                  isCrosshairFlagActive(0x1u) && isCrosshairFlagActive(0x3u),
              "isCrosshairFlagActive tests bit 0 ([this + 0x14] & 1)");
        check(kCrosshairRangefinderThrottleMs == 250u &&
                  kCrosshairRangefinderMaxDistance == 1024.0f &&
                  kCrosshairRangefinderNoTarget == -1.0f,
              "crosshair rangefinder constants match 0xFA / 1024.0f / -1.0f");

        CrosshairRangefinderThrottle throttle{};
        check(throttle.shouldSample(1000u),
              "rangefinder throttle allows first sample immediately");
        check(!throttle.shouldSample(1100u),
              "rangefinder throttle skips sample at +100ms (<= 250ms)");
        check(!throttle.shouldSample(1250u),
              "rangefinder throttle skips sample at exact +250ms (jbe)");
        check(throttle.shouldSample(1251u),
              "rangefinder throttle allows sample at +251ms (> 250ms)");
        check(!throttle.shouldSample(1400u),
              "rangefinder throttle resets window from last sample tick");
    }

    // SDECrosshair::vtable[1] (0x0043FB67) init defaults, vtable[5]/[7]/[9]/[11],
    // and SDEDinoBait/SDEStasisMine::vtable[5] (0x00441EE3 / 0x0044319A).
    {
        auto ch = initCrosshairState();
        check(std::string_view(ch.modelSource) == "ModelFiles" &&
                  std::string_view(ch.modelClass) == "Weapons" &&
                  std::string_view(ch.modelName) == "Crosshair" &&
                  std::string_view(ch.initialAnim) == "Normal",
              "initCrosshairState matches ModelFiles/Weapons/Crosshair & Normal anim");
        check(ch.modelScale == 16.0f && ch.defaultAlpha == 1.0f &&
                  ch.handle == -1 && isCrosshairFlagActive(ch.flags) &&
                  ch.slotA4 == 0u && ch.slotA8 == 0u,
              "initCrosshairState matches scale 16.0f, alpha 1.0f, handle -1, active flag");
        ch.setSlotA4(0x1234u);
        ch.setSlotA8(0x5678u);
        check(ch.slotA4 == 0x1234u && ch.slotA8 == 0x5678u,
              "CrosshairInitState slotA4/slotA8 setters mirror vtable[7]/[9]");
        check(computeCrosshairVtable5() == 0 &&
                  computeDeployableVtable5() == 1 &&
                  !isEquipSharedVtable11(),
              "crosshair/deployable vtable[5] (0 vs 1) and shared vtable[11] (false)");

        // SDEDinoBait/SDEStasisMine/SDWFoam::vtable[1] (0x0045F1F0..0x0045F3B1)
        // and shared equipment vtable[8]/[12]/[14]/[15..18].
        auto eq = initEquipBaseState();
        bool zeroesOk = true;
        for (std::uint32_t v : eq.transformZeroes) {
            if (v != 0u) zeroesOk = false;
        }
        check(std::string_view(eq.modelSource) == "ModelFiles" &&
                  std::string_view(eq.initialAnim) == "Normal" &&
                  eq.modelScale == 16.0f && eq.defaultAlpha == 1.0f &&
                  eq.handle == -1 && zeroesOk &&
                  eq.stateWord60 == 0 && eq.stateWord62 == 0 &&
                  eq.flags == 0u && !isCrosshairFlagActive(eq.flags),
              "initEquipBaseState matches shared vtable[1] defaults with flags=0");
        check(computeEquipSharedVtable8() == 1.0f &&
                  computeEquipSharedVtable12() == 0 &&
                  computeEquipSharedVtable14() == 1 &&
                  computeEquipSharedVtable15() == 0 &&
                  computeEquipSharedVtable16() == 0 &&
                  computeEquipSharedVtable17() == 0 &&
                  computeEquipSharedVtable18() == 0,
              "shared equipment vtable[8]/[12]/[14]/[15..18] return exact parity values");

        // SDWRifle::vtable[1] (0x00464C6A) and SDWTranqR::vtable[1] (0x0046689D)
        // scope attachment initialization parity.
        auto baseFail = initScopedWeaponAttachment(false, true, true, true);
        check(!baseFail.ok && !baseFail.attached && !baseFail.wroteTranqROffset3C,
              "initScopedWeaponAttachment returns early on base init failure");

        auto noScopeRifle = initScopedWeaponAttachment(true, false, false, false);
        check(noScopeRifle.ok && !noScopeRifle.attached && noScopeRifle.allocatedBytes == 0 &&
                  !noScopeRifle.wroteTranqROffset3C,
              "SDWRifle without hasScope succeeds without allocating scope object");

        auto missingModel = initScopedWeaponAttachment(true, true, false, false);
        check(!missingModel.ok && !missingModel.attached &&
                  missingModel.allocatedBytes == kScopeAttachmentObjectBytes &&
                  std::string_view(missingModel.modelSource) == "ModelFiles" &&
                  std::string_view(missingModel.modelClass) == "Equipment" &&
                  std::string_view(missingModel.modelName) == "Scope",
              "scoped weapon attachment fails cleanly when Scope model lookup returns null");

        auto tranqOk = initScopedWeaponAttachment(true, true, true, true);
        check(tranqOk.ok && tranqOk.attached &&
                  tranqOk.allocatedBytes == 0xA4u &&
                  tranqOk.wroteTranqROffset3C && tranqOk.tranqROffset3C == -4.0f &&
                  std::string_view(tranqOk.modelSource) == "ModelFiles" &&
                  std::string_view(tranqOk.modelClass) == "Equipment" &&
                  std::string_view(tranqOk.modelName) == "Scope",
              "SDWTranqR scope attachment writes -4.0f offset and allocates 0xA4 bytes");

        // SDWShrink::vtable[1] (0x004656FA), vtable[4] (0x00465A8D), vtable[16] (0x00465E87),
        // SDWStasis::vtable[1] (0x004663D6), and SDWRail::vtable[1] (0x00463D3B) parity.
        auto shrinkBaseFail = initShrinkWeaponAttachment(false, true);
        check(!shrinkBaseFail.ok && !shrinkBaseFail.attached && shrinkBaseFail.allocatedBytes == 0,
              "initShrinkWeaponAttachment returns early on base init failure");

        auto shrinkMissing = initShrinkWeaponAttachment(true, false);
        check(!shrinkMissing.ok && !shrinkMissing.attached &&
                  shrinkMissing.allocatedBytes == 0xA4u &&
                  std::string_view(shrinkMissing.modelSource) == "ModelFiles" &&
                  std::string_view(shrinkMissing.modelClass) == "Weapons" &&
                  std::string_view(shrinkMissing.modelName) == "shrink_arc",
              "initShrinkWeaponAttachment fails cleanly when shrink_arc model lookup returns null");

        auto shrinkOk = initShrinkWeaponAttachment(true, true);
        check(shrinkOk.ok && shrinkOk.attached &&
                  shrinkOk.allocatedBytes == 0xA4u &&
                  shrinkOk.parentTableSlots == 2u &&
                  shrinkOk.parentTableBytes == 8u,
              "SDWShrink arc attachment allocates 0xA4 bytes and 2-slot parent table");

        check(!isShrinkArcVisible(1, 0x1u),
              "SDWShrink arc hidden when weaponState != 2");
        check(!isShrinkArcVisible(2, 0x0u),
              "SDWShrink arc hidden when flags188 bit 0 is clear");
        check(isShrinkArcVisible(2, 0x3u),
              "SDWShrink arc visible when weaponState == 2 and flags188 bit 0 is set");

        auto shrinkStopIdle = planShrinkWeaponStop(0);
        check(shrinkStopIdle.stopSoundHandleF8 && !shrinkStopIdle.stopAnimModel04 &&
                  shrinkStopIdle.callBaseStop,
              "SDWShrink::vtable[16] skips anim stop when animState != 1");
        auto shrinkStopActive = planShrinkWeaponStop(1);
        check(shrinkStopActive.stopSoundHandleF8 && shrinkStopActive.stopAnimModel04 &&
                  shrinkStopActive.callBaseStop,
              "SDWShrink::vtable[16] stops anim when animState == 1");

        auto stasisFail = initStasisWeapon(false);
        check(!stasisFail.ok && !stasisFail.wroteFlag88 && stasisFail.flag88Value == 0u,
              "SDWStasis::vtable[1] returns early on base init failure");
        auto stasisOk = initStasisWeapon(true);
        check(stasisOk.ok && stasisOk.wroteFlag88 && stasisOk.flag88Value == 1u,
              "SDWStasis::vtable[1] sets [[this+0x18C]+0x88] = 1 on success");

        check(std::string_view(kRailLoopSoundCategory) == "Weapon" &&
                  std::string_view(kRailLoopSoundName) == "ws-railgun-loop" &&
                  kRailLoopSoundOffset == 0x1A4u &&
                  kShrinkLoopSoundOffset == 0x198u &&
                  kScopedHasScopeOffset == 0x198u &&
                  kScopedZoomFovOffset == 0x19Cu &&
                  kScopedZoomedOffset == 0x1A0u,
              "SDWRail/SDWShrink/scoped weapon offset constants match disassembly");

        // Shared scoped weapon vtable[2] (0x00463E2B / 0x00465025 / 0x00466C68).
        WeaponScopeState scoped;
        scoped.hasScope = false;
        scoped.zoomed = false;
        scoped.weaponState = 0;
        auto fovRes = dispatchScopedWeaponCommand(scoped, "zoomfov", 22);
        check(fovRes.handled && !fovRes.delegatedToBase && fovRes.returnValue == 22,
              "scoped vtable[2] zoomfov returns [this+0x19C]");
        auto zoomedOff = dispatchScopedWeaponCommand(scoped, "zoomed", 22);
        check(zoomedOff.handled && zoomedOff.returnValue == 0,
              "scoped vtable[2] zoomed returns 0 when not zoomed");
        auto useBlocked = dispatchScopedWeaponCommand(scoped, "usescope", 22);
        check(useBlocked.handled && !useBlocked.delegatedToBase && useBlocked.returnValue == 0,
              "scoped vtable[2] usescope returns 0 when hasScope == 0");
        auto loadRes = dispatchScopedWeaponCommand(scoped, "loadscope", 22);
        check(loadRes.handled && loadRes.returnValue == 1 && scoped.hasScope,
              "scoped vtable[2] loadscope sets hasScope = 1 and returns 1");
        scoped.zoomed = true;
        auto zoomedOn = dispatchScopedWeaponCommand(scoped, "zoomed", 22);
        check(zoomedOn.handled && zoomedOn.returnValue == 1,
              "scoped vtable[2] zoomed returns 1 when zoomed");
        scoped.weaponState = 3;
        auto useAfterCancel = dispatchScopedWeaponCommand(scoped, "usescope", 22);
        check(useAfterCancel.delegatedToBase && !scoped.zoomed,
              "scoped vtable[2] state 3 clears zoomed and delegates to base");
        scoped.zoomed = true;
        scoped.weaponState = 4;
        auto railUse = dispatchScopedWeaponCommand(scoped, "use", 22, true, true);
        check(railUse.triggeredRailUse && railUse.delegatedToBase && !scoped.zoomed,
              "SDWRail::vtable[2] triggers rail use pre-check and clears zoomed on state 4");
        auto nonRailUse = dispatchScopedWeaponCommand(scoped, "use", 22, false, true);
        check(!nonRailUse.triggeredRailUse && nonRailUse.delegatedToBase,
              "non-rail scoped vtable[2] does not trigger rail use pre-check");

        // Looping weapon sound vtable[17]/[18] plans.
        auto railStart = planRailLoopStart();
        check(railStart.callBaseFirst && railStart.playLoop && !railStart.stopSound &&
                  railStart.soundHandleOffset == 0x1A4u && railStart.returnValue == 0,
              "SDWRail::vtable[17] starts loop on [this+0x1A4] after base call");
        auto railStop = planRailLoopStop();
        check(railStop.callBaseFirst && !railStop.playLoop && railStop.stopSound &&
                  railStop.soundHandleOffset == 0x1A4u && railStop.returnValue == 0,
              "SDWRail::vtable[18] stops sound on [this+0x1A4] after base call");
        auto shrinkStart = planShrinkLoopStart();
        check(shrinkStart.callBaseFirst && shrinkStart.playLoop && !shrinkStart.stopSound &&
                  shrinkStart.soundHandleOffset == 0x198u && shrinkStart.returnValue == 0,
              "SDWShrink::vtable[17] starts loop on [this+0x198] after base call");
        auto shrinkStop = planShrinkLoopStop();
        check(shrinkStop.callBaseFirst && !shrinkStop.playLoop && shrinkStop.stopSound &&
                  shrinkStop.soundHandleOffset == 0x198u && shrinkStop.returnValue == 0,
              "SDWShrink::vtable[18] stops sound on [this+0x198] after base call");
    }

    // Shared equipment/weapon vtable[2] query dispatch (0x00461156),
    // vtable[13] fire/use gate (0x00461E14), and weapon vtable[5] (0x0043F7C0).
    {
        check(kEquipMaxAmmoOffset == 0x16Cu && kEquipCurrentAmmoOffset == 0x170u &&
                  kEquipSolidBarFlagOffset == 0x174u && kEquipNumClipsOffset == 0x180u &&
                  kEquipClipTypeOffset == 0x184u && kEquipBarModeMaxAmmo == 10,
              "shared equip vtable[2] offsets and bar-mode maxammo match disasm");
        check(kEquipEnergyCostOffset == 0x12Cu && kEquipCurrentEnergyOffset == 0x138u &&
                  kEquipCooldownMinOffset == 0x13Cu && kEquipCooldownTimerOffset == 0x144u &&
                  kEquipProjectileSpecOffset == 0x18Cu && kEquipProjectileObjectBytes == 0x1F0u,
              "shared equip vtable[13] offsets and projectile size match disasm");

        EquipQueryState qsDiscrete{true, 6, 3, 4, 2};
        auto qMaxD = dispatchEquipBaseQuery(qsDiscrete, "maxammo?");
        check(qMaxD.handled && qMaxD.returnValue == 6, "maxammo? returns [this+0x16C] when solidBar");
        auto qSolidD = dispatchEquipBaseQuery(qsDiscrete, "SOLIDBAR?");
        check(qSolidD.handled && qSolidD.returnValue == 1, "solidbar? returns 1 when solidBar");
        auto qClips = dispatchEquipBaseQuery(qsDiscrete, "numclips?");
        check(qClips.handled && qClips.returnValue == 4, "numclips? returns [this+0x180]");
        auto qType = dispatchEquipBaseQuery(qsDiscrete, "cliptype?");
        check(qType.handled && qType.returnValue == 2, "cliptype? returns [this+0x184]");
        auto qUnknown = dispatchEquipBaseQuery(qsDiscrete, "unknown?");
        check(!qUnknown.handled && qUnknown.returnValue == 0, "unknown query is not handled");

        EquipQueryState qsBar{false, 6, 0, 0, 0};
        auto qMaxB = dispatchEquipBaseQuery(qsBar, "maxammo?");
        check(qMaxB.handled && qMaxB.returnValue == 10, "maxammo? returns 10 when bar mode");
        auto qSolidB = dispatchEquipBaseQuery(qsBar, "solidbar?");
        check(qSolidB.handled && qSolidB.returnValue == 0, "solidbar? returns 0 when bar mode");

        check(evaluateEquipUseGate(true, 0.2f, 0.5f, 3, 0.0f, 0.0f) ==
                  EquipUseGateOutcome::BlockedCooldown,
              "vtable[13] solid mode blocks when cooldown < min");
        check(evaluateEquipUseGate(true, 0.5f, 0.5f, 0, 0.0f, 0.0f) ==
                  EquipUseGateOutcome::BlockedNoAmmo,
              "vtable[13] solid mode blocks when ammo <= 0");
        check(evaluateEquipUseGate(true, 0.5f, 0.5f, 1, 0.0f, 0.0f) ==
                  EquipUseGateOutcome::ReadyToFire,
              "vtable[13] solid mode fires when cooldown met and ammo > 0");

        check(evaluateEquipUseGate(false, 0.1f, 0.5f, 0, 10.0f, 1.0f) ==
                  EquipUseGateOutcome::BlockedCooldown,
              "vtable[13] energy mode blocks when cooldown < min");
        check(evaluateEquipUseGate(false, 0.5f, 0.5f, 0, 0.9f, 1.0f) ==
                  EquipUseGateOutcome::BlockedLowEnergy,
              "vtable[13] energy mode blocks when energy < cost");
        check(evaluateEquipUseGate(false, 0.5f, 0.5f, 0, 1.0f, 1.0f) ==
                  EquipUseGateOutcome::ReadyToFire,
              "vtable[13] energy mode fires when cooldown met and energy >= cost");

        check(computeWeaponSharedVtable5() == 1,
              "shared weapon vtable[5] (0x0043F7C0) returns 1");

        // Shared equipment vtable[3]/[7]/[9], SDECrosshair::vtable[12],
        // SDECrosshair::vtable[2] offsets, and SDWShrink::vtable[15] spawn plan.
        check(kEquipNameOffset == 0x7Cu, "shared equipment vtable[3] name offset is 0x7C");
        check(dispatchEquipName("Binoculars") == "Binoculars",
              "shared equipment vtable[3] copies name at [this+0x7C]");
        check(isEquipSharedVtable7NoOp() && isEquipSharedVtable9NoOp(),
              "shared equipment vtable[7]/[9] are no-op stubs (0x0043BEE0/0x0043BF20)");
        check(isCrosshairVtable12NoOp(),
              "SDECrosshair::vtable[12] is a no-op stub (0x00441840)");

        check(kCrosshairScopeActiveOffset == 0xB0u &&
                  kCrosshairBinocActiveOffset == 0xB4u &&
                  kCrosshairScopeFovIntOffset == 0xC8u,
              "SDECrosshair::vtable[2] field offsets match 0x00441116");

        check(kEquipOwnerOffset == 0x84u &&
                  kProjectileOwnerOffset == 0x1B4u &&
                  kProjectileSpecModelNameOffset == 0x10u &&
                  kProjectileSpecModelClassOffset == 0x14u &&
                  std::string(kShrinkProjectileModelSource) == "ModelFiles",
              "SDWShrink::vtable[15] offsets and model source match 0x00465B1F");
        const auto shrinkFail = planShrinkProjectileSpawn(false, "Projectiles", "shrink_bolt");
        check(!shrinkFail.allocated && !shrinkFail.copyOwner && !shrinkFail.invokeModelInitVtable7,
              "SDWShrink::vtable[15] returns empty plan when alloc fails");
        const auto shrinkOk = planShrinkProjectileSpawn(true, "Projectiles", "shrink_bolt");
        check(shrinkOk.allocated && shrinkOk.allocatedBytes == 0x1F0u &&
                  shrinkOk.copyOwner && shrinkOk.srcOwnerOffset == 0x84u &&
                  shrinkOk.dstOwnerOffset == 0x1B4u &&
                  shrinkOk.invokeModelInitVtable7 &&
                  std::string(shrinkOk.modelSource) == "ModelFiles" &&
                  shrinkOk.modelClass == "Projectiles" &&
                  shrinkOk.modelName == "shrink_bolt",
              "SDWShrink::vtable[15] populates 0x1F0 alloc, owner copy, and model init");

        // Shared equipment constant-return virtual stubs.
        check(dispatchEquipSharedVtable12() == 0 &&
                  dispatchEquipSharedVtable14() == 1 &&
                  dispatchEquipSharedVtable15() == 0 &&
                  dispatchEquipSharedVtable16() == 0 &&
                  dispatchEquipSharedVtable17() == 0 &&
                  dispatchEquipSharedVtable18() == 0,
              "shared equipment vtable[12/14/15/16/17/18] stubs match 0x0043BF40..0x00462A62");

        // SRailTrail::vtable[24] (0x00464520, vt=0x005C21C8).
        check(kRailTrailFrameMs == 100u &&
                  kRailTrailMaxFrames == 11u &&
                  kRailTrailStartMsOffset == 0x1ACu &&
                  kRailTrailLastFrameOffset == 0x1B0u &&
                  kRailTrailTableOffset == 0x1B4u &&
                  std::string(kRailTrailTextureName) == "rail_trail",
              "SRailTrail::vtable[24] constants and offsets match 0x00464520");
        const auto trailSame = planRailTrailTick(1250u, 1000u, 2u);
        check(trailSame.unchanged && !trailSame.emitFrame && !trailSame.removeTrail &&
                  trailSame.frameIndex == 2u && trailSame.nextLastFrame == 2u,
              "SRailTrail::vtable[24] no-ops when frame index is unchanged");
        const auto trailAdvance = planRailTrailTick(1350u, 1000u, 2u);
        check(!trailAdvance.unchanged && trailAdvance.emitFrame && !trailAdvance.removeTrail &&
                  trailAdvance.frameIndex == 3u && trailAdvance.nextLastFrame == 3u &&
                  std::string(trailAdvance.textureName) == "rail_trail",
              "SRailTrail::vtable[24] emits rail_trail frame when step < 11");
        const auto trailLast = planRailTrailTick(2099u, 1000u, 9u);
        check(trailLast.emitFrame && !trailLast.removeTrail &&
                  trailLast.frameIndex == 10u && trailLast.nextLastFrame == 10u,
              "SRailTrail::vtable[24] emits final frame index 10");
        const auto trailDone = planRailTrailTick(2100u, 1000u, 10u);
        check(!trailDone.unchanged && !trailDone.emitFrame && trailDone.removeTrail &&
                  trailDone.frameIndex == 11u && trailDone.nextLastFrame == 10u,
              "SRailTrail::vtable[24] removes trail when step >= 11");

        // Shared equipment vtable[6] (0x0045F194) ammo/charge readout.
        check(kEquipChargeReadoutScale == 10.0f &&
                  dispatchEquipAmmoReadout(true, 7, 0.2f) == 7 &&
                  dispatchEquipAmmoReadout(true, 0, 0.9f) == 0 &&
                  dispatchEquipAmmoReadout(true, -3, 0.9f) == 0 &&
                  dispatchEquipAmmoReadout(false, 7, 0.78f) == 7 &&
                  dispatchEquipAmmoReadout(false, 7, 1.0f) == 10,
              "Shared equipment vtable[6] ammo/charge readout matches 0x0045F194");

        // Shared equipment vtable[19] (0x00462A79).
        check(kEquipStateTimerOffset == 0x160u &&
                  kEquipFlagsOffset == 0x188u &&
                  kEquipFlagBit1 == 0x2u,
              "Shared equipment vtable[19] offsets and mask match 0x00462A79");
        const auto v19Full = dispatchEquipSharedVtable19(0x0Fu, 10, 10);
        check(v19Full.nextFlags == 0x0Du && !v19Full.clearedState && v19Full.returnValue == 1,
              "Shared equipment vtable[19] clears bit 1 and returns 1 when full");
        const auto v19Low = dispatchEquipSharedVtable19(0x06u, 3, 10);
        check(v19Low.nextFlags == 0x04u && v19Low.clearedState &&
                  v19Low.clearedOffset == 0x160u && v19Low.returnValue == 0,
              "Shared equipment vtable[19] clears [this+0x160] and returns 0 when below max");

        // SDWShrink::vtable[16] (0x00465E87).
        check(kShrinkSoundHandleOffset == 0xF8u && kShrinkAnimObjectOffset == 0x04u,
              "SDWShrink::vtable[16] offsets match 0x00465E87");
        const auto shrinkActive = planShrinkVtable16(1);
        check(shrinkActive.stopSoundLoop && shrinkActive.soundHandleOffset == 0xF8u &&
                  shrinkActive.animIsActive && shrinkActive.stopAnimIfActive &&
                  shrinkActive.baseReturnValue == 0,
              "SDWShrink::vtable[16] stops sound loop and active anim, returns 0");
        const auto shrinkIdle = planShrinkVtable16(0);
        check(shrinkIdle.stopSoundLoop && !shrinkIdle.animIsActive &&
                  !shrinkIdle.stopAnimIfActive && shrinkIdle.baseReturnValue == 0,
              "SDWShrink::vtable[16] skips anim stop when state != 1, returns 0");

        const auto baitEmpty = planDinoBaitDeploy(0);
        check(!baitEmpty.allowed && baitEmpty.allocatedBytes == 0,
              "SDEDinoBait::vtable[13] blocks deploy when count <= 0");
        const auto baitFirst = planDinoBaitDeploy(3);
        check(baitFirst.allowed && baitFirst.allocatedBytes == 0x1F8u &&
                  baitFirst.slotIndex == 0 && baitFirst.slotOffset == 0x194u &&
                  baitFirst.forwardDistance == 5.0f && baitFirst.throwParam == 2.0f &&
                  baitFirst.entityName &&
                  std::string_view(baitFirst.entityName) == "SDEDinoBait",
              "SDEDinoBait::vtable[13] allocates 0x1F8 into slot 0 (+0x194) at 5.0m");
        const auto baitLast = planDinoBaitDeploy(1);
        check(baitLast.allowed && baitLast.slotIndex == 2 &&
                  baitLast.slotOffset == 0x19Cu,
              "SDEDinoBait::vtable[13] stores final bait at slot 2 (+0x19C)");

        const auto mineEmpty = planStasisMineDeploy(0);
        check(!mineEmpty.allowed && mineEmpty.showItemUsedDialog &&
                  mineEmpty.dialogKey &&
                  std::string_view(mineEmpty.dialogKey) == "screens.scr:itemuseddialog" &&
                  mineEmpty.dialogDurationMs == 5000u,
              "SDEStasisMine::vtable[13] shows itemuseddialog for 5000ms at count 0");
        const auto mineReady = planStasisMineDeploy(2);
        check(mineReady.allowed && mineReady.nextCount == 1 &&
                  mineReady.allocatedBytes == 0x200u &&
                  mineReady.forwardDistance == 5.0f &&
                  mineReady.copyOwnerAndConfig && mineReady.clearMineState,
              "SDEStasisMine::vtable[13] decrements count, allocates 0x200, copies owner/config");

        DinoBaitReclaimState baitState;
        baitState.remainingCount = 0;
        baitState.slots = {0x1111u, 0x2222u, 0x3333u};
        const auto recSlot1 = reclaimDinoBait(baitState, 0x2222u);
        check(recSlot1.returnValue == 1 && recSlot1.newCount == 1 &&
                  recSlot1.clearedSlot == 1 && recSlot1.clearedOffset == 0x198u &&
                  baitState.slots[0] == 0x1111u && baitState.slots[1] == 0u &&
                  baitState.slots[2] == 0x3333u,
              "Reclaimer::vtable[2] increments count and clears matching DinoBait slot 1 (+0x198)");
        const auto recSlot2 = reclaimDinoBait(baitState, 0x3333u);
        check(recSlot2.returnValue == 1 && recSlot2.newCount == 2 &&
                  recSlot2.clearedSlot == 2 && recSlot2.clearedOffset == 0x19Cu &&
                  baitState.slots[2] == 0u,
              "Reclaimer::vtable[2] clears matching DinoBait slot 2 (+0x19C)");
        const auto recMiss = reclaimDinoBait(baitState, 0x9999u);
        check(recMiss.returnValue == 1 && recMiss.newCount == 3 &&
                  recMiss.clearedSlot == -1 && baitState.slots[0] == 0x1111u,
              "Reclaimer::vtable[2] increments count and returns 1 when handle not found");

        StasisMineReclaimState mineState;
        mineState.remainingCount = 0;
        mineState.handle = 0x4444u;
        const auto recMine = reclaimStasisMine(mineState);
        check(recMine.returnValue == 1 && recMine.newCount == 1 &&
                  recMine.clearedSlot == 0 && recMine.clearedOffset == 0x194u &&
                  mineState.remainingCount == 1 && mineState.handle == 0u,
              "Reclaimer::vtable[4] increments count, clears StasisMine handle (+0x194), returns 1");
    }

    // SDECrosshair::vtable[2] (0x0044125C, VA 0x005F1DB4) "yes"/"no" parsing.
    check(optics.executeConsoleCommand("setbinoc yes") && optics.isBinocActive(),
          "setbinoc yes activates binoculars");
    check(optics.executeConsoleCommand("setbinoc NO") && optics.mode() == OpticsMode::None,
          "setbinoc NO clears binoculars");
    check(optics.executeConsoleCommand("setscope yes") && optics.isScopeActive(),
          "setscope yes activates scope");
    check(optics.executeConsoleCommand("setscope no") && optics.mode() == OpticsMode::None,
          "setscope no clears scope");
    check(optics.executeConsoleCommand("setscope 1") && optics.isScopeActive(),
          "setscope 1 restored for snapshot integration check");

    // Snapshot integration & scope overlay.
    HudSnapshot snap{};
    optics.applyToSnapshot(snap);
    check(snap.reticleMode == ReticleMode::Scope && snap.binocTarget.active &&
              snap.binocTarget.targetName == "Triceratops" &&
              std::fabs(snap.binocTarget.distanceMeters - 142.4f) < 1e-3f,
          "applyToSnapshot populates scope reticleMode and binocTarget telemetry");
    const auto scopeOverlay = optics.buildOverlayLayout(1024.0f, 768.0f);
    check(scopeOverlay.sprites.size() == 1 &&
              scopeOverlay.sprites[0].textureStem == kScopeOverlayStem,
          "scope overlay uses scope STX stem");
    optics.setScope(false);
    optics.applyToSnapshot(snap);
    check(snap.reticleMode == ReticleMode::Default && !snap.binocTarget.active,
          "disabling scope resets snapshot reticleMode and binocTarget");

    // SDWRail/SDWRifle/SDWTranqR vtable[2] scoped-weapon state parity
    // (0x00463E2B / 0x00465025 / 0x00466C68).
    {
        WeaponScopeState ws;
        check(!ws.hasScope && !ws.queryZoomed(),
              "WeaponScopeState starts unloaded and unzoomed");
        check(!ws.useScope(true) && !ws.queryZoomed(),
              "usescope refuses zoom when hasScope==false");
        check(ws.loadScope() == 1 && ws.hasScope,
              "loadscope sets hasScope=true and returns 1");
        ws.zoomFov = 18;
        check(ws.queryZoomFov() == 18,
              "zoomfov returns configured FOV integer");
        check(ws.useScope(true) && ws.queryZoomed(),
              "usescope zooms after loadscope");
        ws.setWeaponState(kWeaponScopeCancelStateA);
        check(!ws.queryZoomed(),
              "weapon state 3 forcibly clears zoomed");
        ws.setWeaponState(0);
        check(ws.useScope(true) && ws.queryZoomed(),
              "usescope zooms again when weapon state returns to 0");
        ws.setWeaponState(kWeaponScopeCancelStateB);
        check(!ws.queryZoomed(),
              "weapon state 4 forcibly clears zoomed");
    }

    // OpticsState unloadScope / loadscope / weapon state cancellation.
    {
        OpticsState gated;
        gated.unloadScope();
        check(!gated.hasScopeLoaded() && !gated.executeConsoleCommand("usescope 1") &&
                  !gated.isScopeActive(),
              "OpticsState rejects usescope 1 when scope is unloaded");
        gated.setScope(true);
        check(!gated.isScopeActive(),
              "OpticsState setScope(true) is a no-op when scope is unloaded");
        check(gated.executeConsoleCommand("loadscope") && gated.hasScopeLoaded() &&
                  gated.executeConsoleCommand("usescope 1") && gated.isScopeActive(),
              "loadscope command enables usescope 1");
        gated.setWeaponState(kWeaponScopeCancelStateA);
        check(!gated.isScopeActive(),
              "OpticsState clears active scope on weapon state 3");
        gated.setWeaponState(0);
        gated.setScope(true);
        check(gated.isScopeActive(),
              "OpticsState allows scope again at weapon state 0");
        gated.setWeaponState(kWeaponScopeCancelStateB);
        check(!gated.isScopeActive(),
              "OpticsState clears active scope on weapon state 4");
    }
}

void testHudFontAtlas() {
    using namespace pp::hud;

    check(std::string(kFontLargeName) == "f_16" &&
              std::string(kFontSmallName) == "f_11" &&
              kSFontScaleFactor == 0.7,
          "SFont identifiers and 0.7 scale constant match PrimalPrey.exe");

    auto large = BitmapFontAtlas::makeDefaultLarge();
    auto small = BitmapFontAtlas::makeDefaultSmall();
    check(large.name() == "f_16" && small.name() == "f_11" &&
              large.lineHeight() > small.lineHeight(),
          "default large/small fonts have expected names and line heights");

    // Per-glyph override affects measurement.
    GlyphMetrics wide{};
    wide.ch = 'W';
    wide.width = 16.0f;
    wide.height = 16.0f;
    wide.advanceX = 18.0f;
    large.setGlyph(wide);
    check(large.findGlyph('W') != nullptr &&
              near(large.measureTextWidth("WA"), 18.0f + 9.0f),
          "custom glyph advanceX overrides fallback metrics");
    check(near(large.measureTextWidth("A\nWW"), 36.0f),
          "measureTextWidth returns widest line across newlines");

    // Word wrap & explicit newline handling.
    BitmapFontAtlas fixed("fixed", {8.0f, 12.0f, 10.0f, 14.0f});
    const auto wrapped = fixed.wrapLines("alpha beta\ngamma", 60.0f, 1.0f, true);
    check(wrapped.size() == 3 && wrapped[0] == "alpha" &&
              wrapped[1] == "beta" && wrapped[2] == "gamma",
          "wrapLines wraps on word boundaries and preserves explicit newlines");

    // Force-break overlong single word.
    const auto broken = fixed.wrapLines("ABCDEFG", 30.0f, 1.0f, true);
    check(broken.size() == 3 && broken[0] == "ABC" &&
              broken[1] == "DEF" && broken[2] == "G",
          "wrapLines force-breaks words wider than maxWidth");

    // Alignment and vertical clipping.
    TextBoxStyle centerClip{};
    centerClip.alignH = TextAlignH::Center;
    centerClip.alignV = TextAlignV::Middle;
    centerClip.clipToRect = true;
    centerClip.idPrefix = "box";
    const auto box = fixed.layoutTextBox("HI\nOK", {10.0f, 20.0f, 100.0f, 40.0f}, centerClip);
    check(!box.truncated && box.textCommands.size() == 2 &&
              near(box.textCommands[0].x, 50.0f) &&
              near(box.textCommands[0].y, 26.0f) &&
              near(box.textCommands[1].y, 40.0f),
          "layoutTextBox centers lines horizontally and vertically");

    const auto clipped = fixed.layoutTextBox("L1\nL2\nL3", {0.0f, 0.0f, 80.0f, 28.0f}, centerClip);
    check(clipped.truncated && clipped.textCommands.size() < 3,
          "layoutTextBox clips lines outside bounds when clipToRect is enabled");

    // Sprite-backed digit atlas from HudSpriteCatalog.
    HudSpriteCatalog synthCatalog;
    for (int d = 0; d <= 9; ++d) {
        synthCatalog.addEntry({"hud_icon_" + std::to_string(d), "", 64, 64, 1, true});
    }
    BitmapFontAtlas digits("digits");
    check(digits.populateDigitsFromCatalog(synthCatalog, 0.25f) == 10,
          "populateDigitsFromCatalog loads 10 digit glyphs");
    TextBoxStyle digitStyle{};
    digitStyle.alignH = TextAlignH::Right;
    digitStyle.wordWrap = false;
    digitStyle.idPrefix = "ammo";
    const auto spriteBox = digits.layoutSpriteTextBox("42", {0.0f, 0.0f, 100.0f, 32.0f}, digitStyle);
    check(spriteBox.spriteCommands.size() == 2 &&
              spriteBox.spriteCommands[0].textureStem == "hud_icon_4" &&
              spriteBox.spriteCommands[1].textureStem == "hud_icon_2" &&
              near(spriteBox.spriteCommands[0].rect.x, 68.0f) &&
              near(spriteBox.spriteCommands[1].rect.x, 84.0f) &&
              near(spriteBox.spriteCommands[0].rect.w, 16.0f),
          "layoutSpriteTextBox right-aligns scaled digit sprites");
}

void testHudCallBox() {
    using namespace pp::hud;

    check(std::string(kCallBoxSwitchSoundStem) == "callbox-changecall-switch",
          "SDECallBox switch sound stem");
    check(std::string(kCallBoxLoopSoundStem) == "callbox-loop",
          "SDECallBox loop sound stem");
    check(makeCallBoxRoarStem("TRex") == "As-TRex-roar",
          "makeCallBoxRoarStem formats As-<Dino>-roar");
    check(makeCallBoxRoarStem("").empty(), "makeCallBoxRoarStem empty guard");

    CallBoxState cb;
    cb.setTargets(makeDefaultCallBoxTargets());
    cb.setCallDurationSec(2.0);
    check(cb.targets().size() == 9, "default callbox target count == 9");
    check(kCallBoxDefaultRangeMeters == 100.0f &&
              near(cb.targets()[0].lureRangeMeters, kCallBoxDefaultRangeMeters, 1e-3f),
          "default callbox targets use Equip.sss Range 100.0f");
    check(cb.phase() == CallBoxPhase::Inactive && !cb.isEquipped(),
          "callbox starts inactive");
    check(!cb.triggerCall(), "cannot trigger call while unequipped");

    HudScreenState screens;
    cb.equip(&screens);
    check(cb.phase() == CallBoxPhase::Idle && cb.isEquipped() &&
              std::string(callBoxPhaseName(cb.phase())) == "stand",
          "equip moves callbox to stand/idle phase");
    check(screens.isVisible(ScreenLayoutSlot::HudCallbox),
          "equip shows screens.scr:hudcallbox");

    // Cycle next emits Switch event.
    check(cb.selectByName("Quetzalcoatlus"), "selectByName Quetzalcoatlus");
    check(cb.selectedTarget() != nullptr && cb.selectedTarget()->isSpecialGroup,
          "Quetzalcoatlus flagged as special group");
    auto events = cb.drainAudioEvents();
    check(events.size() == 1 &&
              events[0].kind == CallBoxAudioEventKind::Switch &&
              events[0].stem == kCallBoxSwitchSoundStem &&
              events[0].dinoName == "Quetzalcoatlus",
          "select emits callbox-changecall-switch");

    // Trigger call emits LoopStart + Roar.
    check(cb.triggerCall(), "triggerCall succeeds when equipped");
    check(cb.isCalling() && std::string(callBoxPhaseName(cb.phase())) == "call",
          "triggerCall enters call phase");
    events = cb.drainAudioEvents();
    check(events.size() == 2 &&
              events[0].kind == CallBoxAudioEventKind::LoopStart &&
              events[0].stem == kCallBoxLoopSoundStem && events[0].loop &&
              events[1].kind == CallBoxAudioEventKind::Roar &&
              events[1].stem == "As-Quetzalcoatlus-roar",
          "triggerCall emits LoopStart + As-Quetzalcoatlus-roar");

    // HudSnapshot sync + layout.
    HudSnapshot snap;
    cb.applyToSnapshot(snap);
    check(snap.callboxActive && snap.callboxText == "Quetzalcoatlus [CALL]",
          "applyToSnapshot reflects active calling state");

    HudConfig cfg;
    const HudScreenAnchors anchors = computeHudScreenAnchors(cfg.viewportWidth, cfg.viewportHeight);
    const auto layout = cb.buildLayout(cfg, anchors);
    check(layout.visible && layout.sprites.size() == 2 && layout.texts.size() == 3,
          "calling layout emits panel, progress bar, title, group, and phase");

    // Advance past call duration -> auto-stops and emits LoopStop.
    check(!cb.update(1.0), "call still active at 1.0s < 2.0s");
    check(cb.update(1.5), "call auto-stops at 2.5s >= 2.0s");
    check(cb.phase() == CallBoxPhase::Idle, "auto-stop returns to idle");
    events = cb.drainAudioEvents();
    check(events.size() == 1 &&
              events[0].kind == CallBoxAudioEventKind::LoopStop &&
              events[0].stem == kCallBoxLoopSoundStem,
          "auto-stop emits LoopStop");

    // Console commands + unequip.
    check(cb.executeCommand("callbox select TRex", &screens), "cmd select TRex");
    check(cb.executeCommand("callbox use", &screens), "cmd use");
    check(cb.isCalling(), "cmd use enters calling state");
    check(cb.executeCommand("callbox off", &screens), "cmd off");
    check(!cb.isEquipped() && !screens.isVisible(ScreenLayoutSlot::HudCallbox),
          "cmd off hides hudcallbox and unequips");
    events = cb.drainAudioEvents();
    check(!events.empty() && events.back().kind == CallBoxAudioEventKind::LoopStop,
          "unequip while calling emits LoopStop");
    check(!cb.executeCommand("callbox bogus"), "invalid callbox command returns false");
}

void testCallBoxAudioBridge() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100);
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(makeConstClip(kCallBoxSwitchSoundStem, 22050, 128, 8000));
    runtime.bank().addClip(makeConstClip(kCallBoxLoopSoundStem, 22050, 256, 6000));
    runtime.bank().addClip(makeConstClip("As-TRex-roar", 22050, 512, 12000));
    runtime.bank().addClip(makeConstClip("As-Quetzalcoatlus-roar", 22050, 512, 12000));
    runtime.populateDefaultCues();

    HudSnapshot snap;
    snap.areaLimitations.valid = true;
    snap.areaLimitations.soundPct = 50.0f;
    runtime.update(snap, 0.016);

    CallBoxState cb;
    cb.setTargets(makeDefaultCallBoxTargets());
    cb.setCallDurationSec(2.0);
    cb.equip();

    // Switch event dispatches callbox-changecall-switch scaled by AreaLimitations.
    check(cb.selectByName("TRex"), "callbox bridge selects TRex");
    auto res = runtime.dispatchCallBox(cb);
    check(res.size() == 1 && res[0].ok() && res[0].stem == kCallBoxSwitchSoundStem,
          "dispatchCallBox plays callbox-changecall-switch");
    check(near(res[0].gains.leftGain, 0.75f * 0.5f, 1e-3f) &&
              near(res[0].gains.rightGain, 0.75f * 0.5f, 1e-3f),
          "dispatchCallBox applies AreaLimitations soundPct scaling");
    check(runtime.activeCallBoxLoop() == kInvalidVoice,
          "Switch event does not set activeCallBoxLoop");

    // triggerCall dispatches LoopStart + Roar.
    check(cb.triggerCall(), "callbox bridge triggerCall");
    res = runtime.dispatchCallBox(cb);
    check(res.size() == 2 && res[0].ok() && res[0].stem == kCallBoxLoopSoundStem &&
              res[1].ok() && res[1].stem == "as-trex-roar",
          "dispatchCallBox plays callbox-loop and As-TRex-roar");
    const VoiceHandle firstLoop = runtime.activeCallBoxLoop();
    check(firstLoop != kInvalidVoice && mixer.isPlaying(firstLoop),
          "activeCallBoxLoop tracks playing loop voice");
    check(near(runtime.callBoxLoopGain(), kCallBoxLoopBaseGain * 0.5f, 1e-3f),
          "callBoxLoopGain reflects AreaLimitations soundPct scaling at start");
    check(runtime.stats().dispatchedCallBoxEvents == 3,
          "SoundRuntime counts dispatched callbox events");

    // Changing Sfx bus gain and AreaLimitations live-scales the active callbox loop.
    snap.areaLimitations.soundPct = 25.0f;
    runtime.buses().setBusGain(AudioBus::Sfx, 0.5f);
    runtime.update(snap, 0.016, {}, 0.0f, &mixer);
    check(near(runtime.callBoxLoopGain(), kCallBoxLoopBaseGain * 0.125f, 1e-3f),
          "SoundRuntime::update live-scales active callbox loop by Sfx bus * area soundPct");
    const std::string cbShow = runtime.formatSoundStatus();
    check(cbShow.find("cb_loop=1") != std::string::npos &&
              cbShow.find("cb_gain=0.1") != std::string::npos,
          "SOUND SHOW reports cb_loop=1 and scaled cb_gain");
    runtime.buses().setBusGain(AudioBus::Sfx, 1.0f);
    snap.areaLimitations.soundPct = 50.0f;

    // External backend stop clears stale activeCallBoxLoop handle on next update.
    mixer.stop(firstLoop);
    runtime.update(snap, 0.016, {}, 0.0f, &mixer);
    check(runtime.activeCallBoxLoop() == kInvalidVoice && near(runtime.callBoxLoopGain(), 0.0f, 1e-4f),
          "SoundRuntime::update prunes stale callbox loop handle after external stop");

    // Re-start and confirm LoopStop emits cleanly and terminates the looping voice.
    check(cb.stopCall(), "callbox bridge stopCall resets state before restart");
    runtime.dispatchCallBox(cb);
    check(cb.triggerCall(), "callbox bridge triggerCall restart");
    res = runtime.dispatchCallBox(cb);
    const VoiceHandle secondLoop = runtime.activeCallBoxLoop();
    check(secondLoop != kInvalidVoice && mixer.isPlaying(secondLoop),
          "activeCallBoxLoop tracks restarted loop voice");

    // Calling stopCall() emits LoopStop and terminates the looping voice.
    check(cb.stopCall(), "callbox bridge stopCall");
    res = runtime.dispatchCallBox(cb);
    check(res.empty(), "LoopStop does not append a play result");
    check(runtime.activeCallBoxLoop() == kInvalidVoice && !mixer.isPlaying(secondLoop),
          "LoopStop stops active callbox loop voice");

    // Repeated LoopStart without LoopStop replaces the previous loop voice cleanly.
    VoiceHandle loopVoice = kInvalidVoice;
    std::vector<CallBoxAudioEvent> doubleStart = {
        {CallBoxAudioEventKind::LoopStart, kCallBoxLoopSoundStem, "TRex", true, 150.0f},
        {CallBoxAudioEventKind::LoopStart, kCallBoxLoopSoundStem, "TRex", true, 150.0f},
    };
    const auto dblRes = dispatchCallBoxEvents(
        mixer, runtime.bank(), runtime.cues(), doubleStart, runtime.listener(), loopVoice, 1.0f);
    check(dblRes.size() == 2 && dblRes[0].ok() && dblRes[1].ok() &&
              !mixer.isPlaying(dblRes[0].handle) && mixer.isPlaying(dblRes[1].handle) &&
              loopVoice == dblRes[1].handle,
          "repeated LoopStart stops previous loop voice before starting new one");
    mixer.stop(loopVoice);

    // Status line includes cb_ev counter (Switch + LoopStart + Roar + restarted LoopStart + Roar).
    check(runtime.formatSoundStatus().find("cb_ev=5") != std::string::npos,
          "formatSoundStatus reports cb_ev count");

    // Reset stops any active callbox loop and clears stats.
    check(cb.triggerCall(), "callbox bridge re-trigger before reset");
    runtime.dispatchCallBox(cb);
    const VoiceHandle loopBeforeReset = runtime.activeCallBoxLoop();
    check(loopBeforeReset != kInvalidVoice && mixer.isPlaying(loopBeforeReset),
          "loop voice active before SoundRuntime::reset");
    runtime.reset();
    check(runtime.activeCallBoxLoop() == kInvalidVoice && !mixer.isPlaying(loopBeforeReset) &&
              runtime.stats().dispatchedCallBoxEvents == 0,
          "SoundRuntime::reset stops active callbox loop and resets cb_ev");
}

void testAudioBusController() {
    using namespace pp::audio;
    using namespace pp::hud;

    AudioBusController buses;
    check(near(buses.effectiveGain(AudioBus::Master), 1.0f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Sfx), 1.0f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Ambient), 1.0f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Music), 1.0f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Ui), 1.0f, 1e-5f) &&
              buses.isMusicEnabled(),
          "AudioBusController defaults to unity gain and music enabled");

    // Per-bus gain separation and clamping.
    buses.setBusGain(AudioBus::Master, 0.8f);
    buses.setBusGain(AudioBus::Sfx, 0.5f);
    buses.setBusGain(AudioBus::Ambient, 0.25f);
    buses.setBusGain(AudioBus::Music, 2.0f); // clamps to 1.0f
    buses.setBusGain(AudioBus::Ui, -0.5f);   // clamps to 0.0f
    check(near(buses.effectiveGain(AudioBus::Sfx), 0.4f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Ambient), 0.2f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Music), 0.8f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Ui), 0.0f, 1e-5f),
          "AudioBusController separates and clamps per-bus gains");

    // PrimalPrey.exe interfacemusic / snd_music commands.
    std::string msg;
    check(buses.executeCommand(kCmdSetInterfaceMusicOff, &msg) && msg == kMsgMusicOff &&
              !buses.interfaceMusicEnabled() &&
              near(buses.effectiveGain(AudioBus::Music), 0.0f, 1e-5f),
          "set interfacemusic 0 mutes music bus with engine message");
    check(buses.executeCommand(kCmdSetInterfaceMusicOn, &msg) && msg == kMsgMusicOn &&
              buses.interfaceMusicEnabled() &&
              near(buses.effectiveGain(AudioBus::Music), 0.8f, 1e-5f),
          "set interfacemusic 1 restores music bus with engine message");
    check(buses.executeCommand("set snd_music 0.5", &msg) && msg == kMsgMusicOn &&
              buses.sndMusicEnabled() &&
              near(buses.effectiveGain(AudioBus::Music), 0.4f, 1e-5f),
          "set snd_music 0.5 scales music bus");
    check(buses.executeCommand("snd_music 0", &msg) && msg == kMsgMusicOff &&
              !buses.sndMusicEnabled() &&
              near(buses.effectiveGain(AudioBus::Music), 0.0f, 1e-5f),
          "snd_music 0 disables music bus");
    check(buses.executeCommand("bus ui 0.75", &msg) &&
              near(buses.effectiveGain(AudioBus::Ui), 0.6f, 1e-5f),
          "bus ui command updates UI bus gain");
    check(!buses.executeCommand("bogus command") &&
              !buses.executeCommand("set interfacemusic maybe") &&
              !buses.executeCommand("bus unknown 0.5"),
          "AudioBusController rejects invalid console commands");

    // Ducking smoothly attenuates Ambient and Music while leaving SFX/UI unchanged.
    buses.reset();
    buses.setDuckLevel(0.2f);
    buses.setDuckRampTimes(0.1f, 0.2f);
    buses.setDuckActive(true);
    buses.updateDuck(0.05);
    check(near(buses.currentDuckGain(), 0.6f, 1e-4f) &&
              near(buses.effectiveGain(AudioBus::Ambient), 0.6f, 1e-4f) &&
              near(buses.effectiveGain(AudioBus::Music), 0.6f, 1e-4f) &&
              near(buses.effectiveGain(AudioBus::Sfx), 1.0f, 1e-5f) &&
              near(buses.effectiveGain(AudioBus::Ui), 1.0f, 1e-5f),
          "duck attack ramps Ambient and Music while sparing SFX and UI");
    buses.updateDuck(0.1);
    check(near(buses.currentDuckGain(), 0.2f, 1e-4f), "duck reaches floor level");
    buses.setDuckActive(false);
    buses.updateDuck(0.1);
    check(near(buses.currentDuckGain(), 0.6f, 1e-4f), "duck release ramps back up");
    buses.updateDuck(0.2);
    check(near(buses.currentDuckGain(), 1.0f, 1e-4f), "duck returns to unity");
    buses.setDuckActive(true);
    buses.updateDuck(std::numeric_limits<double>::quiet_NaN());
    buses.updateDuck(std::numeric_limits<double>::infinity());
    check(near(buses.currentDuckGain(), 1.0f, 1e-4f),
          "duck ignores NaN and Inf dtSec");
    buses.setDuckRampTimes(std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::infinity());
    buses.updateDuck(0.05);
    check(near(buses.currentDuckGain(), 0.2f, 1e-4f),
          "non-finite duck ramp times fall back to instant transition");

    // SoundRuntime integration: ducking + ambient bus scaling + diagnostics + reset.
    SoftwareAudioMixer mixer(44100);
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(makeConstClip("wind_loop", 22050, 256, 4000));
    runtime.populateDefaultCues();

    runtime.buses().setBusGain(AudioBus::Ambient, 0.5f);
    runtime.buses().setDuckLevel(0.4f);
    runtime.buses().setDuckRampTimes(0.0f, 0.0f);
    runtime.buses().setDuckActive(true);
    runtime.buses().executeCommand(kCmdSetInterfaceMusicOff);

    AmbientEmitter em{};
    em.id = "ridge_wind";
    em.cueOrStem = "wind_loop";
    em.params.positional = false;
    em.params.baseGain = 1.0f;
    em.params.loop = true;
    check(runtime.addEmitter(em), "SoundRuntime accepts ambient emitter for bus test");

    HudSnapshot snap{};
    auto results = runtime.update(snap, 0.016, {}, 0.0f, &mixer);
    check(results.size() == 1 && results[0].ok() &&
              near(results[0].gains.leftGain, 0.2f, 1e-3f) &&
              near(results[0].gains.rightGain, 0.2f, 1e-3f),
          "SoundRuntime scales ambient emitter by ambient bus * duck gain");
    const std::string status = runtime.formatSoundStatus();
    check(status.find("imus=0") != std::string::npos &&
              status.find("duck=0.4") != std::string::npos,
          "formatSoundStatus reports imus and duck");

    runtime.reset();
    check(runtime.buses().interfaceMusicEnabled() &&
              near(runtime.buses().effectiveGain(AudioBus::Ambient), 1.0f, 1e-5f) &&
              !runtime.buses().duckActive(),
          "SoundRuntime::reset restores AudioBusController defaults");
}

void testSoundRuntimeConsoleAndToggles() {
    using namespace pp::audio;
    using namespace pp::hud;
    SoftwareAudioMixer mixer(44100);
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(makeConstClip("wind_loop", 22050, 256, 4000));
    runtime.bank().addClip(makeConstClip("trex_roar", 22050, 128, 6000));
    runtime.populateDefaultCues();
    runtime.cues().bind("trex:vocal", {"trex_roar"});

    AmbientEmitter em{};
    em.id = "camp_wind";
    em.cueOrStem = "wind_loop";
    em.params.positional = true;
    em.params.position = {10.0f, 0.0f, 0.0f};
    em.params.minDistance = 2.0f;
    em.params.maxDistance = 50.0f;
    em.params.baseGain = 1.0f;
    em.params.loop = true;
    check(runtime.addEmitter(em), "add emitter for console toggle test");

    HudSnapshot snap{};
    std::string msg;

    // stopsound when nothing is playing.
    check(runtime.executeConsoleCommand(kCmdStopSound, &msg) && msg == kMsgStopNoSounds,
          "stopsound reports no sounds playing when idle");

    // 3D off forces centered non-positional playback.
    check(runtime.executeConsoleCommand("set sound3d 0", &msg) && msg == kMsgSound3DOff &&
              !runtime.sound3DEnabled(),
          "set sound3d 0 disables 3D sound buffers");
    auto res = runtime.update(snap, 0.016, {}, 0.0f, &mixer);
    check(res.size() == 1 && res[0].ok() &&
              near(res[0].gains.leftGain, res[0].gains.rightGain, 1e-4f),
          "3D disabled produces centered stereo gains for offset emitter");
    check(runtime.executeConsoleCommand("sound3d 1", &msg) && msg == kMsgSound3DOn &&
              runtime.sound3DEnabled(),
          "sound3d 1 re-enables 3D sound buffers");

    // ambisounds 0 stops emitters while keeping SFX playable.
    check(runtime.executeConsoleCommand("ambisounds 0", &msg) &&
              !runtime.ambientSoundsEnabled() && runtime.stats().activeEmitters == 0 &&
              mixer.activeVoiceCount() == 0,
          "ambisounds 0 stops active ambient emitters");
    auto sfx = runtime.playDinoCueAt("trex", DinoCueKind::Vocal, SpatialSoundParams{});
    check(sfx.ok() && mixer.activeVoiceCount() == 1,
          "SFX still plays when ambisounds is disabled");
    check(runtime.executeConsoleCommand("ambisounds 1", &msg) &&
              runtime.ambientSoundsEnabled(),
          "ambisounds 1 re-enables ambient emitters");

    // ambientanimals / ambient_animals only gates emitters marked isAmbientAnimal.
    {
        AmbientEmitter bird{};
        bird.id = "bird_loop";
        bird.cueOrStem = "trex_roar";
        bird.params.positional = false;
        bird.params.loop = true;
        bird.params.baseGain = 0.5f;
        bird.isAmbientAnimal = true;
        check(runtime.addEmitter(bird), "add ambient animal emitter");

        AmbientEmitter wind{};
        wind.id = "wind_loop";
        wind.cueOrStem = "trex_roar";
        wind.params.positional = false;
        wind.params.loop = true;
        wind.params.baseGain = 0.5f;
        wind.isAmbientAnimal = false;
        check(runtime.addEmitter(wind), "add non-animal ambient emitter");

        (void)runtime.update(snap, 0.05, {}, 0.0f, &mixer);
        check(runtime.findEmitter("bird_loop")->activeVoice != kInvalidVoice &&
                  runtime.findEmitter("wind_loop")->activeVoice != kInvalidVoice,
              "both animal and non-animal emitters play when ambientanimals is on");

        check(runtime.executeConsoleCommand("ambientanimals 0", &msg) &&
                  msg == kMsgAmbientAnimalsOff && !runtime.ambientAnimalsEnabled(),
              "ambientanimals 0 disables ambient animal emitters");
        check(runtime.findEmitter("bird_loop")->activeVoice == kInvalidVoice &&
                  runtime.findEmitter("wind_loop")->activeVoice != kInvalidVoice,
              "ambientanimals 0 stops only isAmbientAnimal emitters");
        check(runtime.formatSoundStatus().find("ambi_anim=0") != std::string::npos,
              "SOUND SHOW reports ambi_anim=0");
        check(runtime.formatSoundEmitters().find("anim=1") != std::string::npos,
              "SHOWEMITTER reports anim=1 for ambient animal emitter");

        (void)runtime.update(snap, 0.05, {}, 0.0f, &mixer);
        check(runtime.findEmitter("bird_loop")->activeVoice == kInvalidVoice &&
                  runtime.findEmitter("wind_loop")->activeVoice != kInvalidVoice,
              "ambientanimals 0 keeps animal emitters suppressed on update");

        check(runtime.executeConsoleCommand("set ambient_animals 1", &msg) &&
                  msg == kMsgAmbientAnimalsOn && runtime.ambientAnimalsEnabled(),
              "set ambient_animals 1 re-enables ambient animal emitters");
        (void)runtime.update(snap, 0.05, {}, 0.0f, &mixer);
        check(runtime.findEmitter("bird_loop")->activeVoice != kInvalidVoice,
              "ambient animal emitter resumes when ambient_animals is re-enabled");

        check(runtime.removeEmitter("bird_loop") && runtime.removeEmitter("wind_loop"),
              "remove ambient animal test emitters");
    }

    // MapSound / MapSoundLoop registration, audit, file loader & lifecycle commands
    // (VAs 0x005F6224, 0x005F64F0, 0x005F6500, 0x005FBCD0, 0x005FBEBC, 0x005FBEDC).
    {
        std::string errMsg;
        check(!runtime.registerMapSoundEmitter("", "env_wind", Vec3{0.0f, 0.0f, 0.0f}, true,
                                               2.0f, 120.0f, 0.0, 1.0f, false, &errMsg) &&
                  errMsg == std::string(kMsgErrorLoadingEmitterPrefix) + "<empty>",
              "registerMapSoundEmitter rejects empty id with engine error prefix");
        check(!runtime.registerMapSoundEmitter("bad_cue", "", Vec3{0.0f, 0.0f, 0.0f}, true,
                                               2.0f, 120.0f, 0.0, 1.0f, false, &errMsg) &&
                  errMsg == std::string(kMsgErrorLoadingEmitterPrefix) + "bad_cue",
              "registerMapSoundEmitter rejects empty cue with engine error prefix");

        std::string regMsg;
        const std::string cfg =
            "# comment line\n"
            "; semicolon comment\n"
            "MapSoundLoop \"River_Bend\" env_wind 10.0 0.0 5.0 95.0 4.0 0.8 0\n"
            "MapSound BirdCall01 env_wind 2.0 1.0 3.0 0.5 60.0 0.6 1\n"
            "MapSound invalid_too_short\n"
            "MapSoundLoop bad_coords env_wind x y z\n";
        std::vector<std::string> logs;
        std::vector<std::string> errs;
        const std::size_t regCount = runtime.loadMapSoundEmitters(cfg, &logs, &errs);
        check(regCount == 2 && logs.size() == 2 && errs.size() == 2,
              "loadMapSoundEmitters registers valid entries and collects errors");
        check(errs[0].rfind(kMsgErrorLoadingEmitterPrefix, 0) == 0 &&
                  errs[1].rfind(kMsgErrorLoadingEmitterPrefix, 0) == 0,
              "loadMapSoundEmitters prefixes errors with Error loading sound emitter");
        check(logs[0] == std::string(kMsgRegisterMapEmitterPrefix) + "River_Bend" &&
                  logs[1] == std::string(kMsgRegisterMapEmitterPrefix) + "BirdCall01",
              "loadMapSoundEmitters formats Registering map sound emitter <id>");
        const AmbientEmitter* river = runtime.findEmitter("River_Bend");
        const AmbientEmitter* bird = runtime.findEmitter("BirdCall01");
        check(river != nullptr && river->params.loop && !river->isAmbientAnimal &&
                  near(river->params.position.x, 10.0f) && near(river->params.maxDistance, 95.0f) &&
                  near(river->params.minDistance, 4.0f) && near(river->params.baseGain, 0.8f),
              "MapSoundLoop preserves case and parses loop/range/gain fields");
        check(bird != nullptr && !bird->params.loop && bird->isAmbientAnimal &&
                  near(static_cast<float>(bird->intervalSec), 0.5f) &&
                  near(bird->params.maxDistance, 60.0f) && near(bird->params.baseGain, 0.6f),
              "MapSound preserves case and parses interval/range/animal fields");

        check(runtime.executeConsoleCommand("mapsoundloop Falls_Loop env_wind 1 2 3 80", &regMsg) &&
                  regMsg == std::string(kMsgRegisterMapEmitterPrefix) + "Falls_Loop",
              "console mapsoundloop registers emitter and returns exact message");
        check(!runtime.executeConsoleCommand("mapsound only_id", &regMsg) &&
                  regMsg.rfind(kMsgErrorLoadingEmitterPrefix, 0) == 0,
              "console mapsound rejects malformed command with engine error prefix");
        check(runtime.findEmitter("Falls_Loop") != nullptr,
              "console mapsoundloop emitter appears in runtime");

        // Audit resolved vs unresolved emitters & test console lifecycle commands.
        {
            SoftwareAudioMixer auditMixer(44100);
            SoundRuntime auditRt(auditMixer);
            auditRt.bank().addClip(makeConstClip("wind_loop", 22050, 256, 4000));
            auditRt.populateDefaultCues();
            check(auditRt.executeConsoleCommand("mapsoundloop River_Bend wind_loop 10 0 5 95 4 0.8 0", &regMsg) &&
                      auditRt.executeConsoleCommand("mapsound BirdCall01 wind_loop 2 1 3 0.5 60 0.6 1", &regMsg) &&
                      auditRt.executeConsoleCommand("mapsoundloop Falls_Loop wind_loop 1 2 3 80", &regMsg) &&
                      auditRt.executeConsoleCommand("mapsound Ghost_Em missing_cue_xyz 0 0 0", &regMsg),
                  "register emitters for audit");
            check(auditRt.hasCueOrClip("wind_loop") && !auditRt.hasCueOrClip("missing_cue_xyz"),
                  "hasCueOrClip distinguishes loaded and missing cues");
            const EmitterAuditReport audit = auditRt.auditEmitters();
            check(audit.totalEmitters == 4 && audit.resolvedEmitters == 3 &&
                      audit.unresolvedIds.size() == 1 && audit.unresolvedIds[0] == "Ghost_Em" &&
                      audit.diagnostics.size() == 4,
                  "auditEmitters reports resolved and unresolved emitters accurately");
            check(audit.diagnostics[0].rfind(kMsgAmbientSoundRegisteredPrefix, 0) == 0 &&
                      audit.diagnostics[3] == std::string(kMsgErrorLoadingEmitterPrefix) + "Ghost_Em",
                  "auditEmitters emits authentic PrimalPrey.exe diagnostics");
            check(auditRt.executeConsoleCommand("mapsoundcheck", &regMsg) &&
                      regMsg.find("3/4 resolved") != std::string::npos &&
                      regMsg.find("Ghost_Em") != std::string::npos,
                  "console mapsoundcheck formats audit summary");
            check(auditRt.executeConsoleCommand("mapsoundactive Falls_Loop 0", &regMsg) &&
                      auditRt.findEmitter("Falls_Loop") != nullptr &&
                      !auditRt.findEmitter("Falls_Loop")->active,
                  "console mapsoundactive toggles emitter active state");
            check(auditRt.executeConsoleCommand("mapsoundremove Ghost_Em", &regMsg) &&
                      auditRt.findEmitter("Ghost_Em") == nullptr,
                  "console mapsoundremove deletes emitter by exact case id");
            check(!auditRt.executeConsoleCommand("mapsounddel No_Such_Em", &regMsg) &&
                      regMsg == std::string(kMsgErrorLoadingEmitterPrefix) + "No_Such_Em",
                  "console mapsounddel reports error for missing emitter");
            check(auditRt.executeConsoleCommand("mapsoundclear", &regMsg) &&
                      auditRt.emitters().empty(),
                  "console mapsoundclear empties all emitters");
        }

        check(runtime.removeEmitter("River_Bend") && runtime.removeEmitter("BirdCall01") &&
                  runtime.removeEmitter("Falls_Loop"),
              "remove MapSound test emitters");

        // File loader missing path check.
        std::vector<std::string> fileErrs;
        std::size_t fileCount = 99;
        check(!runtime.loadMapSoundEmittersFromFile(
                  std::filesystem::path("does_not_exist_pp_emitters.cfg"),
                  &fileCount, nullptr, &fileErrs) &&
                  fileCount == 0 && !fileErrs.empty() &&
                  fileErrs[0].rfind(kMsgErrorLoadingEmitterPrefix, 0) == 0,
              "loadMapSoundEmittersFromFile fails cleanly for missing file");
    }

    // stopsound stops active voices.
    check(runtime.executeConsoleCommand(kCmdStopSound, &msg) &&
              mixer.activeVoiceCount() == 0,
          "stopsound halts active voices");

    // sound 0 stops and suppresses all playback.
    check(runtime.executeConsoleCommand("sound 0", &msg) && msg == kMsgSoundOff &&
              !runtime.soundEnabled(),
          "sound 0 disables sound runtime");
    check(runtime.executeConsoleCommand(kCmdStopSound, &msg) && msg == kMsgStopDisabled,
          "stopsound reports disabled message when sound is off");
    check(!runtime.playDinoCueAt("trex", DinoCueKind::Vocal, SpatialSoundParams{}).ok() &&
              runtime.update(snap, 0.016, {}, 0.0f, &mixer).empty() &&
              mixer.activeVoiceCount() == 0,
          "sound disabled suppresses dino cues and emitter updates");

    // SHOW / SHOWEMITTER / delegated bus command / snd_3d* cvars.
    check(runtime.executeConsoleCommand("set snd_3denabled 0", &msg) &&
              msg == kMsgSound3DOff && !runtime.sound3DEnabled(),
          "set snd_3denabled 0 disables 3D sound buffers");
    check(runtime.executeConsoleCommand("snd_3denabled 1", &msg) &&
              msg == kMsgSound3DOn && runtime.sound3DEnabled(),
          "snd_3denabled 1 re-enables 3D sound buffers");
    check(runtime.executeConsoleCommand("snd_3dresolution 9", &msg) &&
              runtime.sound3DResolution() == 3,
          "snd_3dresolution clamps upper bound to 3");
    check(runtime.executeConsoleCommand("set snd_3dresolution -2", &msg) &&
              runtime.sound3DResolution() == 0,
          "snd_3dresolution clamps lower bound to 0");
    check(runtime.executeConsoleCommand("snd_3dsoftware 0", &msg) &&
              !runtime.sound3DSoftware(),
          "snd_3dsoftware 0 disables software flag");
    check(runtime.executeConsoleCommand("SOUND SHOW", &msg) &&
              msg.find("snd=0") != std::string::npos &&
              msg.find("3d=1") != std::string::npos &&
              msg.find("3dres=0") != std::string::npos &&
              msg.find("3dsw=0") != std::string::npos &&
              msg.find("ambi=1") != std::string::npos &&
              msg.find("wx=none") != std::string::npos &&
              msg.find("cb_loop=0") != std::string::npos &&
              msg.find("cb_gain=0.0") != std::string::npos,
          "SOUND SHOW reports snd, 3d, 3dres, 3dsw, ambi, wx, cb_loop, and cb_gain flags");
    check(runtime.executeConsoleCommand("SHOWEMITTER", &msg) &&
              msg.find("camp_wind") != std::string::npos,
          "SHOWEMITTER lists registered emitter");
    check(runtime.executeConsoleCommand(kCmdSetInterfaceMusicOff, &msg) &&
              !runtime.buses().interfaceMusicEnabled(),
          "SoundRuntime delegates interfacemusic command to AudioBusController");
    check(runtime.executeConsoleCommand("sound 1", &msg) && msg == kMsgSoundOn &&
              runtime.soundEnabled(),
          "sound 1 re-enables sound runtime");

    // Unmuting resets HudAudioDispatcher baseline so changes made while muted
    // do not emit phantom fire/pain/reload edge cues.
    {
        SoftwareAudioMixer muteMixer(44100);
        SoundRuntime muteRt(muteMixer);
        muteRt.bank().addClip(makeConstClip("ws-rifle-fire01", 22050, 32, 500));
        muteRt.bank().addClip(makeConstClip("player-pain01", 22050, 32, 500));
        muteRt.populateDefaultCues();

        pp::hud::HudSnapshot ms{};
        ms.vitals.health = 100.0f;
        ms.weapon.slotIndex = 0;
        ms.weapon.name = "Rifle";
        ms.weapon.ammoInMag = 10;
        (void)muteRt.update(ms, 0.016);

        check(muteRt.executeConsoleCommand("sound 0", &msg) && !muteRt.soundEnabled(),
              "sound 0 disables muteRt");
        ms.vitals.health = 60.0f;
        ms.weapon.ammoInMag = 9;
        check(muteRt.update(ms, 0.016).empty(),
              "muted update emits no events");

        check(muteRt.executeConsoleCommand("sound 1", &msg) && muteRt.soundEnabled(),
              "sound 1 re-enables muteRt");
        check(muteRt.update(ms, 0.016).empty(),
              "first unmuted update re-baselines without phantom fire/pain cues");
    }

    // SSound::Play / Stop-by-ID / queued sounds diagnostics (VAs 0x005FBE28..0x005FC0BC).
    {
        std::string diag;
        const CuePlayResult missingPlay = runtime.playCueById("no_such_cue", {}, &diag);
        check(!missingPlay.ok() &&
                  diag.find(kMsgGetActualPathNoWavPrefix) == 0 &&
                  diag.find("no_such_cue") != std::string::npos,
              "playCueById reports SDinoSound::_GetActualPath failure on missing stem");

        runtime.setSound3DEnabled(false);
        const CuePlayResult manual3D =
            runtime.playCueById("wind_loop",
                                SpatialSoundParams{Vec3{10.0f, 0.0f, 0.0f}, 1.0f, 50.0f, 1.0f, 0.5f, true, true},
                                &diag);
        check(manual3D.ok() &&
                  diag.find(kMsgSoundRegisteredPrefix) == 0 &&
                  diag.find(kMsgListener3DDisabled) != std::string::npos &&
                  runtime.stats().playedManualCues == 1,
              "playCueById logs registered handle and 3D-disabled diagnostic");

        const std::string queued = runtime.formatQueuedSounds();
        check(queued.find(kMsgPlayingQueuedHeaderPrefix) == 0 &&
                  queued.find("Qued sounds") != std::string::npos &&
                  queued.find(kMsgSoundsPlayedPrefix) != std::string::npos &&
                  queued.find(kMsgPlayingQueuedVolume) != std::string::npos &&
                  queued.find(kMsgPlayingQueuedDistance3D) == std::string::npos &&
                  queued.find("[loop]") != std::string::npos,
              "formatQueuedSounds emits Volume and omits 3D Distance when 3D sound is disabled");

        const auto snaps = mixer.activeVoiceSnapshots();
        check(snaps.size() == 1 &&
                  snaps[0].handle == manual3D.handle &&
                  snaps[0].stem == "wind_loop" &&
                  !snaps[0].positional &&
                  snaps[0].loop,
              "SoftwareAudioMixer::activeVoiceSnapshots reports active 2D-downgraded voice");

        check(runtime.bank().totalPcmBytes() > 0,
              "AudioBank::totalPcmBytes returns non-zero PCM payload size");

        runtime.cues().bind("missing_cue_probe", "nonexistent_stem");
        check(runtime.executeConsoleCommand("sound list", &diag) &&
                  diag.find("SoundBank clips=") == 0 &&
                  diag.find("missing_cues=1") != std::string::npos &&
                  diag.find(kMsgSoundNotLoadedKb) != std::string::npos &&
                  diag.find("nonexistent_stem") != std::string::npos,
              "sound list reports PCM KB and missing cue with PrimalPrey.exe not-loaded tag");
        check(runtime.executeConsoleCommand("soundbank", &diag) &&
                  diag.find("SoundBank clips=") == 0,
              "soundbank alias reports sound bank status");
        check(SoundRuntime::formatAmbientAnimalName(7) == "STAAmbientAnimal7",
              "formatAmbientAnimalName matches STAAmbientAnimal%d (VA 0x005FC234)");

        // sound / sound help / sound ? / sound init [driverName] (VAs 0x005F0770..0x005FBC0C).
        check(runtime.executeConsoleCommand("sound", &diag) &&
                  diag.find(kMsgSoundCmdHelp) == 0 &&
                  diag.find(kMsgSoundCmdShowHelp) != std::string::npos &&
                  diag.find(kMsgSoundCmdShowEmitterHelp) != std::string::npos,
              "sound command returns PrimalPrey.exe help text");
        check(runtime.executeConsoleCommand("sound help", &diag) &&
                  diag.find(kMsgSoundCmdHelp) == 0,
              "sound help returns PrimalPrey.exe help text");
        check(runtime.executeConsoleCommand("sound ?", &diag) &&
                  diag.find(kMsgSoundCmdHelp) == 0,
              "sound ? returns PrimalPrey.exe help text");
        check(runtime.executeConsoleCommand("sound init", &diag) &&
                  diag.find(kMsgDinoSoundInitDefaultDriver) == 0 &&
                  diag.find(kMsgSoundCreateInitialized) != std::string::npos &&
                  diag.find("SoftwareAudioMixer initialized") != std::string::npos &&
                  diag.find(kMsgDinoSoundInitSunstorm3D) != std::string::npos &&
                  diag.find(kMsgDinoSoundInitMaxHwBuffers) != std::string::npos &&
                  diag.find(kMsgDinoSoundInitFree3DHwBuffers) != std::string::npos &&
                  diag.find(kMsgDinoSoundInitMax3DHwStaticBuffers) != std::string::npos &&
                  diag.find(kMsgDinoSoundInitFree3DHwStaticBuffers) != std::string::npos,
              "sound init reports default driver and Sunstorm 3D diagnostics");
        check(runtime.executeConsoleCommand("sound init Primary Sound Driver", &diag) &&
                  diag.find(kMsgDinoSoundInitSelectedDriver) == 0 &&
                  diag.find("Primary Sound Driver initialized") != std::string::npos,
              "sound init <driver> reports selected driver name preserving case");
        {
            SoftwareAudioMixer onMixer(44100);
            SoundRuntime onRt(onMixer);
            check(onRt.executeConsoleCommand("sound listener", &diag) &&
                      diag.find(kMsgListener3DCreated) == 0 &&
                      diag.find("pos=(") != std::string::npos &&
                      diag.find("fwd=(") != std::string::npos,
                  "sound listener reports 3D-Listener Created and basis vectors");
        }
        {
            SoftwareAudioMixer offMixer(44100);
            SoundRuntime offRt(offMixer);
            offRt.setSoundEnabled(false);
            offRt.setSound3DEnabled(false);
            check(offRt.executeConsoleCommand("sound init", &diag) &&
                      diag == kMsgDinoSoundInitOff,
                  "sound init reports Sound is turned off when disabled");
            check(offRt.executeConsoleCommand("sound listener", &diag) &&
                      diag == kMsgListener3DDisabled,
                  "sound listener reports 3D Sound is disabled when sound3d off");
            check(offRt.executeConsoleCommand("sound drivers", &diag) &&
                      diag == kMsgSoundDriverNoDrivers,
                  "sound drivers reports No drivers when sound disabled");
            check(!offRt.executeConsoleCommand("sound driver SoftwareAudioMixer", &diag) &&
                      diag == kMsgSoundDriverNoDrivers,
                  "sound driver returns false and No drivers when sound disabled");
            offRt.bank().addClip(makeConstClip("test_cleanup_clip", 44100, 128, 1000));
            check(offRt.executeConsoleCommand("sound cleanup", &diag) &&
                      diag.find(kMsgSoundCleanup) == 0 &&
                      diag.find(std::string(kMsgSoundBufferCleanupReleasePrefix) + "test_cleanup_clip.") != std::string::npos &&
                      diag.find(std::string(kMsgSoundBufferCleanupTotalsPrefix) + "1, Memory = 256.") != std::string::npos,
                  "sound cleanup reports SDXSound::Cleanup and SDXSoundBuffer::Cleanup totals");
        }
        {
            SoftwareAudioMixer drvMixer(44100);
            SoundRuntime drvRt(drvMixer);
            check(drvRt.executeConsoleCommand("sound drivers", &diag) &&
                      diag.find(std::string(kMsgSoundDriversEnumeratedPrefix) + "1 found") == 0 &&
                      diag.find(kMsgSoundDriverFound) != std::string::npos,
                  "sound drivers enumerates SoftwareAudioMixer when enabled");
            check(drvRt.executeConsoleCommand("sound driver SoftwareAudioMixer", &diag) &&
                      diag.find("index=0") != std::string::npos,
                  "sound driver resolves SoftwareAudioMixer to index 0");
            check(!drvRt.executeConsoleCommand("sound driver missing.dll", &diag) &&
                      diag == std::string(kMsgSoundDriverModuleNotFoundPrefix) + "missing.dll not found",
                  "sound driver reports module not found for unknown module");
            check(drvRt.executeConsoleCommand("sound caps", &diag) &&
                      diag.find(kMsgSoundDoesDriverSupport3DHW) == 0 &&
                      diag.find(kMsgCapMaxHw3DAll) != std::string::npos &&
                      diag.find(kMsgCapMaxFreeBlockSoundCardMem) != std::string::npos,
                  "sound caps reports 3D HW and sound card memory capability lines");
            drvRt.bank().addClip(makeConstClip("dur_clip", 22050, 22050, 500));
            check(drvRt.executeConsoleCommand("sound duration dur_clip", &diag) &&
                      diag.find("dur_clip duration=1.000s") == 0 &&
                      diag.find("frames=22050") != std::string::npos &&
                      diag.find("rate=22050") != std::string::npos,
                  "sound duration computes authentic PCM clip duration");
            check(!drvRt.executeConsoleCommand("sound duration no_such_clip", &diag) &&
                      diag == kMsgSoundBufferDurationInvalid,
                  "sound duration reports Invalid Sound Buffer Object for missing clip");
            check(drvRt.executeConsoleCommand("sound format", &diag) &&
                      diag.find(kMsgSoundSetFormat) == 0 &&
                      diag.find("actual=44100Hz/2ch/16bit") != std::string::npos &&
                      diag.find(kMsgSoundPrimaryFormatMismatch) == std::string::npos,
                  "sound format reports matching active primary output format");
            check(!drvRt.executeConsoleCommand("sound format 22050 1 8", &diag) &&
                      diag.find(kMsgSoundSetFormat) == 0 &&
                      diag.find(kMsgSoundPrimaryFormatMismatch) != std::string::npos,
                  "sound format reports mismatch when requested format differs from mixer");
            check(drvRt.executeConsoleCommand("sound buffer dur_clip", &diag) &&
                      diag.find("SDXSoundBuffer stem=dur_clip") == 0 &&
                      diag.find("bytes=44100") != std::string::npos &&
                      diag.find("duration=1.000s") != std::string::npos,
                  "sound buffer reports SDXSoundBuffer metadata for loaded clip");
            check(!drvRt.executeConsoleCommand("sound buffer no_such_clip", &diag) &&
                      diag == kMsgSoundBufferDurationInvalid,
                  "sound buffer reports Invalid Sound Buffer Object for missing clip");
            check(drvRt.executeConsoleCommand("sound wave dur_clip", &diag) &&
                      diag.find("SWave stem=dur_clip") == 0 &&
                      diag.find("file=dur_clip.wav") != std::string::npos &&
                      diag.find("data_bytes=44100") != std::string::npos &&
                      diag.find("duration=1.000s") != std::string::npos,
                  "sound wave reports SWave format and data diagnostics for loaded clip");
            check(!drvRt.executeConsoleCommand("sound wave no_such_clip", &diag) &&
                      diag.find(kMsgWaveGetFormatInvalid) == 0 &&
                      diag.find(kMsgWaveGetDataLengthInvalid) != std::string::npos,
                  "sound wave reports invalid handle diagnostics for missing clip");
            check(drvRt.executeConsoleCommand("sound waveload dur_clip", &diag) &&
                      diag.find("SWave::Load ok file=dur_clip.wav") == 0 &&
                      diag.find("fmt_ok=1") != std::string::npos &&
                      diag.find("data_bytes=44100") != std::string::npos &&
                      diag.find("frames=22050") != std::string::npos,
                  "sound waveload reports SWave::Load ok for loaded clip");
            check(!drvRt.executeConsoleCommand("sound waveload no_such_clip", &diag) &&
                      diag == std::string(kMsgWaveOpenFailedPrefix) + "no_such_clip.wav)",
                  "sound waveload reports Unable to open file for missing clip");
            check(drvRt.executeConsoleCommand("sound waveconvert dur_clip", &diag) &&
                      diag.find("SWave::ConvertToPCM ok stem=dur_clip") == 0 &&
                      diag.find("out_fmt=PCM16") != std::string::npos &&
                      diag.find("rate=22050") != std::string::npos &&
                      diag.find("out_bytes=44100") != std::string::npos,
                  "sound waveconvert reports PCM16 output metadata for loaded clip");
            check(!drvRt.executeConsoleCommand("sound waveconvert no_such_clip", &diag) &&
                      diag.find(kMsgWaveConvertOpenStream) == 0 &&
                      diag.find("no_such_clip.wav") != std::string::npos,
                  "sound waveconvert reports MM stream open failure for missing clip");
            {
                AudioClip zeroRate;
                zeroRate.stem = "zero_rate";
                zeroRate.sampleRate = 0;
                zeroRate.channels = 1;
                zeroRate.pcm.assign(16, 0);
                drvRt.bank().addClip(std::move(zeroRate));
                AudioClip emptyPcm;
                emptyPcm.stem = "empty_pcm";
                emptyPcm.sampleRate = 22050;
                emptyPcm.channels = 1;
                drvRt.bank().addClip(std::move(emptyPcm));
                check(!drvRt.executeConsoleCommand("sound waveload zero_rate", &diag) &&
                          diag.find(kMsgWaveGetFormatLengthInvalid) == 0 &&
                          diag.find(kMsgWaveGetFormatLengthNoFmt) != std::string::npos,
                      "sound waveload reports invalid format length for zero-rate clip");
                check(!drvRt.executeConsoleCommand("sound waveload empty_pcm", &diag) &&
                          diag.find(kMsgWaveGetDataInvalid) == 0 &&
                          diag.find(kMsgWaveGetDataInconsistent) != std::string::npos,
                      "sound waveload reports invalid/inconsistent data for empty PCM clip");
                check(!drvRt.executeConsoleCommand("sound waveconvert zero_rate", &diag) &&
                          diag.find(kMsgWaveConvertAcmMetrics) == 0 &&
                          diag.find(kMsgWaveConvertSuggestedFormat) != std::string::npos,
                      "sound waveconvert reports ACM metrics/format error for zero-rate clip");
                check(!drvRt.executeConsoleCommand("sound waveconvert empty_pcm", &diag) &&
                          diag.find(kMsgWaveConvertStreamSize) == 0 &&
                          diag.find(kMsgWaveConvertFailed) != std::string::npos,
                      "sound waveconvert reports stream size/convert error for empty PCM clip");
                check(drvRt.executeConsoleCommand("sound wavechunks dur_clip", &diag) &&
                          diag.find("SWave chunks stem=dur_clip") == 0 &&
                          diag.find("RIFF=44136") != std::string::npos &&
                          diag.find("WAVE=4") != std::string::npos &&
                          diag.find("fmt=16") != std::string::npos &&
                          diag.find("data=44100") != std::string::npos,
                      "sound wavechunks reports RIFF/WAVE/fmt/data chunk sizes for loaded clip");
                check(!drvRt.executeConsoleCommand("sound wavechunks no_such_clip", &diag) &&
                          diag.find(kMsgWaveLoadFindResourceFailed) == 0 &&
                          diag.find(kMsgWaveGetFormatNoWave) != std::string::npos,
                      "sound wavechunks reports missing resource and WAVE chunk for missing clip");
                check(!drvRt.executeConsoleCommand("sound wavechunks zero_rate", &diag) &&
                          diag.find(kMsgWaveGetFormatLengthNoWave) == 0 &&
                          diag.find(kMsgWaveGetFormatReadError) != std::string::npos,
                      "sound wavechunks reports WAVE/fmt read error for zero-rate clip");
                check(!drvRt.executeConsoleCommand("sound wavechunks empty_pcm", &diag) &&
                          diag.find(kMsgWaveGetDataNoWave) == 0 &&
                          diag.find(kMsgWaveGetDataNoFmt) != std::string::npos,
                      "sound wavechunks reports missing WAVE/fmt chunk for empty PCM clip");
                check(!drvRt.executeConsoleCommand("sound 3dbuffer zero_rate", &diag) &&
                          diag == kMsgCreate3DBufferCanNotLoad,
                      "sound 3dbuffer reports Can't load 3D Buffer for zero-rate clip");
                check(!drvRt.executeConsoleCommand("sound 3dbuffer empty_pcm", &diag) &&
                          diag == kMsgCreate3DBufferCanNotLoad,
                      "sound 3dbuffer reports Can't load 3D Buffer for empty PCM clip");
            }
            check(drvRt.executeConsoleCommand("sound help", &diag) &&
                      diag.find("WAVELOAD <stem>") != std::string::npos &&
                      diag.find("WAVECONVERT <stem>") != std::string::npos &&
                      diag.find("WAVECHUNKS <stem>") != std::string::npos &&
                      diag.find("PROBE <stem> <dist> [panX]") != std::string::npos,
                  "sound help lists WAVELOAD, WAVECONVERT, WAVECHUNKS, and PROBE commands");
            check(drvRt.executeConsoleCommand("sound probe dur_clip 100", &diag) &&
                      diag.find("SpatialProbe stem=dur_clip") == 0 &&
                      diag.find("dist=100.000") != std::string::npos &&
                      diag.find("in3DRange=1") != std::string::npos &&
                      diag.find("inMaxDist=1") != std::string::npos &&
                      diag.find("caps=0x200b2") != std::string::npos,
                  "sound probe reports centered 3D gains inside 3D range");
            check(drvRt.executeConsoleCommand("sound probe dur_clip 500 1.0", &diag) &&
                      diag.find("pan=1.000") != std::string::npos &&
                      diag.find("in3DRange=0") != std::string::npos &&
                      diag.find("inMaxDist=1") != std::string::npos,
                  "sound probe reports right-panned gains beyond 400.0 range");
            check(drvRt.executeConsoleCommand("sound probe dur_clip 12000", &diag) &&
                      diag.find("atten=0.000") != std::string::npos &&
                      diag.find("mB=-10000") != std::string::npos &&
                      diag.find("inMaxDist=0") != std::string::npos,
                  "sound probe reports silence beyond 10000.0 max distance");
            check(drvRt.executeConsoleCommand("sound probe dur_clip 0", &diag) &&
                      diag.find("atten=1.000") != std::string::npos &&
                      diag.find("mB=0") != std::string::npos,
                  "sound probe reports full gain and 0 mB at distance 0");
            check(drvRt.executeConsoleCommand("sound probe dur_clip 3.4e38", &diag) &&
                      diag.find("atten=0.000") != std::string::npos &&
                      diag.find("mB=-10000") != std::string::npos &&
                      diag.find("inMaxDist=0") != std::string::npos,
                  "sound probe clamps extreme finite distance cleanly");
            check(!drvRt.executeConsoleCommand("sound probe no_such_clip 100", &diag) &&
                      diag == kMsgCreate3DBufferFailed,
                  "sound probe fails with Create3DBuffer error for missing clip");
            check(!drvRt.executeConsoleCommand("sound probe dur_clip -5", &diag) &&
                      diag.find("Invalid probe distance") != std::string::npos,
                  "sound probe rejects negative distance");
            check(!drvRt.executeConsoleCommand("sound probe dur_clip notanumber", &diag),
                  "sound probe rejects non-numeric distance");
            check(!drvRt.executeConsoleCommand("sound emitterpath missing_em", &diag) &&
                      diag == kMsgSoundEmitterInvalidParams,
                  "sound emitterpath reports Invalid Params for unknown emitter");
            drvRt.registerMapSoundEmitter("em_ok", "dur_clip", Vec3{1.0f, 0.0f, 2.0f}, false);
            drvRt.registerMapSoundEmitter("em_bad", "missing_wav", Vec3{0.0f, 0.0f, 0.0f}, false);
            check(drvRt.executeConsoleCommand("sound emitterpath em_ok", &diag) &&
                      diag == "em_ok -> dur_clip.wav",
                  "sound emitterpath resolves registered emitter to WAV filename");
            check(!drvRt.executeConsoleCommand("sound emitterpath em_bad", &diag) &&
                      diag.find(kMsgGetActualPathNoWavPrefix) == 0 &&
                      diag.find("missing_wav") != std::string::npos,
                  "sound emitterpath reports missing WAV for unresolved emitter");
            check(drvRt.executeConsoleCommand("sound 3dbuffer dur_clip", &diag) &&
                      diag.find("SDXSound3DBuffer stem=dur_clip") == 0 &&
                      diag.find("range=400.0") != std::string::npos &&
                      diag.find("max_dist=10000.0") != std::string::npos &&
                      diag.find("caps=0x200b2") != std::string::npos &&
                      diag.find(kMsgCreate3DBufferSwFallback) != std::string::npos,
                  "sound 3dbuffer reports SDXSound3DBuffer metadata and SW fallback");
            check(drvRt.executeConsoleCommand("sound buffer dur_clip", &diag) &&
                      diag.find("caps=0x200b2") != std::string::npos,
                  "sound buffer reports 3D DSBCAPS (0x200b2) when 3D sound enabled");
            check(!drvRt.executeConsoleCommand("sound 3dbuffer no_such_clip", &diag) &&
                      diag == kMsgCreate3DBufferFailed,
                  "sound 3dbuffer reports FAILED! Can't load 3D Buffer for missing clip");
            drvRt.setSound3DEnabled(false);
            check(drvRt.executeConsoleCommand("sound buffer dur_clip", &diag) &&
                      diag.find("caps=0x000e2") != std::string::npos,
                  "sound buffer reports 2D DSBCAPS (0x000e2) when 3D sound disabled");
            check(!drvRt.executeConsoleCommand("sound 3dbuffer dur_clip", &diag) &&
                      diag == kMsgCreate3DBufferNon3D,
                  "sound 3dbuffer reports non-3DSoundBuffer when 3D sound disabled");
            drvRt.setSound3DEnabled(true);
            check(drvRt.executeConsoleCommand("sound error", &diag) &&
                      diag == "DS_OK (0)",
                  "sound error reports DS_OK (0) by default");
            check(drvRt.executeConsoleCommand("sound error -1", &diag) &&
                      diag == std::string(kMsgSoundUndefinedError) + " (-1)",
                  "sound error reports Undefined DirectSound Error for non-zero code");
            check(drvRt.executeConsoleCommand("sound listener create", &diag) &&
                      diag.find(kMsgListener3DCreated) == 0,
                  "sound listener create reports 3D-Listener Created when enabled");
            drvRt.setSoundEnabled(false);
            check(!drvRt.executeConsoleCommand("sound format 44100 2 16", &diag) &&
                      diag.find(kMsgSoundCreateFailed) == 0 &&
                      diag.find(kMsgSoundCreateExSetFormatFailed) != std::string::npos,
                  "sound format reports Create/SetFormat failure when sound disabled");
            check(!drvRt.executeConsoleCommand("sound buffer dur_clip", &diag) &&
                      diag == kMsgSoundBufferLoadNoObject,
                  "sound buffer reports missing sound object when sound disabled");
            check(!drvRt.executeConsoleCommand("sound 3dbuffer dur_clip", &diag) &&
                      diag == kMsgSoundBufferLoadNoObject,
                  "sound 3dbuffer reports missing sound object when sound disabled");
            check(!drvRt.executeConsoleCommand("sound listener create", &diag) &&
                      diag == kMsgListener3DInvalidParams,
                  "sound listener create reports Invalid Parameters when sound disabled");
        }

        check(runtime.executeConsoleCommand("sound queued", &diag) &&
                  diag.find(kMsgPlayingQueuedHeaderPrefix) == 0,
              "sound queued console command returns queued sounds header");
        check(runtime.executeConsoleCommand("sound stats", &diag) &&
                  diag.find(kMsgSoundsPlayedPrefix) == 0 &&
                  diag.find("manual=1") != std::string::npos,
              "sound stats console command reports total/manual played sounds");

        check(runtime.executeConsoleCommand("stopsound " + std::to_string(manual3D.handle), &diag) &&
                  diag == (std::string(kMsgStoppingSoundPrefix) + std::to_string(manual3D.handle)) &&
                  !mixer.isPlaying(manual3D.handle),
              "stopsound <id> stops matching voice and emits Stopping sound <id>");

        check(!runtime.stopSoundById(manual3D.handle, &diag) &&
                  diag == (std::string(kMsgStopNotFoundPrefix) + std::to_string(manual3D.handle)),
              "stopSoundById reports Couldn't find buffer for inactive handle");

        runtime.setSound3DEnabled(true);
        check(runtime.executeConsoleCommand("playsound wind_loop 5 0 0 0.6 1", &diag) &&
                  diag.find(kMsgSoundRegisteredPrefix) == 0 &&
                  runtime.stats().playedManualCues == 2,
              "playsound console command starts positional looping stem");
        const std::string queued3D = runtime.formatQueuedSounds();
        check(queued3D.find(kMsgPlayingQueuedVolume) != std::string::npos &&
                  queued3D.find(kMsgPlayingQueuedDistance3D) != std::string::npos &&
                  queued3D.find("5.00") != std::string::npos,
              "formatQueuedSounds emits (3D) Distance for active positional voice");
        check(runtime.executeConsoleCommand("sound play wind_loop 0.4", &diag) &&
                  diag.find(kMsgSoundRegisteredPrefix) == 0 &&
                  runtime.stats().playedManualCues == 3,
              "sound play console command starts non-positional stem with gain");
        check(!runtime.executeConsoleCommand("sound stop 99999", &diag) &&
                  diag == (std::string(kMsgStopNotFoundPrefix) + "99999"),
              "sound stop <id> rejects unknown buffer handle");

        runtime.setSoundEnabled(false);
        check(!runtime.playCueById("wind_loop", {}, &diag).ok() &&
                  diag == kMsgPlayDisabled,
              "playCueById reports SSound::Play disabled when sound is off");
        check(!runtime.stopSoundById(1, &diag) &&
                  diag == kMsgStopDisabled,
              "stopSoundById reports SSound::Stop disabled when sound is off");
        runtime.setSoundEnabled(true);
        runtime.stopAllSounds(&diag);
    }

    runtime.reset();
    check(runtime.soundEnabled() && runtime.sound3DEnabled() &&
              runtime.sound3DResolution() == 1 && runtime.sound3DSoftware() &&
              runtime.ambientSoundsEnabled(),
          "SoundRuntime::reset restores sound/3D/3dres/3dsw/ambient flags");
}

void testHudRuntime() {
    using namespace pp::audio;
    using namespace pp::hud;

    HudRuntime hud;
    check(hud.config().clHud && hud.config().clAmmoString && hud.config().clShowWind,
          "HudRuntime starts with HUD cvars enabled");
    check(!hud.callBox().targets().empty(), "HudRuntime populates default callbox targets");

    HudSnapshot snap{};
    snap.weapon.name = "Rifle";
    snap.weapon.ammoInMag = 4;
    snap.weapon.ammoReserve = 16;
    snap.showHudTime = true;
    snap.missionTimeSeconds = 75.0f;

    // Console cvar routing including cl_huddepth (VA 0x005EED4C).
    std::string msg;
    check(hud.executeConsoleCommand("set cl_huddepth 2.5", &msg) &&
              near(hud.hudDepth(), 2.5f) && msg == "cl_huddepth=2.50",
          "HudRuntime handles set cl_huddepth");
    check(hud.executeConsoleCommand("set tsu_key 1", &msg) && hud.showTsuKeyLegend(),
          "HudRuntime handles set tsu_key 1");
    check(hud.executeConsoleCommand("set cl_ammostring 0", &msg) && !hud.config().clAmmoString,
          "HudRuntime handles set cl_ammostring 0");
    check(hud.executeConsoleCommand("set cl_showwind 0", &msg) && !hud.config().clShowWind,
          "HudRuntime handles set cl_showwind 0");
    // cl_lgunimage (VA 0x005EEE24) toggles hud_ammo_icon without hiding ammo digits.
    check(hud.config().clLgunImage, "HudRuntime defaults cl_lgunimage to true");
    check(hud.executeConsoleCommand("set cl_lgunimage 0", &msg) &&
              !hud.config().clLgunImage && msg == "cl_lgunimage=0",
          "HudRuntime handles set cl_lgunimage 0");
    check(hud.formatStatus().find("lgun=0") != std::string::npos,
          "HudRuntime::formatStatus reports lgun=0");
    {
        const HudLayout noIconLayout = computeHudLayout(hud.config(), snap);
        bool sawAmmoIcon = false;
        bool sawAmmoDigit = false;
        for (const auto& s : noIconLayout.sprites) {
            if (s.id == "hud_ammo_icon") sawAmmoIcon = true;
            if (s.id.rfind("hud_ammo_digit", 0) == 0) sawAmmoDigit = true;
        }
        check(!sawAmmoIcon && sawAmmoDigit,
              "cl_lgunimage=0 hides hud_ammo_icon while keeping ammo digits");
    }
    check(!hud.executeConsoleCommand("cl_lgunimage maybe", &msg) &&
              !hud.config().clLgunImage,
          "HudRuntime rejects invalid cl_lgunimage argument");
    check(hud.executeConsoleCommand("cl_lgunimage 1", &msg) &&
              hud.config().clLgunImage && msg == "cl_lgunimage=1",
          "HudRuntime handles bare cl_lgunimage 1");
    {
        const HudLayout withIconLayout = computeHudLayout(hud.config(), snap);
        bool sawAmmoIcon = false;
        for (const auto& s : withIconLayout.sprites) {
            if (s.id == "hud_ammo_icon") sawAmmoIcon = true;
        }
        check(sawAmmoIcon, "cl_lgunimage=1 shows hud_ammo_icon");
    }
    check(hud.executeConsoleCommand("setbinoc 1", &msg) &&
              hud.optics().isBinocActive() &&
              hud.screens().isVisible(ScreenLayoutSlot::BinocInfoHiRes),
          "HudRuntime routes setbinoc and syncs hi-res binoc screen slot");

    // Scope loading & cl_scopeindex routing (loadscope VAs 0x005F3E34..0x005F46AC).
    hud.optics().unloadScope();
    check(!hud.executeConsoleCommand("usescope 1", &msg) &&
              !hud.optics().isScopeActive(),
          "HudRuntime rejects usescope 1 before loadscope");
    check(hud.executeConsoleCommand("loadscope", &msg) &&
              hud.optics().hasScopeLoaded(),
          "HudRuntime routes loadscope to OpticsState");
    check(hud.executeConsoleCommand("set cl_scopeindex 2", &msg) &&
              hud.optics().scopeIndex() == 2 && msg == "cl_scopeindex=2",
          "HudRuntime routes set cl_scopeindex");
    check(hud.executeConsoleCommand("usescope 1", &msg) &&
              hud.optics().isScopeActive() &&
              msg == "optics=Scope",
          "HudRuntime enables scope after loadscope");
    check(hud.formatStatus().find("optics=Scope") != std::string::npos,
          "HudRuntime::formatStatus reports optics=Scope");
    // Restore binoculars for the zoomed-FOV/modal assertions below.
    check(hud.executeConsoleCommand("setbinoc 1", &msg),
          "HudRuntime restores binoculars for downstream checks");

    // cl_fov (VA 0x005EEE5C) and usenightvision (VA 0x005EF5EC).
    check(hud.executeConsoleCommand("set cl_fov 80", &msg) &&
              near(hud.optics().baseFovDeg(), 80.0f) && msg == "cl_fov=80.00",
          "HudRuntime routes set cl_fov to OpticsState");
    check(hud.executeConsoleCommand("cl_fov 65", &msg) &&
              near(hud.optics().baseFovDeg(), 65.0f) && msg == "cl_fov=65.00",
          "HudRuntime routes bare cl_fov to OpticsState");
    check(!hud.executeConsoleCommand("cl_fov bad", &msg),
          "HudRuntime rejects non-numeric cl_fov");
    check(hud.executeConsoleCommand("usenightvision 1", &msg) &&
              hud.optics().isNightVisionActive() && msg == "optics=NightVisionBinocs",
          "HudRuntime routes usenightvision 1 to OpticsState");
    check(hud.executeConsoleCommand("usenightvision", &msg) &&
              !hud.optics().isNightVisionActive(),
          "HudRuntime toggles usenightvision off when invoked without args");
    // usethermal (VA 0x005EF5FC) & unusescope (VA 0x005FAF88).
    check(hud.executeConsoleCommand("usethermal 1", &msg) &&
              hud.optics().isThermalActive() && msg == "optics=ThermalOptics",
          "HudRuntime routes usethermal 1 to OpticsState");
    check(hud.executeConsoleCommand("usethermal", &msg) &&
              !hud.optics().isThermalActive(),
          "HudRuntime toggles usethermal off when invoked without args");
    check(hud.executeConsoleCommand("setscope 1", &msg) &&
              hud.optics().isScopeActive(),
          "HudRuntime activates scope before unusescope test");
    check(hud.executeConsoleCommand("unusescope", &msg) &&
              !hud.optics().isScopeActive() && msg == "optics=None",
          "HudRuntime routes unusescope to OpticsState");
    // Re-enable binoculars for downstream zoomed-FOV assertion.
    check(hud.executeConsoleCommand("setbinoc 1", &msg),
          "HudRuntime restores binoculars after usenightvision test");

    // usecallbox (VA 0x005EF5C8) toggle + explicit 0/1.
    check(hud.executeConsoleCommand("usecallbox 1", &msg) &&
              hud.callBox().isEquipped() && msg == "callbox=stand",
          "HudRuntime routes usecallbox 1");
    check(hud.executeConsoleCommand("usecallbox 0", &msg) &&
              !hud.callBox().isEquipped() && msg == "callbox=inactive",
          "HudRuntime routes usecallbox 0");
    check(hud.executeConsoleCommand("usecallbox", &msg) &&
              hud.callBox().isEquipped(),
          "HudRuntime toggles usecallbox on");
    check(!hud.executeConsoleCommand("usecallbox bogus", &msg),
          "HudRuntime rejects invalid usecallbox argument");

    // CallBox equip/use + SoundRuntime audio event bridge.
    check(hud.executeConsoleCommand("callbox on", &msg) && hud.callBox().isEquipped(),
          "HudRuntime routes callbox on");
    check(hud.executeConsoleCommand("callbox use", &msg) && hud.callBox().isCalling(),
          "HudRuntime routes callbox use");

    HudRuntimeInputs inputs{};
    inputs.showGameInfoDialog = true;
    inputs.dialogSlot = ScreenLayoutSlot::MissionDialog;
    inputs.dialogContent.title = "Hunt";
    inputs.dialogContent.bodyLines = {"Track target"};
    inputs.dialogElapsedSeconds = 12.0f;

    const HudFrameOutput frame = hud.update(snap, 0.25, inputs);
    check(near(frame.hudDepth, 2.5f), "HudFrameOutput carries cl_huddepth");
    check(frame.activeFovDeg < hud.optics().baseFovDeg(),
          "HudFrameOutput reflects zoomed optics FOV");
    check(frame.hasDialogPanel && hud.screens().hasModalDialog(),
          "HudRuntime builds modal gameinfo panel");
    check(hud.screens().isVisible(ScreenLayoutSlot::HudCallbox) &&
              hud.screens().isVisible(ScreenLayoutSlot::HudTime),
          "HudRuntime syncs hudcallbox and hudtime screen slots");
    check(!frame.callBoxAudioEvents.empty(),
          "HudRuntime drains CallBoxAudioEvents");
    check(!frame.mergedSprites.empty() && !frame.mergedTexts.empty(),
          "HudRuntime merges sprites and texts");

    // Verify deterministic non-decreasing layer sort.
    bool sorted = true;
    for (std::size_t i = 1; i < frame.mergedSprites.size(); ++i) {
        if (frame.mergedSprites[i].layer < frame.mergedSprites[i - 1].layer) {
            sorted = false;
            break;
        }
    }
    check(sorted, "HudRuntime mergedSprites are sorted back-to-front by layer");

    // End-to-end handoff into SoundRuntime::dispatchCallBoxEvents.
    SoftwareAudioMixer mixer(44100);
    SoundRuntime sound(mixer);
    sound.bank().addClip(makeConstClip(kCallBoxLoopSoundStem, 22050, 256, 1000));
    sound.bank().addClip(makeConstClip(kCallBoxSwitchSoundStem, 22050, 128, 1000));
    sound.bank().addClip(makeConstClip("As-TRex-roar", 22050, 256, 1000));
    sound.populateDefaultCues();
    const auto played = sound.dispatchCallBoxEvents(frame.callBoxAudioEvents);
    check(!played.empty() && sound.stats().dispatchedCallBoxEvents > 0,
          "SoundRuntime dispatches events drained from HudRuntime");

    // Status formatting & layout command routing.
    const std::string status = hud.formatStatus();
    check(status.find("depth=2.50") != std::string::npos &&
              status.find("callbox=call") != std::string::npos,
          "HudRuntime::formatStatus reports depth and callbox phase");
    check(hud.executeConsoleCommand("layout h gameinfo", &msg) &&
              !hud.screens().isVisible(ScreenLayoutSlot::MissionDialog),
          "HudRuntime routes layout h command to HudScreenState");

    // Player death cancels active optics, unequips callbox, clears pending
    // equipment uses, and drains LoopStop.
    check(hud.executeConsoleCommand("usestasismine", &msg) && msg == "equip=stasismine",
          "HudRuntime handles usestasismine");
    check(hud.executeConsoleCommand("usebait", &msg) && msg == "equip=bait",
          "HudRuntime handles usebait");
    check(!hud.executeConsoleCommand("usestasismine extra", &msg),
          "HudRuntime rejects usestasismine with extra argument");
    HudSnapshot aliveEquipSnap{};
    aliveEquipSnap.vitals.health = 100.0f;
    const HudFrameOutput equipFrame = hud.update(aliveEquipSnap, 0.05);
    check(equipFrame.equipmentUseEvents.size() == 2 &&
              equipFrame.equipmentUseEvents[0] == EquipmentUseKind::StasisMine &&
              equipFrame.equipmentUseEvents[1] == EquipmentUseKind::Bait &&
              hud.stats().drainedEquipmentEvents == 2,
          "HudRuntime drains queued usestasismine and usebait events when alive");

    check(hud.executeConsoleCommand("usestasismine", &msg),
          "HudRuntime queues usestasismine before death");
    HudSnapshot deadSnap{};
    deadSnap.vitals.health = 0.0f;
    deadSnap.callboxActive = true;
    const HudFrameOutput deadFrame = hud.update(deadSnap, 0.05);
    check(deadFrame.equipmentUseEvents.empty(),
          "HudRuntime::update drops queued equipment events on player death");
    check(hud.optics().mode() == OpticsMode::None && !hud.callBox().isEquipped(),
          "HudRuntime::update clears optics and unequips callbox on player death");
    check(!hud.screens().isVisible(ScreenLayoutSlot::HudCallbox) &&
              deadFrame.opticsLayout.sprites.empty(),
          "HudRuntime::update hides HudCallbox and optics overlay on player death");
    bool sawStop = false;
    for (const auto& ev : deadFrame.callBoxAudioEvents) {
        if (ev.kind == CallBoxAudioEventKind::LoopStop) {
            sawStop = true;
        }
    }
    check(sawStop, "HudRuntime::update emits CallBox LoopStop on player death");

    hud.reset();
    check(near(hud.hudDepth(), 0.0f) && !hud.showTsuKeyLegend() &&
              hud.config().clHud && hud.optics().mode() == OpticsMode::None &&
              !hud.callBox().isEquipped(),
          "HudRuntime::reset restores default HUD state");
}

void testAudioHudSession() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);

    // Inject minimal synthetic clips for callbox, footsteps, and stasis mine.
    session.sound().bank().addClip(makeConstClip(kCallBoxLoopSoundStem, 22050, 256, 1000));
    session.sound().bank().addClip(makeConstClip(kCallBoxSwitchSoundStem, 22050, 128, 1000));
    session.sound().bank().addClip(makeConstClip("As-TRex-roar", 22050, 256, 1000));
    session.sound().bank().addClip(makeConstClip("footstep_dirt_01", 22050, 128, 1000));
    session.sound().bank().addClip(makeConstClip("ws-stasis-mine", 22050, 128, 1000));
    session.sound().populateDefaultCues();
    bindWeaponSoundCues(session.sound().cues(), session.sound().bank());

    std::string msg;
    // Route console commands to both SoundRuntime and HudRuntime.
    check(session.executeConsoleCommand("sound off", &msg) && !session.sound().soundEnabled(),
          "AudioHudSession routes sound off to SoundRuntime");
    check(session.executeConsoleCommand("sound on", &msg) && session.sound().soundEnabled(),
          "AudioHudSession routes sound on to SoundRuntime");
    check(session.executeConsoleCommand("cl_huddepth 1.5", &msg) &&
              near(session.hud().hudDepth(), 1.5f),
          "AudioHudSession routes cl_huddepth to HudRuntime");
    check(session.executeConsoleCommand("cl_lgunimage 0", &msg) &&
              !session.hud().config().clLgunImage,
          "AudioHudSession routes cl_lgunimage 0 to HudRuntime");
    check(session.executeConsoleCommand("setbinoc 1", &msg) &&
              session.hud().optics().mode() == OpticsMode::Binoculars,
          "AudioHudSession routes setbinoc to HudRuntime");
    session.hud().optics().unloadScope();
    check(!session.executeConsoleCommand("usescope 1", &msg),
          "AudioHudSession rejects usescope 1 before loadscope");
    check(session.executeConsoleCommand("loadscope", &msg) &&
              session.hud().optics().hasScopeLoaded(),
          "AudioHudSession routes loadscope to HudRuntime");
    check(session.executeConsoleCommand("usescope 1", &msg) &&
              session.hud().optics().mode() == OpticsMode::Scope,
          "AudioHudSession routes usescope 1 after loadscope");
    check(session.executeConsoleCommand("unusescope", &msg) &&
              session.hud().optics().mode() == OpticsMode::None,
          "AudioHudSession routes unusescope to HudRuntime");
    check(session.executeConsoleCommand("cl_fov 75", &msg) &&
              near(session.hud().optics().baseFovDeg(), 75.0f),
          "AudioHudSession routes cl_fov to HudRuntime");
    check(session.executeConsoleCommand("usenightvision 1", &msg) &&
              session.hud().optics().isNightVisionActive(),
          "AudioHudSession routes usenightvision 1 to HudRuntime");
    check(session.executeConsoleCommand("usethermal 1", &msg) &&
              session.hud().optics().isThermalActive(),
          "AudioHudSession routes usethermal 1 to HudRuntime");
    check(session.executeConsoleCommand("usecallbox 1", &msg) &&
              session.hud().callBox().isEquipped(),
          "AudioHudSession routes usecallbox 1 to HudRuntime");
    check(session.executeConsoleCommand("callbox on", &msg) &&
              session.hud().callBox().isEquipped(),
          "AudioHudSession routes callbox on to HudRuntime");
    check(session.executeConsoleCommand("callbox use", &msg),
          "AudioHudSession routes callbox use to HudRuntime");
    check(session.executeConsoleCommand("usestasismine", &msg) && msg == "equip=stasismine",
          "AudioHudSession routes usestasismine to HudRuntime");
    check(session.executeConsoleCommand("usebait", &msg) && msg == "equip=bait",
          "AudioHudSession routes usebait to HudRuntime");
    check(session.executeConsoleCommand("set ambientanimals 0", &msg) &&
              msg == kMsgAmbientAnimalsOff && !session.sound().ambientAnimalsEnabled(),
          "AudioHudSession routes ambientanimals to SoundRuntime");
    check(session.executeConsoleCommand("mapsoundloop Camp_Fire env_wind 0 0 0 50", &msg) &&
              msg == std::string(kMsgRegisterMapEmitterPrefix) + "Camp_Fire" &&
              session.sound().findEmitter("Camp_Fire") != nullptr,
          "AudioHudSession routes mapsoundloop to SoundRuntime");
    check(session.executeConsoleCommand("mapsoundcheck", &msg) &&
              msg.find("Emitter audit:") != std::string::npos,
          "AudioHudSession routes mapsoundcheck to SoundRuntime");
    check(session.executeConsoleCommand("mapsoundremove Camp_Fire", &msg) &&
              session.sound().findEmitter("Camp_Fire") == nullptr,
          "AudioHudSession routes mapsoundremove to SoundRuntime");
    check(!session.executeConsoleCommand("not_a_real_audio_hud_cmd", &msg),
          "AudioHudSession returns false for unknown console command");
    check(session.stats().consoleCommands == 20,
          "AudioHudSession counts handled console commands");

    // Step advances HUD, syncs listener, dispatches audio triggers, and forwards callbox events.
    HudSnapshot snap{};
    snap.viewerX = 5.0f;
    snap.viewerZ = 15.0f;
    snap.viewerYawDeg = 90.0f;
    snap.weapon.name = "Rifle";
    snap.weapon.ammoInMag = 5;
    snap.weapon.ammoReserve = 20;
    HudAudioTriggers triggers{};
    triggers.footstep = true;

    const auto res = session.step(snap, 0.05, {}, triggers, 1.6f, &mixer);
    check(session.stats().stepCalls == 1, "AudioHudSession records step call");
    check(near(session.sound().listener().position.x, 5.0f) &&
              near(session.sound().listener().position.y, 1.6f) &&
              near(session.sound().listener().position.z, 15.0f),
          "AudioHudSession syncs listener position with eye height");
    check(!res.hudFrame.mergedSprites.empty(), "AudioHudSession produces HUD sprites");
    check(!res.soundEvents.empty(), "AudioHudSession dispatches footstep sound event");
    check(session.stats().forwardedEquipmentEvents == 1,
          "AudioHudSession forwards usestasismine sound cue to SoundRuntime");
    check(!res.callBoxSoundEvents.empty() && session.stats().forwardedCallBoxEvents > 0,
          "AudioHudSession forwards drained CallBox events to SoundRuntime");

    // Status formatting includes session, HUD, and sound summaries.
    const std::string status = session.formatStatus();
    check(status.find("AudioHudSession:") != std::string::npos &&
              status.find("depth=1.50") != std::string::npos &&
              status.find("forwardedCallBox=") != std::string::npos &&
              status.find("forwardedEquip=1") != std::string::npos,
          "AudioHudSession::formatStatus combines session, HUD, and sound status");

    // Player death stops active CallBox loop and refuses to restart it from queued events.
    check(session.sound().activeCallBoxLoop() != kInvalidVoice,
          "AudioHudSession has active CallBox loop before player death");
    check(session.executeConsoleCommand("callbox use", &msg),
          "AudioHudSession queues second callbox use before death");
    HudSnapshot deadSnap = snap;
    deadSnap.vitals.health = 0.0f;
    const auto deadRes = session.step(deadSnap, 0.05, {}, {}, 1.6f, &mixer);
    check(session.sound().activeCallBoxLoop() == kInvalidVoice &&
              !session.hud().callBox().isEquipped() &&
              session.hud().optics().mode() == OpticsMode::None,
          "AudioHudSession::step tears down CallBox loop and optics on player death");
    bool sawNonStopPlay = false;
    for (const auto& r : deadRes.callBoxSoundEvents) {
        if (r.ok()) {
            sawNonStopPlay = true;
        }
    }
    check(!sawNonStopPlay,
          "AudioHudSession::step does not start CallBox audio on player death");

    // Reset restores clean baseline.
    session.reset();
    check(session.stats().stepCalls == 0 && session.stats().forwardedCallBoxEvents == 0 &&
              session.stats().consoleCommands == 0 && near(session.hud().hudDepth(), 0.0f) &&
              session.hud().optics().mode() == OpticsMode::None &&
              !session.hud().callBox().isEquipped(),
          "AudioHudSession::reset clears session, HUD, and sound state");
}

void testLiveTargetAndEmitterLifecycle() {
    using namespace pp::audio;
    using namespace pp::hud;

    struct RecordingBackend final : IAudioBackend {
        std::uint32_t outputSampleRate() const noexcept override { return 44100; }
        VoiceHandle play(const AudioClip&, const SpatialSoundParams&) override { return kInvalidVoice; }
        void stop(VoiceHandle) override {}
        void stopAll() override {}
        bool isPlaying(VoiceHandle) const noexcept override { return false; }
        std::size_t activeVoiceCount() const noexcept override { return 0; }
        void setListener(const ListenerState&) noexcept override {}
        void setMasterGain(float g) noexcept override { gain = g; }
        float masterGain() const noexcept override { return gain; }
        bool updateVoiceParams(VoiceHandle h, const SpatialSoundParams& p) noexcept override {
            ++updateCalls;
            lastHandle = h;
            lastBaseGain = p.baseGain;
            return true;
        }
        float gain = 1.0f;
        std::size_t updateCalls = 0;
        VoiceHandle lastHandle = kInvalidVoice;
        float lastBaseGain = -1.0f;
    };

    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    session.sound().bank().addClip(makeConstClip("rain", 22050, 256, 1200));
    session.sound().bank().addClip(makeConstClip("wind_loop", 22050, 256, 800));
    session.sound().populateDefaultCues();

    WeatherAudioConfig wcfg;
    WeatherElementAudio rain;
    rain.name = "WeatherElementRain";
    rain.loopSoundRef = "Ambient:rain";
    rain.loopSoundStem = "rain";
    rain.loopMinVolumeMb = -2000;
    rain.minElements = 0;
    rain.maxElements = 100;
    wcfg.elements.push_back(rain);
    session.sound().weather().setConfig(wcfg);

    AmbientEmitter em;
    em.id = "wind_1";
    em.cueOrStem = "wind_loop";
    em.params.position = {0.0f, 0.0f, 5.0f};
    em.params.minDistance = 1.0f;
    em.params.maxDistance = 50.0f;
    em.params.baseGain = 0.8f;
    em.params.loop = true;
    check(session.sound().addEmitter(em), "addEmitter registers looping emitter");
    check(session.sound().setWeather("WeatherElementRain", 50.0f),
          "setWeather starts rain loop");
    const VoiceHandle wxVoice = session.sound().weather().loopVoice();
    check(wxVoice != kInvalidVoice, "weather loop voice active");

    HudSnapshot snap{};
    snap.viewerX = 0.0f;
    snap.viewerZ = 0.0f;
    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1, "activeEmitters == 1 while looping");

    // Passing a custom IAudioBackend* liveTarget routes updateVoiceParams through it.
    RecordingBackend spy;
    session.step(snap, 0.016, {}, {}, 0.0f, &spy);
    check(spy.updateCalls >= 2, "AudioHudSession::step routes emitter + weather updates to IAudioBackend*");

    const std::size_t beforeWeather = spy.updateCalls;
    session.sound().updateWeatherIntensity(80.0f, &spy);
    check(spy.updateCalls == beforeWeather + 1 && spy.lastHandle == wxVoice,
          "updateWeatherIntensity routes live update to IAudioBackend*");

    // External stop on backend should be pruned by updateWeatherIntensity().
    mixer.stop(wxVoice);
    session.sound().updateWeatherIntensity(40.0f, &spy);
    check(session.sound().weather().loopVoice() == kInvalidVoice,
          "updateWeatherIntensity prunes stale weather loop handle");

    // activeEmitters drops to 0 immediately on ambisounds 0 / stopsound / sound 0.
    session.sound().setAmbientSoundsEnabled(false);
    check(session.sound().stats().activeEmitters == 0,
          "setAmbientSoundsEnabled(false) clears activeEmitters immediately");

    session.sound().setAmbientSoundsEnabled(true);
    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1,
          "activeEmitters restored when ambisounds re-enabled");
    session.sound().stopAllSounds();
    check(session.sound().stats().activeEmitters == 0,
          "stopAllSounds clears activeEmitters immediately");

    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1,
          "activeEmitters restored after stopAllSounds");
    check(session.sound().setEmitterActive("wind_1", false),
          "setEmitterActive(false) succeeds");
    check(session.sound().stats().activeEmitters == 0 &&
              session.sound().stats().activeVoices == 0,
          "setEmitterActive(false) immediately syncs activeEmitters/activeVoices");

    check(session.sound().setEmitterActive("wind_1", true),
          "setEmitterActive(true) succeeds");
    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1,
          "activeEmitters restored after re-activating emitter");
    check(session.sound().addEmitter(em),
          "addEmitter replaces active emitter");
    check(session.sound().stats().activeEmitters == 0 &&
              session.sound().stats().activeVoices == 0,
          "addEmitter replacement immediately syncs activeEmitters/activeVoices");

    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1,
          "activeEmitters restored after replacement");
    check(session.sound().removeEmitter("wind_1"),
          "removeEmitter removes active emitter");
    check(session.sound().stats().activeEmitters == 0 &&
              session.sound().stats().activeVoices == 0,
          "removeEmitter immediately syncs activeEmitters/activeVoices");

    const std::string status = session.sound().formatSoundStatus();
    check(status.find("dino_ev=") != std::string::npos &&
              status.find("proj_ev=") != std::string::npos,
          "formatSoundStatus reports dino_ev and proj_ev counters");

    check(session.sound().addEmitter(em), "re-add emitter before sound disable");
    session.step(snap, 0.016);
    check(session.sound().stats().activeEmitters == 1,
          "activeEmitters active before setSoundEnabled(false)");
    session.sound().setSoundEnabled(false);
    check(session.sound().stats().activeEmitters == 0,
          "setSoundEnabled(false) clears activeEmitters immediately");
}

void testWeaponLoopController() {
    using namespace pp::audio;

    // Disassembly-grounded weapon loop cue mapping:
    // SDWRail::vtable[1]/[17]/[18] (0x00463D3B / 0x00464086 / 0x004640C8)
    // SDWShrink::vtable[17]/[18]   (0x00465EE3 / 0x00465F25)
    check(weaponIdleLoopCueForName("Railgun") == kWeaponCueRailgunLoop,
          "Railgun maps to weapon:railgun:loop");
    check(weaponIdleLoopCueForName("SDWRail") == kWeaponCueRailgunLoop,
          "SDWRail maps to weapon:railgun:loop");
    check(weaponIdleLoopCueForName("Shrink Ray") == kWeaponCueShrinkrayLoop,
          "Shrink Ray maps to weapon:shrinkray:loop");
    check(weaponIdleLoopCueForName("SDWShrink") == kWeaponCueShrinkrayLoop,
          "SDWShrink maps to weapon:shrinkray:loop");
    check(weaponIdleLoopCueForName("ElectronRod") == kWeaponCueElectronRodLoop,
          "ElectronRod maps to weapon:electronrod:loop");
    check(weaponIdleLoopCueForName("Rifle").empty() &&
              weaponIdleLoopCueForName("").empty(),
          "non-looping weapon and empty name map to empty cue");

    AudioBank bank;
    bank.addClip(makeConstClip("ws-railgun-loop", 22050, 256, 1000));
    bank.addClip(makeConstClip("ws-shrinkray-hum-loop", 22050, 256, 1000));
    bank.addClip(makeConstClip("ws-electron-rod-humloop", 22050, 256, 1000));

    AudioCueTable cues;
    check(bindWeaponSoundCues(cues, bank) == 3,
          "bindWeaponSoundCues binds all 3 looping weapon stems");

    SoftwareAudioMixer mixer(44100);
    ListenerState listener{};
    WeaponLoopController ctrl;

    check(!ctrl.isActive() && ctrl.activeVoice() == kInvalidVoice,
          "WeaponLoopController starts inactive");

    check(ctrl.update(mixer, bank, cues, "Railgun", listener, 1.0f),
          "equipping Railgun starts looping hum voice");
    const VoiceHandle railHandle = ctrl.activeVoice();
    check(ctrl.isActive() && ctrl.activeCueId() == kWeaponCueRailgunLoop &&
              mixer.isPlaying(railHandle) && mixer.activeVoiceCount() == 1,
          "Railgun loop voice is active and playing");
    check(std::fabs(ctrl.effectiveGain() - kWeaponLoopBaseGain) < 1e-4f,
          "Railgun loop effectiveGain matches kWeaponLoopBaseGain");

    check(!ctrl.update(mixer, bank, cues, "Railgun", listener, 0.5f),
          "re-updating with same looping weapon does not restart voice");
    check(ctrl.activeVoice() == railHandle &&
              std::fabs(ctrl.effectiveGain() - kWeaponLoopBaseGain * 0.5f) < 1e-4f,
          "same-weapon update keeps handle and live-scales gain");

    check(ctrl.update(mixer, bank, cues, "SDWShrink", listener, 0.8f),
          "switching to SDWShrink starts shrinkray loop");
    const VoiceHandle shrinkHandle = ctrl.activeVoice();
    check(!mixer.isPlaying(railHandle) && mixer.isPlaying(shrinkHandle) &&
              mixer.activeVoiceCount() == 1 &&
              ctrl.activeCueId() == kWeaponCueShrinkrayLoop,
          "switching weapons stops previous Railgun loop and starts ShrinkRay loop");

    check(ctrl.updateGain(mixer, listener, 0.25f) &&
              std::fabs(ctrl.effectiveGain() - kWeaponLoopBaseGain * 0.25f) < 1e-4f,
          "updateGain live-scales active weapon loop");

    // Simulate external stop (stale handle) and ensure update prunes and restarts.
    mixer.stop(shrinkHandle);
    check(!ctrl.updateGain(mixer, listener, 1.0f) && !ctrl.isActive(),
          "updateGain prunes stale weapon loop handle");
    check(ctrl.update(mixer, bank, cues, "ElectronRod", listener, 1.0f) &&
              ctrl.activeCueId() == kWeaponCueElectronRodLoop &&
              mixer.activeVoiceCount() == 1,
          "ElectronRod companion loop starts after stale handle prune");

    // Switching to non-looping weapon stops active loop.
    check(!ctrl.update(mixer, bank, cues, "Rifle", listener, 1.0f) &&
              !ctrl.isActive() && mixer.activeVoiceCount() == 0,
          "switching to Rifle stops active weapon loop");

    // Idempotent stop on inactive controller.
    ctrl.stop(mixer);
    check(!ctrl.isActive() && ctrl.activeCueId().empty(),
          "stop() on inactive WeaponLoopController is safe and idempotent");
}

void testSoundRuntimeWeaponLoop() {
    using namespace pp::audio;

    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    auto& rt = session.sound();

    rt.bank().addClip(makeConstClip("ws-railgun-loop", 22050, 256, 1000));
    rt.bank().addClip(makeConstClip("ws-shrinkray-hum-loop", 22050, 256, 1000));
    rt.bank().addClip(makeConstClip("ws-electron-rod-humloop", 22050, 256, 1000));
    rt.populateDefaultCues();

    pp::hud::HudSnapshot snap{};
    snap.weapon.name = "Railgun";
    snap.areaLimitations.valid = true;
    snap.areaLimitations.soundPct = 100.0f;

    session.step(snap, 0.016);
    const VoiceHandle railHandle = rt.activeWeaponLoop();
    check(railHandle != kInvalidVoice &&
              rt.activeWeaponLoopCue() == kWeaponCueRailgunLoop &&
              mixer.isPlaying(railHandle) &&
              std::fabs(rt.weaponLoopGain() - kWeaponLoopBaseGain) < 1e-4f,
          "AudioHudSession::step starts Railgun idle loop via SoundRuntime");

    const std::string statusOn = rt.formatSoundStatus();
    check(statusOn.find("wp_loop=1") != std::string::npos &&
              statusOn.find("wp_gain=") != std::string::npos,
          "formatSoundStatus reports wp_loop=1 and wp_gain");

    // Live-scale via AreaLimitations soundPct and Sfx bus gain through liveTarget.
    struct LiveSpy final : IAudioBackend {
        int updateCalls = 0;
        VoiceHandle lastHandle = kInvalidVoice;
        float lastGain = -1.0f;
        std::uint32_t outputSampleRate() const noexcept override { return 44100; }
        VoiceHandle play(const AudioClip&, const SpatialSoundParams&) override { return kInvalidVoice; }
        void stop(VoiceHandle) override {}
        void stopAll() override {}
        bool isPlaying(VoiceHandle) const noexcept override { return false; }
        std::size_t activeVoiceCount() const noexcept override { return 0; }
        void setListener(const ListenerState&) noexcept override {}
        void setMasterGain(float) noexcept override {}
        float masterGain() const noexcept override { return 1.0f; }
        bool updateVoiceParams(VoiceHandle h, const SpatialSoundParams& p) noexcept override {
            ++updateCalls;
            lastHandle = h;
            lastGain = p.baseGain;
            return true;
        }
    } spy;

    snap.areaLimitations.soundPct = 50.0f;
    rt.buses().setBusGain(AudioBus::Sfx, 0.5f);
    session.step(snap, 0.016, {}, {}, 0.0f, &spy);
    const float expectedScaled = kWeaponLoopBaseGain * 0.5f * 0.5f;
    check(rt.activeWeaponLoop() == railHandle &&
              std::fabs(rt.weaponLoopGain() - expectedScaled) < 1e-4f &&
              spy.updateCalls == 1 &&
              spy.lastHandle == railHandle &&
              std::fabs(spy.lastGain - expectedScaled) < 1e-4f,
          "SoundRuntime live-scales weapon loop via AreaLimitations and Sfx bus on liveTarget");

    // Switch weapon to Shrink Ray -> old loop stopped, new loop started.
    snap.weapon.name = "SDWShrink";
    session.step(snap, 0.016);
    const VoiceHandle shrinkHandle = rt.activeWeaponLoop();
    check(shrinkHandle != kInvalidVoice &&
              shrinkHandle != railHandle &&
              !mixer.isPlaying(railHandle) &&
              mixer.isPlaying(shrinkHandle) &&
              rt.activeWeaponLoopCue() == kWeaponCueShrinkrayLoop,
          "switching weapon to SDWShrink transitions active weapon loop");

    // Switch to non-looping weapon -> loop stopped cleanly.
    snap.weapon.name = "Rifle";
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() == kInvalidVoice &&
              !mixer.isPlaying(shrinkHandle) &&
              rt.weaponLoopGain() == 0.0f &&
              rt.formatSoundStatus().find("wp_loop=0") != std::string::npos,
          "switching to Rifle stops weapon loop and updates formatSoundStatus");

    // Re-equip ElectronRod and verify stopAllSounds() stops it and reports count.
    snap.weapon.name = "ElectronRod";
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() != kInvalidVoice,
          "ElectronRod starts weapon loop before stopAllSounds");
    std::string stopMsg;
    const std::size_t stopped = rt.stopAllSounds(&stopMsg);
    check(stopped == 1 && rt.activeWeaponLoop() == kInvalidVoice &&
              mixer.activeVoiceCount() == 0,
          "stopAllSounds stops active weapon loop voice");

    // Re-equip and verify setSoundEnabled(false) stops it immediately.
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() != kInvalidVoice,
          "weapon loop restarts after stopAllSounds while weapon stays equipped");
    rt.setSoundEnabled(false);
    check(rt.activeWeaponLoop() == kInvalidVoice && mixer.activeVoiceCount() == 0,
          "setSoundEnabled(false) stops active weapon loop immediately");

    // Re-enable, step, and verify reset() stops it cleanly.
    rt.setSoundEnabled(true);
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() != kInvalidVoice,
          "weapon loop starts again after re-enabling sound");
    rt.reset();
    check(rt.activeWeaponLoop() == kInvalidVoice && mixer.activeVoiceCount() == 0 &&
              rt.weaponLoopGain() == 0.0f,
          "SoundRuntime::reset stops active weapon loop and clears gain");

    // Player death (health <= 0) stops an active weapon idle loop and callbox standby loop.
    rt.bank().addClip(makeConstClip(pp::hud::kCallBoxLoopSoundStem, 22050, 32, 4000));
    rt.populateDefaultCues();
    snap.vitals.health = 100.0f;
    snap.weapon.name = "Railgun";
    session.step(snap, 0.016);
    pp::hud::CallBoxAudioEvent cbStart{};
    cbStart.kind = pp::hud::CallBoxAudioEventKind::LoopStart;
    cbStart.stem = pp::hud::kCallBoxLoopSoundStem;
    cbStart.loop = true;
    rt.dispatchCallBoxEvents({cbStart});
    check(rt.activeWeaponLoop() != kInvalidVoice,
          "Railgun loop starts while player is alive");
    check(rt.activeCallBoxLoop() != kInvalidVoice && rt.callBoxLoopGain() > 0.0f,
          "CallBox loop starts while player is alive");
    snap.vitals.health = 0.0f;
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() == kInvalidVoice && rt.weaponLoopGain() == 0.0f,
          "player death stops active weapon idle loop");
    check(rt.activeCallBoxLoop() == kInvalidVoice && rt.callBoxLoopGain() == 0.0f,
          "player death stops active callbox standby loop");
}

void testHudRuntimeDiagnostics() {
    using pp::audio::AudioHudSession;
    using pp::audio::NullAudioBackend;
    using pp::hud::HudSpriteMeta;
    using pp::hud::ScreenLayoutSlot;

    NullAudioBackend backend;
    AudioHudSession session(backend);
    auto& hud = session.hud();
    hud.config().viewportWidth = 1024.0f;
    hud.config().viewportHeight = 768.0f;

    HudSpriteMeta meta{};
    meta.stem = "hud_icon_0";
    meta.filename = "0235-hud_icon_0.stx";
    meta.width = 64;
    meta.height = 64;
    meta.regionCount = 1;
    meta.hasAlphaMask = true;
    hud.catalog().addEntry(meta);

    std::string msg;
    check(session.executeConsoleCommand("hud help", &msg),
          "hud help routed through AudioHudSession");
    check(msg.find("ANCHORS") != std::string::npos &&
              msg.find("FONTS") != std::string::npos &&
              msg.find("SCREENS") != std::string::npos &&
              msg.find("OPTICS") != std::string::npos &&
              msg.find("CALLBOX") != std::string::npos &&
              msg.find("CROSSHAIR") != std::string::npos &&
              msg.find("EQUIPMENT") != std::string::npos &&
              msg.find("SPRITE <stem>") != std::string::npos &&
              msg.find("SPRITES [prefix]") != std::string::npos,
          "hud help lists all diagnostic subcommands");

    msg.clear();
    check(session.executeConsoleCommand("hud", &msg), "bare hud returns status");
    check(msg.find("hud=1") != std::string::npos, "bare hud includes hud=1");

    msg.clear();
    check(session.executeConsoleCommand("hud status", &msg), "hud status succeeds");
    check(msg.find("optics=None") != std::string::npos, "hud status includes optics=None");

    msg.clear();
    check(session.executeConsoleCommand("hud anchors", &msg), "hud anchors succeeds");
    check(msg.find("1024.0x768.0") != std::string::npos &&
              msg.find("binocRes=hires") != std::string::npos &&
              msg.find("0x005F1030") != std::string::npos &&
              msg.find("0x005F18E4") != std::string::npos &&
              msg.find("0x005F5418") != std::string::npos &&
              msg.find("0x005F16B8") != std::string::npos,
          "hud anchors reports hires viewport and screens.scr VAs");

    hud.config().viewportWidth = 640.0f;
    hud.config().viewportHeight = 480.0f;
    msg.clear();
    check(session.executeConsoleCommand("hud anchors", &msg), "hud anchors lowres succeeds");
    check(msg.find("binocRes=lowres") != std::string::npos &&
              msg.find("0x005F16E4") != std::string::npos,
          "hud anchors reports lowres binocinfo VA");

    msg.clear();
    check(session.executeConsoleCommand("hud fonts", &msg), "hud fonts succeeds");
    check(msg.find("f_16") != std::string::npos &&
              msg.find("0x005F8B4C") != std::string::npos &&
              msg.find("f_11") != std::string::npos &&
              msg.find("0x005F94AC") != std::string::npos &&
              msg.find("catalogSprites=1") != std::string::npos,
          "hud fonts reports f_16/f_11 VAs and catalog count");

    hud.screens().show(ScreenLayoutSlot::MissionDialog, /*modal=*/true);
    msg.clear();
    check(session.executeConsoleCommand("hud screens", &msg), "hud screens succeeds");
    check(msg.find("modal=1") != std::string::npos &&
              msg.find("gameinfo=screens.scr:missiondialog") != std::string::npos &&
              msg.find("hudweapon=hidden") != std::string::npos,
          "hud screens reports modal flag and layer targets");

    hud.optics().setBinoc(true, false);
    hud.optics().setTargetTelemetry(true, "Raptor", 42.5f, 135.0f);
    msg.clear();
    check(session.executeConsoleCommand("hud optics", &msg), "hud optics succeeds");
    check(msg.find("mode=Binoculars") != std::string::npos &&
              msg.find("scopeFovInt=") != std::string::npos &&
              msg.find("showWeapon=0") != std::string::npos &&
              msg.find("target=Raptor") != std::string::npos,
          "hud optics reports mode, scopeFovInt, showWeapon, and target telemetry");

    msg.clear();
    check(session.executeConsoleCommand("hud sprite 0235-hud_icon_0.stx", &msg),
          "hud sprite normalizes corpus filename prefix");
    check(msg.find("sprite=hud_icon_0") != std::string::npos &&
              msg.find("size=64x64") != std::string::npos &&
              msg.find("regions=1") != std::string::npos &&
              msg.find("alpha=1") != std::string::npos,
          "hud sprite reports STX metadata");

    msg.clear();
    check(session.executeConsoleCommand("hud sprite missing_stem", &msg),
          "hud sprite handles missing stem cleanly");
    check(msg.find("sprite not found: missing_stem") != std::string::npos,
          "hud sprite reports missing stem");

    // Callbox diagnostics
    hud.callBox().equip(&hud.screens());
    msg.clear();
    check(session.executeConsoleCommand("hud callbox", &msg), "hud callbox succeeds");
    check(msg.find("phase=stand") != std::string::npos &&
              msg.find("equipped=1") != std::string::npos &&
              msg.find("0x005F1730") != std::string::npos &&
              msg.find("selected=") != std::string::npos,
          "hud callbox reports phase, VA, and selected target");

    // Crosshair diagnostics (optics still binoc active -> showWeapon=0)
    msg.clear();
    check(session.executeConsoleCommand("hud crosshair", &msg), "hud crosshair succeeds");
    check(msg.find("modelScale=16.0") != std::string::npos &&
              msg.find("showWeapon=0") != std::string::npos &&
              msg.find("raycastMs=250") != std::string::npos &&
              msg.find("raycastRange=1024.0") != std::string::npos &&
              msg.find("segments=10") != std::string::npos &&
              msg.find("0x005C1B30") != std::string::npos,
          "hud crosshair reports SDECrosshair constants and showWeapon");

    // Equipment diagnostics
    check(!session.executeConsoleCommand("set cl_fov nan", &msg),
          "set cl_fov rejects NaN token");
    check(!session.executeConsoleCommand("set cl_fov 1e40", &msg),
          "set cl_fov rejects overflowing float token");
    check(session.executeConsoleCommand("usestasismine", &msg), "usestasismine queues event");
    check(session.executeConsoleCommand("usebait", &msg), "usebait queues event");
    msg.clear();
    check(session.executeConsoleCommand("hud equipment", &msg), "hud equipment succeeds");
    check(msg.find("pending=2") != std::string::npos &&
              msg.find("queue=stasismine,bait") != std::string::npos,
          "hud equipment reports pending equipment queue");

    // Sprites list diagnostics with and without prefix filter
    HudSpriteMeta meta2{};
    meta2.stem = "tsu_blip_dino";
    meta2.filename = "0100-tsu_blip_dino.stx";
    meta2.width = 32;
    meta2.height = 32;
    meta2.regionCount = 1;
    meta2.hasAlphaMask = true;
    hud.catalog().addEntry(meta2);

    msg.clear();
    check(session.executeConsoleCommand("hud sprites", &msg), "hud sprites succeeds");
    check(msg.find("matched=2") != std::string::npos &&
              msg.find("hud_icon_0") != std::string::npos &&
              msg.find("tsu_blip_dino") != std::string::npos,
          "hud sprites lists all catalog entries");

    msg.clear();
    check(session.executeConsoleCommand("hud sprites tsu_", &msg),
          "hud sprites prefix filter succeeds");
    check(msg.find("matched=1") != std::string::npos &&
              msg.find("total=2") != std::string::npos &&
              msg.find("tsu_blip_dino") != std::string::npos &&
              msg.find("hud_icon_0") == std::string::npos,
          "hud sprites filters by prefix");

    // Radar diagnostics
    msg.clear();
    check(session.executeConsoleCommand("hud radar", &msg), "hud radar succeeds");
    check(msg.find("cl_hud=1") != std::string::npos &&
              msg.find("showRadarDisc=1") != std::string::npos &&
              msg.find("range=120.0") != std::string::npos &&
              msg.find("sprites=0/6") != std::string::npos &&
              msg.find("missing=tsu") != std::string::npos,
          "hud radar reports config and missing TSU stems");

    // HUD stats diagnostics
    msg.clear();
    check(session.executeConsoleCommand("hud stats", &msg), "hud stats succeeds");
    check(msg.find("updates=") != std::string::npos &&
              msg.find("drainedCallBox=") != std::string::npos &&
              msg.find("drainedEquip=") != std::string::npos &&
              msg.find("commands=") != std::string::npos,
          "hud stats reports runtime counters");

    // HUD help lists RADAR and STATS
    msg.clear();
    check(session.executeConsoleCommand("hud help", &msg), "hud help succeeds");
    msg.clear();
    check(session.executeConsoleCommand("hud cvars", &msg), "hud cvars succeeds");
    check(msg.find("cl_hud=") != std::string::npos &&
              msg.find("0x005EECFC") != std::string::npos &&
              msg.find("cl_ammostring=") != std::string::npos &&
              msg.find("cl_huddepth=") != std::string::npos &&
              msg.find("cl_showwind=") != std::string::npos &&
              msg.find("cl_lgunimage=") != std::string::npos &&
              msg.find("cl_fov=") != std::string::npos &&
              msg.find("cl_scopeindex=") != std::string::npos &&
              msg.find("tsu_key=") != std::string::npos,
          "hud cvars reports all HUD cvars with VAs");

    msg.clear();
    check(session.executeConsoleCommand("hud audit", &msg), "hud audit succeeds");
    check(msg.find("hudAudit:") != std::string::npos &&
              msg.find("coreStems=") != std::string::npos &&
              msg.find("f16Glyphs=") != std::string::npos &&
              msg.find("f11Glyphs=") != std::string::npos,
          "hud audit reports STX and font readiness");

    check(msg.find("RADAR") == std::string::npos, "hud audit is distinct from help");

    msg.clear();
    check(session.executeConsoleCommand("hud help", &msg), "hud help succeeds after cvars/audit");
    check(msg.find("RADAR") != std::string::npos &&
              msg.find("STATS") != std::string::npos &&
              msg.find("CVARS") != std::string::npos &&
              msg.find("AUDIT") != std::string::npos,
          "hud help lists RADAR, STATS, CVARS, and AUDIT");

    // Unified session diagnostic commands
    msg.clear();
    check(session.executeConsoleCommand("session help", &msg), "session help succeeds");
    check(msg.find("STATUS") != std::string::npos &&
              msg.find("STATS") != std::string::npos &&
              msg.find("AUDIT") != std::string::npos &&
              msg.find("RESET") != std::string::npos,
          "session help lists commands");

    msg.clear();
    check(session.executeConsoleCommand("session ?", &msg), "session ? alias succeeds");
    check(msg.find("Session commands:") != std::string::npos,
          "session ? prints help");

    msg.clear();
    check(session.executeConsoleCommand("session stats", &msg), "session stats succeeds");
    check(msg.find("steps=") != std::string::npos &&
              msg.find("hudUpdates=") != std::string::npos &&
              msg.find("hudCommands=") != std::string::npos,
          "session stats reports combined counters");

    msg.clear();
    check(session.executeConsoleCommand("session audit", &msg), "session audit succeeds");
    check(msg.find("hudAudit:") != std::string::npos &&
              msg.find("audioAudit:") != std::string::npos &&
              msg.find("clips=") != std::string::npos &&
              msg.find("emitters=") != std::string::npos,
          "session audit reports combined HUD and audio readiness");

    msg.clear();
    check(session.executeConsoleCommand("session status", &msg), "session status succeeds");
    check(msg.find("AudioHudSession:") != std::string::npos &&
              msg.find("hud=") != std::string::npos,
          "session status reports combined state");

    check(!session.executeConsoleCommand("session unknown", &msg),
          "session rejects unknown subcommand");
    check(!session.executeConsoleCommand("session stats extra", &msg),
          "session rejects extra arguments");
    check(!session.executeConsoleCommand("session audit extra", &msg),
          "session audit rejects extra arguments");

    msg.clear();
    check(session.executeConsoleCommand("session reset", &msg), "session reset succeeds");
    check(msg.find("reset") != std::string::npos &&
              session.stats().consoleCommands == 0 &&
              session.stats().stepCalls == 0,
          "session reset clears counters");

    check(!session.executeConsoleCommand("hud unknown", &msg),
          "hud rejects unknown subcommand");
    check(!session.executeConsoleCommand("hud cvars extra", &msg),
          "hud cvars rejects extra arguments");
    check(!session.executeConsoleCommand("hud audit extra", &msg),
          "hud audit rejects extra arguments");
    check(!session.executeConsoleCommand("hud sprite", &msg),
          "hud sprite rejects missing stem argument");
    check(!session.executeConsoleCommand("hud sprites a b", &msg),
          "hud sprites rejects extra arguments");
}

static void testVoicePauseAndPlaybackRate() {
    using namespace pp::audio;

    // NullAudioBackend rejects pause/rate queries safely.
    NullAudioBackend nullBackend;
    check(!nullBackend.setVoicePaused(1, true), "NullAudioBackend::setVoicePaused returns false");
    check(!nullBackend.isVoicePaused(1), "NullAudioBackend::isVoicePaused returns false");
    check(!nullBackend.setVoicePlaybackRate(1, 2.0f),
          "NullAudioBackend::setVoicePlaybackRate returns false");

    // 44.1 kHz constant DC-like clip so paused vs active output is unambiguous.
    AudioClip clip{};
    clip.stem = "rate-test";
    clip.basename = "rate-test.wav";
    clip.formatTag = 1;
    clip.channels = 1;
    clip.sampleRate = 44100;
    clip.decodedFrames = 200;
    clip.category = AudioCueCategory::UiClick;
    clip.pcm.assign(200, 16384);

    SoftwareAudioMixer mixer(44100);
    SpatialSoundParams params{};
    params.positional = false;
    params.baseGain = 1.0f;
    params.loop = true;
    params.playbackRate = 2.0f;

    const VoiceHandle h = mixer.play(clip, params);
    check(h != kInvalidVoice, "SoftwareAudioMixer::play with playbackRate=2.0 succeeds");
    check(!mixer.isVoicePaused(h), "new voice starts unpaused");

    // Mix 10 frames at 2.0x rate -> cursor advances 20.0 frames.
    std::vector<float> buf;
    mixer.mixFloat(10, buf);
    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1, "one active voice snapshot before pause");
    check(near(snaps[0].playbackRate, 2.0f, 1e-4f), "VoiceSnapshot reports playbackRate=2.0");
    check(!snaps[0].paused, "VoiceSnapshot reports paused=false");
    check(near(static_cast<float>(snaps[0].frameCursor), 20.0f, 1e-3f),
          "2.0x playbackRate advances cursor 20 frames in 10 output frames");

    // Extreme playback rates clamp to [kMinPlaybackRate, kMaxPlaybackRate].
    check(mixer.setVoicePlaybackRate(h, 99.0f), "setVoicePlaybackRate accepts high value");
    snaps = mixer.activeVoiceSnapshots();
    check(near(snaps[0].playbackRate, kMaxPlaybackRate, 1e-4f),
          "high playbackRate clamps to kMaxPlaybackRate");
    check(mixer.setVoicePlaybackRate(h, 0.01f), "setVoicePlaybackRate accepts low value");
    snaps = mixer.activeVoiceSnapshots();
    check(near(snaps[0].playbackRate, kMinPlaybackRate, 1e-4f),
          "low playbackRate clamps to kMinPlaybackRate");

    // Pause freezes cursor and outputs silence without freeing voice.
    check(mixer.setVoicePaused(h, true), "setVoicePaused(true) succeeds");
    check(mixer.isVoicePaused(h), "isVoicePaused returns true after pausing");
    const double cursorBeforePause = mixer.activeVoiceSnapshots()[0].frameCursor;
    mixer.mixFloat(16, buf);
    float peak = 0.0f;
    for (float s : buf) peak = std::max(peak, std::fabs(s));
    check(peak == 0.0f, "paused voice outputs silence");
    snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 && snaps[0].paused, "paused voice remains active with paused=true");
    check(near(static_cast<float>(snaps[0].frameCursor),
                 static_cast<float>(cursorBeforePause), 1e-4f),
          "paused voice preserves frameCursor");

    // Resume advances again.
    check(mixer.setVoicePaused(h, false), "setVoicePaused(false) succeeds");
    check(mixer.setVoicePlaybackRate(h, 1.0f), "setVoicePlaybackRate(1.0) succeeds");
    mixer.mixFloat(10, buf);
    snaps = mixer.activeVoiceSnapshots();
    check(near(static_cast<float>(snaps[0].frameCursor),
                 static_cast<float>(cursorBeforePause + 10.0), 1e-3f),
          "resumed voice advances frameCursor by 10 frames at 1.0x");

    // SoundRuntime console commands: sound pause / resume / rate / queued.
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clip);
    runtime.cues().bind("rate-cue", "rate-test");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play rate-cue", &msg),
          "sound play rate-cue succeeds");
    const auto activeSnaps = mixer.activeVoiceSnapshots();
    check(activeSnaps.size() == 1, "runtime play created one voice");
    const std::string idStr = std::to_string(activeSnaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound rate " + idStr + " 1.5", &msg),
          "sound rate command succeeds");
    check(msg.find("rate=1.50") != std::string::npos, "sound rate formats new rate");

    msg.clear();
    check(runtime.executeConsoleCommand("sound pause " + idStr, &msg),
          "sound pause command succeeds");
    check(mixer.isVoicePaused(activeSnaps[0].handle), "sound pause pauses voice");

    msg.clear();
    check(runtime.executeConsoleCommand("sound queued", &msg), "sound queued succeeds");
    check(msg.find("[paused]") != std::string::npos && msg.find("rate=1.50") != std::string::npos,
          "sound queued displays [paused] and rate=1.50");

    msg.clear();
    check(runtime.executeConsoleCommand("sound resume " + idStr, &msg),
          "sound resume command succeeds");
    check(!mixer.isVoicePaused(activeSnaps[0].handle), "sound resume unpauses voice");
    check(!runtime.executeConsoleCommand("sound pause 999999", &msg),
          "sound pause rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound rate 999999 1.2", &msg),
          "sound rate rejects unknown voice handle");
}

static void testVoiceSeekAndInfo() {
    using namespace pp::audio;

    AudioClip clip;
    clip.stem = "seek-test";
    clip.basename = "seek-test.wav";
    clip.sampleRate = 1000;
    clip.channels = 1;
    clip.formatTag = pp::kWaveFormatPcm;
    clip.pcm.assign(2000, 12000); // 2.0 seconds
    clip.decodedFrames = clip.pcm.size();

    // NullAudioBackend reports safe defaults / no-ops.
    NullAudioBackend nullBackend;
    check(!nullBackend.setVoicePositionSec(1, 0.5), "NullAudioBackend::setVoicePositionSec returns false");
    check(nullBackend.voicePositionSec(1) == 0.0, "NullAudioBackend::voicePositionSec returns 0.0");
    check(nullBackend.voiceDurationSec(1) == 0.0, "NullAudioBackend::voiceDurationSec returns 0.0");

    // Non-looping SoftwareAudioMixer seek / clamp / position / duration.
    SoftwareAudioMixer mixer(1000);
    SpatialSoundParams p{};
    p.positional = false;
    p.loop = false;
    const VoiceHandle h = mixer.play(clip, p);
    check(h != kInvalidVoice, "seek test voice started");
    check(near(static_cast<float>(mixer.voiceDurationSec(h)), 2.0f, 1e-4f),
          "voiceDurationSec reports 2.0s");
    check(near(static_cast<float>(mixer.voicePositionSec(h)), 0.0f, 1e-4f),
          "initial voicePositionSec is 0.0s");

    std::vector<float> buf;
    mixer.mixFloat(250, buf);
    check(near(static_cast<float>(mixer.voicePositionSec(h)), 0.25f, 1e-3f),
          "voicePositionSec advances to 0.25s after 250 frames");

    check(mixer.setVoicePositionSec(h, 1.25), "setVoicePositionSec(1.25) succeeds");
    check(near(static_cast<float>(mixer.voicePositionSec(h)), 1.25f, 1e-3f),
          "voicePositionSec reflects seek forward to 1.25s");

    check(mixer.setVoicePositionSec(h, -0.5), "setVoicePositionSec(-0.5) succeeds");
    check(near(static_cast<float>(mixer.voicePositionSec(h)), 0.0f, 1e-4f),
          "negative seek clamps to 0.0s");

    check(mixer.setVoicePositionSec(h, 9.0), "setVoicePositionSec(9.0) clamps non-looping");
    check(near(static_cast<float>(mixer.voicePositionSec(h)), 1.999f, 1e-3f),
          "non-looping seek past end clamps to last frame");

    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 && snaps[0].sampleRate == 1000,
          "VoiceSnapshot carries clip sampleRate");

    check(!mixer.setVoicePositionSec(h, std::numeric_limits<double>::quiet_NaN()),
          "setVoicePositionSec rejects NaN");
    check(!mixer.setVoicePositionSec(kInvalidVoice, 0.5),
          "setVoicePositionSec rejects kInvalidVoice");

    // Looping voice wraps modulo duration.
    mixer.stopAll();
    p.loop = true;
    const VoiceHandle hl = mixer.play(clip, p);
    check(mixer.setVoicePositionSec(hl, 2.5), "looping setVoicePositionSec(2.5) wraps");
    check(near(static_cast<float>(mixer.voicePositionSec(hl)), 0.5f, 1e-3f),
          "looping seek wraps 2.5s -> 0.5s");

    // SoundRuntime console commands: sound seek / sound info / sound queued.
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clip);
    runtime.cues().bind("seek-cue", "seek-test");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play seek-cue", &msg),
          "sound play seek-cue succeeds");
    const auto activeSnaps = mixer.activeVoiceSnapshots();
    check(activeSnaps.size() == 1, "seek runtime play created one voice");
    const std::string idStr = std::to_string(activeSnaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound seek " + idStr + " 0.75", &msg),
          "sound seek command succeeds");
    check(msg.find("pos=0.75/2.00s") != std::string::npos,
          "sound seek formats pos=0.75/2.00s");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info " + idStr, &msg),
          "sound info command succeeds");
    check(msg.find("seek-test") != std::string::npos &&
              msg.find("pos=0.75/2.00s") != std::string::npos &&
              msg.find("rate=1.00") != std::string::npos,
          "sound info displays stem, pos, and rate");

    msg.clear();
    check(runtime.executeConsoleCommand("sound queued", &msg), "sound queued succeeds");
    check(msg.find("pos=0.75/2.00s") != std::string::npos,
          "sound queued displays pos=0.75/2.00s");

    check(!runtime.executeConsoleCommand("sound seek 999999 0.5", &msg),
          "sound seek rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound seek " + idStr + " notanumber", &msg),
          "sound seek rejects invalid seconds");
    check(!runtime.executeConsoleCommand("sound info 999999", &msg),
          "sound info rejects unknown voice handle");
}

static void testVoiceGainAndLoop() {
    using namespace pp::audio;

    AudioClip clip;
    clip.stem = "gain-loop-test";
    clip.basename = "gain-loop-test.wav";
    clip.sampleRate = 1000;
    clip.channels = 1;
    clip.formatTag = pp::kWaveFormatPcm;
    clip.pcm.assign(100, 16384); // 0.1s constant ~0.5 amplitude
    clip.decodedFrames = clip.pcm.size();

    // NullAudioBackend reports safe defaults / no-ops.
    NullAudioBackend nullBackend;
    check(!nullBackend.setVoiceGain(1, 0.5f), "NullAudioBackend::setVoiceGain returns false");
    check(nullBackend.voiceGain(1) == 0.0f, "NullAudioBackend::voiceGain returns 0.0f");
    check(!nullBackend.setVoiceLoop(1, true), "NullAudioBackend::setVoiceLoop returns false");
    check(!nullBackend.isVoiceLooping(1), "NullAudioBackend::isVoiceLooping returns false");

    // SoftwareAudioMixer gain control and clamping.
    SoftwareAudioMixer mixer(1000);
    SpatialSoundParams p{};
    p.positional = false;
    p.baseGain = 1.0f;
    p.loop = true;
    const VoiceHandle h = mixer.play(clip, p);
    check(h != kInvalidVoice, "gain/loop test voice started");
    check(near(mixer.voiceGain(h), 1.0f, 1e-4f), "initial voiceGain is 1.0f");
    check(mixer.isVoiceLooping(h), "initial isVoiceLooping is true");

    std::vector<float> bufFull;
    mixer.mixFloat(8, bufFull);
    check(!bufFull.empty() && bufFull[0] > 0.1f, "full gain produces audible sample");

    check(mixer.setVoiceGain(h, 0.5f), "setVoiceGain(0.5f) succeeds");
    check(near(mixer.voiceGain(h), 0.5f, 1e-4f), "voiceGain reflects 0.5f");
    std::vector<float> bufHalf;
    mixer.mixFloat(8, bufHalf);
    check(near(bufHalf[0], bufFull[0] * 0.5f, 1e-3f),
          "mixed sample scales linearly with setVoiceGain(0.5f)");

    check(mixer.setVoiceGain(h, -1.0f), "setVoiceGain(-1.0f) clamps to 0.0f");
    check(near(mixer.voiceGain(h), 0.0f, 1e-4f), "negative gain clamps to 0.0f");
    check(mixer.setVoiceGain(h, 5.0f), "setVoiceGain(5.0f) clamps to 2.0f");
    check(near(mixer.voiceGain(h), 2.0f, 1e-4f), "high gain clamps to 2.0f");
    check(!mixer.setVoiceGain(h, std::numeric_limits<float>::quiet_NaN()),
          "setVoiceGain rejects NaN");
    check(!mixer.setVoiceGain(kInvalidVoice, 0.5f),
          "setVoiceGain rejects kInvalidVoice");

    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 && near(snaps[0].baseGain, 2.0f, 1e-4f) && snaps[0].loop,
          "VoiceSnapshot reflects updated baseGain and loop");

    // Disabling loop lets voice finish and stop automatically.
    check(mixer.setVoiceLoop(h, false), "setVoiceLoop(false) succeeds");
    check(!mixer.isVoiceLooping(h), "isVoiceLooping reflects false");
    check(!mixer.setVoiceLoop(kInvalidVoice, true), "setVoiceLoop rejects kInvalidVoice");
    std::vector<float> drain;
    mixer.mixFloat(200, drain);
    check(!mixer.isPlaying(h), "non-looping voice stops after advancing past end");

    // Enabling loop on a non-looping voice keeps it alive past end.
    p.loop = false;
    p.baseGain = 1.0f;
    const VoiceHandle h2 = mixer.play(clip, p);
    check(!mixer.isVoiceLooping(h2), "non-looping voice initially has loop=false");
    check(mixer.setVoiceLoop(h2, true), "setVoiceLoop(true) succeeds on live voice");
    mixer.mixFloat(250, drain);
    check(mixer.isPlaying(h2), "voice kept alive after enabling loop");

    // SoundRuntime console commands: sound gain / sound loop.
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clip);
    runtime.cues().bind("gain-loop-cue", "gain-loop-test");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play gain-loop-cue", &msg),
          "sound play gain-loop-cue succeeds");
    const auto activeSnaps = mixer.activeVoiceSnapshots();
    check(activeSnaps.size() == 1, "gain-loop runtime play created one voice");
    const std::string idStr = std::to_string(activeSnaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound gain " + idStr + " 0.4", &msg),
          "sound gain command succeeds");
    check(msg.find("gain=0.40") != std::string::npos, "sound gain formats gain=0.40");
    check(near(mixer.voiceGain(activeSnaps[0].handle), 0.4f, 1e-4f),
          "sound gain updated mixer voice gain");

    msg.clear();
    check(runtime.executeConsoleCommand("sound loop " + idStr + " on", &msg),
          "sound loop on command succeeds");
    check(msg.find("loop=1") != std::string::npos, "sound loop on formats loop=1");
    check(mixer.isVoiceLooping(activeSnaps[0].handle), "sound loop on enabled looping");

    msg.clear();
    check(runtime.executeConsoleCommand("sound loop " + idStr + " off", &msg),
          "sound loop off command succeeds");
    check(msg.find("loop=0") != std::string::npos, "sound loop off formats loop=0");
    check(!mixer.isVoiceLooping(activeSnaps[0].handle), "sound loop off disabled looping");

    check(!runtime.executeConsoleCommand("sound gain 999999 0.5", &msg),
          "sound gain rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound gain " + idStr + " nope", &msg),
          "sound gain rejects invalid gain");
    check(!runtime.executeConsoleCommand("sound loop 999999 on", &msg),
          "sound loop rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound loop " + idStr + " maybe", &msg),
          "sound loop rejects invalid flag");
}

static void testVoiceFade() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(!nullBackend.fadeVoiceGain(1, 0.5f, 1.0, false),
          "NullAudioBackend fadeVoiceGain returns false");
    check(!nullBackend.isVoiceFading(1),
          "NullAudioBackend isVoiceFading returns false");

    AudioClip dc{};
    dc.stem = "fade_dc";
    dc.basename = "fade_dc.wav";
    dc.sampleRate = 1000;
    dc.channels = 1;
    dc.pcm.assign(1000, 16384); // ~0.5 full scale
    dc.decodedFrames = dc.pcm.size();

    SoftwareAudioMixer mixer(1000);
    SpatialSoundParams params{};
    params.positional = false;
    params.loop = true;
    params.baseGain = 0.0f;

    check(!mixer.fadeVoiceGain(kInvalidVoice, 1.0f, 0.5),
          "fadeVoiceGain rejects kInvalidVoice");

    const VoiceHandle h = mixer.play(dc, params);
    check(h != kInvalidVoice, "fade test voice started");
    check(!mixer.isVoiceFading(h), "new voice is not fading");
    check(!mixer.fadeVoiceGain(h, std::numeric_limits<float>::quiet_NaN(), 0.5),
          "fadeVoiceGain rejects NaN target");
    check(!mixer.fadeVoiceGain(h, 1.0f, -0.1),
          "fadeVoiceGain rejects negative duration");
    check(!mixer.fadeVoiceGain(h, 1.0f, std::numeric_limits<double>::infinity()),
          "fadeVoiceGain rejects infinite duration");

    // Fade up from 0.0 to 1.0 over 0.1s (100 frames at 1000 Hz)
    check(mixer.fadeVoiceGain(h, 1.0f, 0.1, false), "fadeVoiceGain fade-up starts");
    check(mixer.isVoiceFading(h), "voice reports fading during ramp");

    std::vector<float> buf;
    mixer.mixFloat(50, buf);
    check(mixer.isVoiceFading(h), "voice still fading halfway through");
    const float midAbsL = std::fabs(buf[49 * 2]);
    const float startAbsL = std::fabs(buf[0]);
    check(midAbsL > startAbsL, "fade-up sample magnitude increases");
    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 && snaps[0].fading, "VoiceSnapshot exposes fading=true");

    mixer.mixFloat(60, buf);
    check(!mixer.isVoiceFading(h), "fade-up completes and clears fading flag");
    check(near(mixer.voiceGain(h), 1.0f, 1e-4f), "fade-up reaches target gain 1.0");
    check(mixer.isPlaying(h), "fade-up keeps voice active");

    // setVoiceGain cancels an active fade
    check(mixer.fadeVoiceGain(h, 0.0f, 1.0, true), "start cancellable fade");
    check(mixer.isVoiceFading(h), "voice fading before cancel");
    check(mixer.setVoiceGain(h, 0.6f), "setVoiceGain succeeds during fade");
    check(!mixer.isVoiceFading(h), "setVoiceGain cancels active fade");
    check(near(mixer.voiceGain(h), 0.6f, 1e-4f), "setVoiceGain sets gain after cancel");

    // Fade out with stopAtEnd=true stops voice cleanly
    check(mixer.fadeVoiceGain(h, 0.0f, 0.05, true), "fade-out stopAtEnd starts");
    mixer.mixFloat(60, buf);
    check(!mixer.isPlaying(h), "fade-out stopAtEnd deactivates voice");

    // Zero-duration fade applies immediately and supports stopAtEnd
    const VoiceHandle h2 = mixer.play(dc, params);
    check(mixer.fadeVoiceGain(h2, 1.5f, 0.0, false), "zero-duration fade applies immediately");
    check(!mixer.isVoiceFading(h2), "zero-duration fade does not stay fading");
    check(near(mixer.voiceGain(h2), 1.5f, 1e-4f), "zero-duration fade sets target gain");
    check(mixer.fadeVoiceGain(h2, 0.0f, 0.0, true), "zero-duration fade stopAtEnd succeeds");
    check(!mixer.isPlaying(h2), "zero-duration fade stopAtEnd stops voice");

    // Console command integration: sound fade & sound info [fading]
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(dc);
    runtime.cues().bind("fade_dc", "fade_dc");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play fade_dc 0 0 0 1.0 1", &msg),
          "sound play fade_dc succeeds");
    auto activeSnaps = mixer.activeVoiceSnapshots();
    check(activeSnaps.size() == 1, "one active voice for sound fade");
    const std::string idStr = std::to_string(activeSnaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound fade " + idStr + " 0.25 0.5", &msg),
          "sound fade command succeeds");
    check(msg.find("target=0.25") != std::string::npos, "sound fade formats target=0.25");
    check(msg.find("dur=0.50s") != std::string::npos, "sound fade formats dur=0.50s");
    check(mixer.isVoiceFading(activeSnaps[0].handle), "sound fade started fade on mixer");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info " + idStr, &msg),
          "sound info succeeds while fading");
    check(msg.find("[fading]") != std::string::npos, "sound info includes [fading]");

    msg.clear();
    check(runtime.executeConsoleCommand("sound fade " + idStr + " 0.0 0.2 stop", &msg),
          "sound fade stop command succeeds");
    check(msg.find("[stop]") != std::string::npos, "sound fade stop formats [stop]");

    check(!runtime.executeConsoleCommand("sound fade 999999 0.5 0.5", &msg),
          "sound fade rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound fade " + idStr + " bad 0.5", &msg),
          "sound fade rejects invalid gain");
    check(!runtime.executeConsoleCommand("sound fade " + idStr + " 0.5 bad", &msg),
          "sound fade rejects invalid duration");
    check(!runtime.executeConsoleCommand("sound fade " + idStr + " 0.5 0.2 maybe", &msg),
          "sound fade rejects invalid stop token");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("FADE <id|all|stem> <gain> <sec> [stop]") != std::string::npos,
          "sound help documents FADE command");
}

static void testVoicePosition() {
    using namespace pp::audio;

    // NullAudioBackend default no-ops
    NullAudioBackend nullBackend;
    check(!nullBackend.setVoicePosition(1, Vec3{1.0f, 2.0f, 3.0f}),
          "NullAudioBackend setVoicePosition returns false");
    const Vec3 nullPos = nullBackend.voicePosition(1);
    check(nullPos.x == 0.0f && nullPos.y == 0.0f && nullPos.z == 0.0f,
          "NullAudioBackend voicePosition returns origin");
    check(!nullBackend.setVoicePositional(1, true),
          "NullAudioBackend setVoicePositional returns false");

    // Constant DC clip for deterministic stereo pan/attenuation verification
    AudioClip dc;
    dc.stem = "pos_dc";
    dc.sampleRate = 1000;
    dc.pcm.assign(500, 16384);

    SoftwareAudioMixer mixer(1000);
    ListenerState listener{};
    listener.position = Vec3{0.0f, 0.0f, 0.0f};
    listener.forward = Vec3{0.0f, 0.0f, 1.0f};
    listener.right = Vec3{1.0f, 0.0f, 0.0f};
    listener.up = Vec3{0.0f, 1.0f, 0.0f};
    mixer.setListener(listener);

    SpatialSoundParams params{};
    params.positional = true;
    params.loop = true;
    params.baseGain = 1.0f;
    params.minDistance = 2.0f;
    params.maxDistance = 50.0f;
    params.position = Vec3{-5.0f, 0.0f, 0.0f}; // left of listener

    // Validation on invalid handle
    check(!mixer.setVoicePosition(kInvalidVoice, Vec3{1.0f, 0.0f, 0.0f}),
          "setVoicePosition rejects kInvalidVoice");
    check(!mixer.setVoicePositional(kInvalidVoice, false),
          "setVoicePositional rejects kInvalidVoice");
    const Vec3 invalidPos = mixer.voicePosition(kInvalidVoice);
    check(invalidPos.x == 0.0f && invalidPos.y == 0.0f && invalidPos.z == 0.0f,
          "voicePosition returns origin for kInvalidVoice");

    const VoiceHandle h = mixer.play(dc, params);
    check(h != kInvalidVoice, "voice starts for position test");
    check(!mixer.setVoicePosition(h, Vec3{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f}),
          "setVoicePosition rejects NaN x");
    check(!mixer.setVoicePosition(h, Vec3{0.0f, std::numeric_limits<float>::infinity(), 0.0f}),
          "setVoicePosition rejects Inf y");
    check(!mixer.setVoicePosition(h + 999, Vec3{1.0f, 0.0f, 0.0f}),
          "setVoicePosition rejects unknown handle");

    // Left position: L > R
    std::vector<float> buf;
    mixer.mixFloat(8, buf);
    check(buf[0] > buf[1], "left position produces L > R");

    // Move right: R > L and snapshot updates
    check(mixer.setVoicePosition(h, Vec3{5.0f, 0.0f, 0.0f}),
          "setVoicePosition moves voice right");
    const Vec3 curPos = mixer.voicePosition(h);
    check(near(curPos.x, 5.0f, 1e-4f) && near(curPos.y, 0.0f, 1e-4f) &&
              near(curPos.z, 0.0f, 1e-4f),
          "voicePosition reflects moved coordinates");
    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 && near(snaps[0].position.x, 5.0f, 1e-4f) &&
              snaps[0].gains.pan > 0.5f,
          "VoiceSnapshot reflects updated position and pan");
    mixer.mixFloat(8, buf);
    check(buf[1] > buf[0], "right position produces R > L");

    // Move beyond maxDistance: silence
    check(mixer.setVoicePosition(h, Vec3{100.0f, 0.0f, 0.0f}),
          "setVoicePosition moves voice beyond maxDistance");
    mixer.mixFloat(8, buf);
    check(near(buf[0], 0.0f, 1e-5f) && near(buf[1], 0.0f, 1e-5f),
          "beyond maxDistance produces silence");

    // Toggle positional off: full 2D stereo gain regardless of distance
    check(mixer.setVoicePositional(h, false), "setVoicePositional(false) succeeds");
    mixer.mixFloat(8, buf);
    check(buf[0] > 0.4f && near(buf[0], buf[1], 1e-4f),
          "non-positional voice ignores distance and pans centered");

    // Toggle positional back on: silence returns
    check(mixer.setVoicePositional(h, true), "setVoicePositional(true) succeeds");
    mixer.mixFloat(8, buf);
    check(near(buf[0], 0.0f, 1e-5f) && near(buf[1], 0.0f, 1e-5f),
          "re-enabling positional restores distance attenuation");

    // Console command integration: sound pos, sound 3d, sound info xyz, sound help
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(dc);
    runtime.cues().bind("pos_dc", "pos_dc");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play pos_dc 0 0 0 1.0 1", &msg),
          "sound play pos_dc succeeds");
    snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1, "one active voice for sound pos");
    const std::string idStr = std::to_string(snaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound pos " + idStr + " 3 4 5", &msg),
          "sound pos command succeeds");
    check(msg.find("(3.00,4.00,5.00)") != std::string::npos,
          "sound pos formats coordinates");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info " + idStr, &msg),
          "sound info succeeds for positional voice");
    check(msg.find("xyz=(3.00,4.00,5.00)") != std::string::npos,
          "sound info includes xyz coordinates");

    msg.clear();
    check(runtime.executeConsoleCommand("sound 3d " + idStr + " off", &msg),
          "sound 3d off succeeds");
    check(msg.find("3d=0") != std::string::npos, "sound 3d off formats 3d=0");

    msg.clear();
    check(runtime.executeConsoleCommand("sound 3d " + idStr + " on", &msg),
          "sound 3d on succeeds");
    check(msg.find("3d=1") != std::string::npos, "sound 3d on formats 3d=1");

    check(!runtime.executeConsoleCommand("sound pos 999999 1 2 3", &msg),
          "sound pos rejects unknown voice handle");
    check(!runtime.executeConsoleCommand("sound pos " + idStr + " bad 2 3", &msg),
          "sound pos rejects invalid coordinate");
    check(!runtime.executeConsoleCommand("sound 3d " + idStr + " maybe", &msg),
          "sound 3d rejects invalid boolean");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("POS <id|all|stem> <x> <y> <z>") != std::string::npos,
          "sound help documents POS command");
    check(msg.find("3D <id|all|stem> <on|off>") != std::string::npos,
          "sound help documents 3D command");
}

static void testVoiceRange() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(!nullBackend.setVoiceRange(1, 2.0f, 50.0f, 1.0f),
          "NullAudioBackend setVoiceRange returns false");
    check(near(nullBackend.voiceMinDistance(1), 0.0f, 1e-6f),
          "NullAudioBackend voiceMinDistance returns 0");
    check(near(nullBackend.voiceMaxDistance(1), 0.0f, 1e-6f),
          "NullAudioBackend voiceMaxDistance returns 0");
    check(near(nullBackend.voiceRolloffFactor(1), 0.0f, 1e-6f),
          "NullAudioBackend voiceRolloffFactor returns 0");

    SoftwareAudioMixer mixer(44100);
    AudioClip dc = makeConstClip("range_dc", 44100, 1024, 16384);
    ListenerState listener{};
    listener.position = Vec3{0.0f, 0.0f, 0.0f};
    listener.forward = Vec3{0.0f, 0.0f, 1.0f};
    listener.right = Vec3{1.0f, 0.0f, 0.0f};
    mixer.setListener(listener);

    SpatialSoundParams p{};
    p.positional = true;
    p.loop = true;
    p.position = Vec3{0.0f, 0.0f, 20.0f};
    p.minDistance = 2.0f;
    p.maxDistance = 100.0f;
    p.rolloffFactor = 1.0f;
    p.baseGain = 1.0f;

    const VoiceHandle h = mixer.play(dc, p);
    check(h != kInvalidVoice, "range voice started");
    check(near(mixer.voiceMinDistance(h), 2.0f, 1e-5f), "initial minDistance is 2");
    check(near(mixer.voiceMaxDistance(h), 100.0f, 1e-5f), "initial maxDistance is 100");
    check(near(mixer.voiceRolloffFactor(h), 1.0f, 1e-5f), "initial rolloffFactor is 1");

    // Validation checks
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    check(!mixer.setVoiceRange(kInvalidVoice, 2.0f, 50.0f, 1.0f),
          "setVoiceRange rejects kInvalidVoice");
    check(!mixer.setVoiceRange(999999, 2.0f, 50.0f, 1.0f),
          "setVoiceRange rejects unknown handle");
    check(!mixer.setVoiceRange(h, nan, 50.0f, 1.0f),
          "setVoiceRange rejects NaN minDistance");
    check(!mixer.setVoiceRange(h, 2.0f, inf, 1.0f),
          "setVoiceRange rejects Inf maxDistance");
    check(!mixer.setVoiceRange(h, 2.0f, 50.0f, nan),
          "setVoiceRange rejects NaN rolloffFactor");
    check(!mixer.setVoiceRange(h, -1.0f, 50.0f, 1.0f),
          "setVoiceRange rejects negative minDistance");
    check(!mixer.setVoiceRange(h, 50.0f, 50.0f, 1.0f),
          "setVoiceRange rejects maxDistance == minDistance");
    check(!mixer.setVoiceRange(h, 60.0f, 50.0f, 1.0f),
          "setVoiceRange rejects maxDistance < minDistance");
    check(!mixer.setVoiceRange(h, 2.0f, 50.0f, -0.5f),
          "setVoiceRange rejects negative rolloffFactor");

    std::vector<float> buf;
    mixer.mixFloat(8, buf);
    const float initialEnergy = buf[0] + buf[1];
    check(initialEnergy > 0.0f, "voice audible at z=20 within maxDistance=100");

    // Shrink maxDistance below source distance (20): should silence immediately
    check(mixer.setVoiceRange(h, 1.0f, 10.0f, 1.0f),
          "setVoiceRange shrinking maxDistance succeeds");
    check(near(mixer.voiceMinDistance(h), 1.0f, 1e-5f) &&
          near(mixer.voiceMaxDistance(h), 10.0f, 1e-5f),
          "updated min/max distance read back");
    mixer.mixFloat(8, buf);
    check(near(buf[0], 0.0f, 1e-5f) && near(buf[1], 0.0f, 1e-5f),
          "voice silenced when maxDistance < distance");

    // Expand minDistance to cover source (20) with higher rolloff: louder than initial
    check(mixer.setVoiceRange(h, 25.0f, 100.0f, 2.0f),
          "setVoiceRange expanding minDistance succeeds");
    check(near(mixer.voiceRolloffFactor(h), 2.0f, 1e-5f),
          "updated rolloffFactor read back");
    mixer.mixFloat(8, buf);
    check(buf[0] + buf[1] > initialEnergy,
          "voice louder when minDistance covers source");

    auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1 &&
          near(snaps[0].minDistance, 25.0f, 1e-5f) &&
          near(snaps[0].maxDistance, 100.0f, 1e-5f) &&
          near(snaps[0].rolloffFactor, 2.0f, 1e-5f),
          "VoiceSnapshot exposes range fields");

    // Console command integration: sound range, sound info range, sound help
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(dc);
    runtime.cues().bind("range_dc", "range_dc");
    std::string msg;
    check(runtime.executeConsoleCommand("sound play range_dc 0 0 10 1.0 1", &msg),
          "sound play range_dc succeeds");
    snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 1, "one active voice for sound range");
    const std::string idStr = std::to_string(snaps[0].handle);

    msg.clear();
    check(runtime.executeConsoleCommand("sound range " + idStr + " 5 50", &msg),
          "sound range (default rolloff) succeeds");
    check(msg.find("min=5.00 max=50.00 rolloff=1.00") != std::string::npos,
          "sound range formats default rolloff");

    msg.clear();
    check(runtime.executeConsoleCommand("sound range " + idStr + " 3 80 1.5", &msg),
          "sound range (explicit rolloff) succeeds");
    check(msg.find("min=3.00 max=80.00 rolloff=1.50") != std::string::npos,
          "sound range formats explicit rolloff");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info " + idStr, &msg),
          "sound info succeeds for ranged voice");
    check(msg.find("range=(3.00..80.00,r=1.50)") != std::string::npos,
          "sound info includes range tuple");

    check(!runtime.executeConsoleCommand("sound range 999999 2 40", &msg),
          "sound range rejects unknown handle");
    check(!runtime.executeConsoleCommand("sound range " + idStr + " 40 20", &msg),
          "sound range rejects max <= min");
    check(!runtime.executeConsoleCommand("sound range " + idStr + " bad 40", &msg),
          "sound range rejects invalid min");
    check(!runtime.executeConsoleCommand("sound range " + idStr + " 2 40 bad", &msg),
          "sound range rejects invalid rolloff");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("RANGE <id|all|stem> <min> <max> [rolloff]") != std::string::npos,
          "sound help documents RANGE command");
}

static void testVoiceQueriesAndBulkControls() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(near(nullBackend.voicePlaybackRate(1), 0.0f, 1e-6f),
          "NullAudioBackend voicePlaybackRate returns 0");
    check(!nullBackend.isVoicePositional(1),
          "NullAudioBackend isVoicePositional returns false");
    check(nullBackend.stopStem("tone") == 0,
          "NullAudioBackend stopStem returns 0");

    SoftwareAudioMixer mixer(44100);
    AudioClip clipA;
    clipA.stem = "Bulk_Tone_A";
    clipA.basename = "Bulk_Tone_A.wav";
    clipA.sampleRate = 44100;
    clipA.channels = 1;
    clipA.pcm.assign(44100, 8000);
    clipA.decodedFrames = clipA.pcm.size();

    AudioClip clipB;
    clipB.stem = "Bulk_Tone_B";
    clipB.basename = "Bulk_Tone_B.wav";
    clipB.sampleRate = 44100;
    clipB.channels = 1;
    clipB.pcm.assign(44100, 8000);
    clipB.decodedFrames = clipB.pcm.size();

    SpatialSoundParams pA{};
    pA.positional = true;
    pA.playbackRate = 1.25f;
    pA.loop = true;

    SpatialSoundParams pB{};
    pB.positional = false;
    pB.playbackRate = 0.75f;
    pB.loop = true;

    const VoiceHandle hA1 = mixer.play(clipA, pA);
    const VoiceHandle hA2 = mixer.play(clipA, pA);
    const VoiceHandle hB = mixer.play(clipB, pB);
    check(hA1 != kInvalidVoice && hA2 != kInvalidVoice && hB != kInvalidVoice,
          "bulk control voices started");

    check(near(mixer.voicePlaybackRate(hA1), 1.25f, 1e-5f),
          "voicePlaybackRate reports initial rate");
    check(near(mixer.voicePlaybackRate(kInvalidVoice), 0.0f, 1e-6f),
          "voicePlaybackRate returns 0 for invalid handle");
    check(!mixer.setVoicePlaybackRate(hA1, std::numeric_limits<float>::quiet_NaN()),
          "setVoicePlaybackRate rejects NaN");
    check(!mixer.setVoicePlaybackRate(hA1, std::numeric_limits<float>::infinity()),
          "setVoicePlaybackRate rejects infinity");
    check(near(mixer.voicePlaybackRate(hA1), 1.25f, 1e-5f),
          "voicePlaybackRate unchanged after invalid rate");

    check(mixer.isVoicePositional(hA1), "isVoicePositional true for positional voice");
    check(!mixer.isVoicePositional(hB), "isVoicePositional false for non-positional voice");
    check(mixer.setVoicePositional(hB, true), "setVoicePositional enables 3D");
    check(mixer.isVoicePositional(hB), "isVoicePositional reflects update");
    check(!mixer.isVoicePositional(kInvalidVoice),
          "isVoicePositional false for invalid handle");

    check(mixer.stopStem("") == 0, "stopStem ignores empty stem");
    check(mixer.stopStem("nonexistent") == 0, "stopStem returns 0 for unknown stem");
    check(mixer.stopStem("bulk_tone_a") == 2,
          "stopStem stops all matching voices case-insensitively");
    check(!mixer.isPlaying(hA1) && !mixer.isPlaying(hA2) && mixer.isPlaying(hB),
          "stopStem leaves non-matching voices active");

    // SoundRuntime console commands: STOP <stem>, PAUSE ALL, RESUME ALL, HELP
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);
    runtime.cues().bind("bulk_tone_a", "bulk_tone_a");
    runtime.cues().bind("bulk_tone_b", "bulk_tone_b");

    std::string msg;
    check(runtime.executeConsoleCommand("sound play Bulk_Tone_A 0 0 0 1 1", &msg),
          "play Bulk_Tone_A #1 for bulk commands");
    check(runtime.executeConsoleCommand("sound play Bulk_Tone_A 0 0 0 1 1", &msg),
          "play Bulk_Tone_A #2 for bulk commands");
    check(runtime.executeConsoleCommand("sound play Bulk_Tone_B 0 0 0 1 1", &msg),
          "play Bulk_Tone_B for bulk commands");
    check(runtime.backend().activeVoiceCount() == 3, "three voices active before pause all");

    msg.clear();
    check(runtime.executeConsoleCommand("sound pause all", &msg), "sound pause all succeeds");
    check(msg.find("3 voice(s)") != std::string::npos,
          "sound pause all reports paused count");
    for (const auto& v : runtime.backend().activeVoiceSnapshots()) {
        check(v.paused, "voice paused after sound pause all");
    }

    msg.clear();
    check(runtime.executeConsoleCommand("sound resume all", &msg), "sound resume all succeeds");
    check(msg.find("3 voice(s)") != std::string::npos,
          "sound resume all reports resumed count");
    for (const auto& v : runtime.backend().activeVoiceSnapshots()) {
        check(!v.paused, "voice resumed after sound resume all");
    }

    msg.clear();
    check(runtime.executeConsoleCommand("sound stop bulk_tone_a", &msg),
          "sound stop <stem> stops matching voices");
    check(msg.find("Stopped 2 voice(s): bulk_tone_a") != std::string::npos,
          "sound stop <stem> reports stopped count");
    check(runtime.backend().activeVoiceCount() == 1,
          "one voice remains after sound stop bulk_tone_a");

    msg.clear();
    check(!runtime.executeConsoleCommand("sound stop missing_stem", &msg),
          "sound stop <missing> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("STOP [id|all|stem]") != std::string::npos,
          "sound help documents STOP [id|all|stem]");
    check(msg.find("PAUSE <id|all|stem>") != std::string::npos,
          "sound help documents PAUSE <id|all|stem>");
    check(msg.find("RESUME <id|all|stem>") != std::string::npos,
          "sound help documents RESUME <id|all|stem>");
    check(msg.find("FADE <id|all|stem>") != std::string::npos,
          "sound help documents FADE <id|all|stem>");
}

static void testStemFadeAndPause() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(nullBackend.setStemPaused("tone", true) == 0,
          "NullAudioBackend setStemPaused returns 0");
    check(nullBackend.fadeStem("tone", 0.5f, 1.0, false) == 0,
          "NullAudioBackend fadeStem returns 0");
    check(nullBackend.fadeAllVoices(0.5f, 1.0, false) == 0,
          "NullAudioBackend fadeAllVoices returns 0");

    SoftwareAudioMixer mixer(44100);
    AudioClip clipA;
    clipA.stem = "Stem_Alpha";
    clipA.basename = "Stem_Alpha.wav";
    clipA.sampleRate = 44100;
    clipA.channels = 1;
    clipA.pcm.assign(44100, 10000);
    clipA.decodedFrames = clipA.pcm.size();

    AudioClip clipB;
    clipB.stem = "Stem_Beta";
    clipB.basename = "Stem_Beta.wav";
    clipB.sampleRate = 44100;
    clipB.channels = 1;
    clipB.pcm.assign(44100, 10000);
    clipB.decodedFrames = clipB.pcm.size();

    SpatialSoundParams params{};
    params.positional = false;
    params.baseGain = 1.0f;
    params.loop = true;

    const VoiceHandle hA1 = mixer.play(clipA, params);
    const VoiceHandle hA2 = mixer.play(clipA, params);
    const VoiceHandle hB = mixer.play(clipB, params);

    // setStemPaused validation and case-insensitive matching.
    check(mixer.setStemPaused("", true) == 0, "setStemPaused ignores empty stem");
    check(mixer.setStemPaused("missing", true) == 0, "setStemPaused returns 0 for unknown stem");
    check(mixer.setStemPaused("stem_alpha", true) == 2,
          "setStemPaused pauses matching voices case-insensitively");
    check(mixer.isVoicePaused(hA1) && mixer.isVoicePaused(hA2) && !mixer.isVoicePaused(hB),
          "setStemPaused only pauses matching voices");
    check(mixer.setStemPaused("STEM_ALPHA", false) == 2,
          "setStemPaused resumes matching voices case-insensitively");
    check(!mixer.isVoicePaused(hA1) && !mixer.isVoicePaused(hA2),
          "setStemPaused cleared pause flags");

    // fadeStem validation and execution.
    check(mixer.fadeStem("", 0.5f, 1.0, false) == 0, "fadeStem ignores empty stem");
    check(mixer.fadeStem("stem_alpha", std::numeric_limits<float>::quiet_NaN(), 1.0, false) == 0,
          "fadeStem rejects NaN target");
    check(mixer.fadeStem("stem_alpha", 0.5f, -1.0, false) == 0,
          "fadeStem rejects negative duration");
    check(mixer.fadeStem("stem_alpha", 0.25f, 0.5, false) == 2,
          "fadeStem fades all matching voices case-insensitively");
    check(mixer.isVoiceFading(hA1) && mixer.isVoiceFading(hA2) && !mixer.isVoiceFading(hB),
          "fadeStem only fades matching voices");

    // fadeAllVoices validation, clamping, and zero-duration immediate stop.
    check(mixer.fadeAllVoices(0.5f, std::numeric_limits<double>::infinity(), false) == 0,
          "fadeAllVoices rejects infinite duration");
    check(mixer.fadeAllVoices(0.0f, 0.0, false) == 3,
          "fadeAllVoices zero-duration sets gain immediately");
    check(near(mixer.voiceGain(hA1), 0.0f, 1e-5f) &&
              near(mixer.voiceGain(hA2), 0.0f, 1e-5f) &&
              near(mixer.voiceGain(hB), 0.0f, 1e-5f),
          "fadeAllVoices zero-duration updated all gains");
    check(mixer.fadeAllVoices(0.0f, 0.0, true) == 3,
          "fadeAllVoices zero-duration stopAtEnd stops all voices");
    check(mixer.activeVoiceCount() == 0,
          "fadeAllVoices zero-duration stopAtEnd cleared active voices");

    // SoundRuntime console commands: PAUSE/RESUME <stem>, FADE <stem|all>
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);
    runtime.cues().bind("stem_alpha", "stem_alpha");
    runtime.cues().bind("stem_beta", "stem_beta");

    std::string msg;
    check(runtime.executeConsoleCommand("sound play Stem_Alpha 0 0 0 1 1", &msg),
          "play Stem_Alpha #1 for stem fade/pause");
    check(runtime.executeConsoleCommand("sound play Stem_Alpha 0 0 0 1 1", &msg),
          "play Stem_Alpha #2 for stem fade/pause");
    check(runtime.executeConsoleCommand("sound play Stem_Beta 0 0 0 1 1", &msg),
          "play Stem_Beta for stem fade/pause");

    msg.clear();
    check(runtime.executeConsoleCommand("sound pause stem_alpha", &msg),
          "sound pause <stem> succeeds");
    check(msg.find("2 voice(s): stem_alpha") != std::string::npos,
          "sound pause <stem> reports count and stem");
    check(!runtime.executeConsoleCommand("sound pause unknown_stem", &msg),
          "sound pause <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound resume stem_alpha", &msg),
          "sound resume <stem> succeeds");
    check(msg.find("2 voice(s): stem_alpha") != std::string::npos,
          "sound resume <stem> reports count and stem");

    msg.clear();
    check(runtime.executeConsoleCommand("sound fade stem_alpha 0.5 1.0", &msg),
          "sound fade <stem> succeeds");
    check(msg.find("2 voice(s): stem_alpha target=0.50 dur=1.00s") != std::string::npos,
          "sound fade <stem> formats count, stem, target, duration");
    check(!runtime.executeConsoleCommand("sound fade unknown_stem 0.5 1.0", &msg),
          "sound fade <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound fade all 0.0 0.0 stop", &msg),
          "sound fade all 0 0 stop succeeds");
    check(msg.find("3 voice(s) target=0.00 dur=0.00s [stop]") != std::string::npos,
          "sound fade all formats count and [stop]");
    check(runtime.backend().activeVoiceCount() == 0,
          "sound fade all 0 0 stop cleared active voices");
}

static void testStemGainRateAndPauseAll() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(nullBackend.setAllVoicesPaused(true) == 0,
          "NullAudioBackend setAllVoicesPaused returns 0");
    check(nullBackend.activeStemCount("tone") == 0,
          "NullAudioBackend activeStemCount returns 0");
    check(nullBackend.setStemGain("tone", 0.5f) == 0,
          "NullAudioBackend setStemGain returns 0");
    check(nullBackend.setStemPlaybackRate("tone", 1.5f) == 0,
          "NullAudioBackend setStemPlaybackRate returns 0");

    SoftwareAudioMixer mixer(44100);
    AudioClip clipA;
    clipA.stem = "Group_One";
    clipA.basename = "Group_One.wav";
    clipA.sampleRate = 44100;
    clipA.channels = 1;
    clipA.pcm.assign(44100, 10000);
    clipA.decodedFrames = clipA.pcm.size();

    AudioClip clipB;
    clipB.stem = "Group_Two";
    clipB.basename = "Group_Two.wav";
    clipB.sampleRate = 44100;
    clipB.channels = 1;
    clipB.pcm.assign(44100, 10000);
    clipB.decodedFrames = clipB.pcm.size();

    SpatialSoundParams params{};
    params.positional = false;
    params.baseGain = 1.0f;
    params.loop = true;

    const VoiceHandle hA1 = mixer.play(clipA, params);
    const VoiceHandle hA2 = mixer.play(clipA, params);
    const VoiceHandle hB = mixer.play(clipB, params);

    // activeStemCount
    check(mixer.activeStemCount("") == 0, "activeStemCount ignores empty stem");
    check(mixer.activeStemCount("missing") == 0, "activeStemCount returns 0 for unknown stem");
    check(mixer.activeStemCount("group_one") == 2,
          "activeStemCount matches case-insensitively");
    check(mixer.activeStemCount("GROUP_TWO") == 1,
          "activeStemCount counts single voice");

    // setAllVoicesPaused
    check(mixer.setAllVoicesPaused(true) == 3, "setAllVoicesPaused pauses all voices");
    check(mixer.isVoicePaused(hA1) && mixer.isVoicePaused(hA2) && mixer.isVoicePaused(hB),
          "all voices paused by setAllVoicesPaused(true)");
    check(mixer.setAllVoicesPaused(false) == 3, "setAllVoicesPaused resumes all voices");
    check(!mixer.isVoicePaused(hA1) && !mixer.isVoicePaused(hA2) && !mixer.isVoicePaused(hB),
          "all voices resumed by setAllVoicesPaused(false)");

    // setStemGain validation, clamping, and fade cancellation
    check(mixer.fadeStem("group_one", 0.2f, 1.0, false) == 2,
          "start fade on group_one before setStemGain");
    check(mixer.setStemGain("", 0.5f) == 0, "setStemGain ignores empty stem");
    check(mixer.setStemGain("group_one", std::numeric_limits<float>::quiet_NaN()) == 0,
          "setStemGain rejects NaN");
    check(mixer.setStemGain("group_one", 5.0f) == 2, "setStemGain clamps high gain");
    check(near(mixer.voiceGain(hA1), 2.0f, 1e-5f) &&
              near(mixer.voiceGain(hA2), 2.0f, 1e-5f) &&
              near(mixer.voiceGain(hB), 1.0f, 1e-5f),
          "setStemGain updated only matching voices and clamped to 2.0");
    check(!mixer.isVoiceFading(hA1) && !mixer.isVoiceFading(hA2),
          "setStemGain cancels active fades on matching voices");

    // setStemPlaybackRate validation and clamping
    check(mixer.setStemPlaybackRate("", 1.5f) == 0, "setStemPlaybackRate ignores empty stem");
    check(mixer.setStemPlaybackRate("group_one", std::numeric_limits<float>::infinity()) == 0,
          "setStemPlaybackRate rejects infinity");
    check(mixer.setStemPlaybackRate("group_one", 10.0f) == 2,
          "setStemPlaybackRate clamps high rate");
    check(near(mixer.voicePlaybackRate(hA1), kMaxPlaybackRate, 1e-5f) &&
              near(mixer.voicePlaybackRate(hA2), kMaxPlaybackRate, 1e-5f) &&
              near(mixer.voicePlaybackRate(hB), 1.0f, 1e-5f),
          "setStemPlaybackRate updated only matching voices and clamped to max");

    // SoundRuntime console commands: GAIN <stem>, RATE <stem>, HELP
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);
    runtime.cues().bind("group_one", "group_one");
    runtime.cues().bind("group_two", "group_two");

    std::string msg;
    check(runtime.executeConsoleCommand("sound play Group_One 0 0 0 1 1", &msg),
          "play Group_One #1 for stem gain/rate");
    check(runtime.executeConsoleCommand("sound play Group_One 0 0 0 1 1", &msg),
          "play Group_One #2 for stem gain/rate");
    check(runtime.executeConsoleCommand("sound play Group_Two 0 0 0 1 1", &msg),
          "play Group_Two for stem gain/rate");

    msg.clear();
    check(runtime.executeConsoleCommand("sound gain group_one 0.4", &msg),
          "sound gain <stem> succeeds");
    check(msg.find("2 voice(s): group_one gain=0.40") != std::string::npos,
          "sound gain <stem> reports count, stem, and gain");
    check(!runtime.executeConsoleCommand("sound gain unknown_stem 0.4", &msg),
          "sound gain <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound rate group_one 1.75", &msg),
          "sound rate <stem> succeeds");
    check(msg.find("2 voice(s): group_one rate=1.75") != std::string::npos,
          "sound rate <stem> reports count, stem, and rate");
    check(!runtime.executeConsoleCommand("sound rate unknown_stem 1.75", &msg),
          "sound rate <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("RATE <id|all|stem> <rate>") != std::string::npos,
          "sound help documents RATE <id|all|stem> <rate>");
    check(msg.find("GAIN <id|all|stem> <gain>") != std::string::npos,
          "sound help documents GAIN <id|all|stem> <gain>");
}

static void testStemLoopPositionalAndRange() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(nullBackend.setStemLoop("tone", true) == 0,
          "NullAudioBackend setStemLoop returns 0");
    check(nullBackend.setStemPositional("tone", true) == 0,
          "NullAudioBackend setStemPositional returns 0");
    check(nullBackend.setStemRange("tone", 2.0f, 50.0f, 1.0f) == 0,
          "NullAudioBackend setStemRange returns 0");

    SoftwareAudioMixer mixer(44100);
    AudioClip clipA;
    clipA.stem = "Spatial_One";
    clipA.basename = "Spatial_One.wav";
    clipA.sampleRate = 44100;
    clipA.channels = 1;
    clipA.pcm.assign(44100, 12000);
    clipA.decodedFrames = clipA.pcm.size();

    AudioClip clipB;
    clipB.stem = "Spatial_Two";
    clipB.basename = "Spatial_Two.wav";
    clipB.sampleRate = 44100;
    clipB.channels = 1;
    clipB.pcm.assign(44100, 12000);
    clipB.decodedFrames = clipB.pcm.size();

    SpatialSoundParams pA{};
    pA.positional = true;
    pA.loop = false;
    pA.position = Vec3{0.0f, 0.0f, 20.0f};
    pA.minDistance = 2.0f;
    pA.maxDistance = 100.0f;
    pA.rolloffFactor = 1.0f;
    pA.baseGain = 1.0f;

    SpatialSoundParams pB = pA;
    pB.position = Vec3{0.0f, 0.0f, 5.0f};

    const VoiceHandle hA1 = mixer.play(clipA, pA);
    const VoiceHandle hA2 = mixer.play(clipA, pA);
    const VoiceHandle hB = mixer.play(clipB, pB);

    // setStemLoop
    check(mixer.setStemLoop("", true) == 0, "setStemLoop ignores empty stem");
    check(mixer.setStemLoop("missing", true) == 0, "setStemLoop returns 0 for unknown stem");
    check(mixer.setStemLoop("spatial_one", true) == 2,
          "setStemLoop enables looping case-insensitively");
    check(mixer.isVoiceLooping(hA1) && mixer.isVoiceLooping(hA2) && !mixer.isVoiceLooping(hB),
          "setStemLoop only updated matching voices");

    // setStemPositional
    check(mixer.setStemPositional("", false) == 0, "setStemPositional ignores empty stem");
    check(mixer.setStemPositional("missing", false) == 0,
          "setStemPositional returns 0 for unknown stem");
    check(mixer.setStemPositional("SPATIAL_ONE", false) == 2,
          "setStemPositional toggles 3D off case-insensitively");
    check(!mixer.isVoicePositional(hA1) && !mixer.isVoicePositional(hA2) &&
              mixer.isVoicePositional(hB),
          "setStemPositional only updated matching voices");
    check(mixer.setStemPositional("spatial_one", true) == 2,
          "setStemPositional toggles 3D back on");
    check(mixer.isVoicePositional(hA1) && mixer.isVoicePositional(hA2),
          "setStemPositional restored 3D on matching voices");

    // setStemRange validation and gain update
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(mixer.setStemRange("", 2.0f, 50.0f, 1.0f) == 0,
          "setStemRange ignores empty stem");
    check(mixer.setStemRange("spatial_one", nan, 50.0f, 1.0f) == 0,
          "setStemRange rejects NaN minDistance");
    check(mixer.setStemRange("spatial_one", 50.0f, 20.0f, 1.0f) == 0,
          "setStemRange rejects max <= min");
    check(mixer.setStemRange("spatial_one", 2.0f, 50.0f, -1.0f) == 0,
          "setStemRange rejects negative rolloff");
    check(mixer.setStemRange("spatial_one", 4.0f, 80.0f, 1.5f) == 2,
          "setStemRange updates matching voices case-insensitively");
    check(near(mixer.voiceMinDistance(hA1), 4.0f, 1e-5f) &&
              near(mixer.voiceMaxDistance(hA2), 80.0f, 1e-5f) &&
              near(mixer.voiceRolloffFactor(hA1), 1.5f, 1e-5f) &&
              near(mixer.voiceMaxDistance(hB), 100.0f, 1e-5f),
          "setStemRange only updated matching voices");

    // SoundRuntime console commands: LOOP <stem>, 3D <stem>, RANGE <stem>, HELP
    SoundRuntime runtime(mixer);
    mixer.stopAll();
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);
    runtime.cues().bind("spatial_one", "spatial_one");
    runtime.cues().bind("spatial_two", "spatial_two");

    std::string msg;
    check(runtime.executeConsoleCommand("sound play Spatial_One 0 0 10 1 0", &msg),
          "play Spatial_One #1 for stem loop/3d/range");
    check(runtime.executeConsoleCommand("sound play Spatial_One 0 0 10 1 0", &msg),
          "play Spatial_One #2 for stem loop/3d/range");
    check(runtime.executeConsoleCommand("sound play Spatial_Two 0 0 10 1 0", &msg),
          "play Spatial_Two for stem loop/3d/range");

    msg.clear();
    check(runtime.executeConsoleCommand("sound loop spatial_one on", &msg),
          "sound loop <stem> on succeeds");
    check(msg.find("2 voice(s): spatial_one loop=1") != std::string::npos,
          "sound loop <stem> reports count, stem, and loop=1");
    check(!runtime.executeConsoleCommand("sound loop unknown_stem on", &msg),
          "sound loop <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound 3d spatial_one off", &msg),
          "sound 3d <stem> off succeeds");
    check(msg.find("2 voice(s): spatial_one 3d=0") != std::string::npos,
          "sound 3d <stem> reports count, stem, and 3d=0");
    check(!runtime.executeConsoleCommand("sound 3d unknown_stem off", &msg),
          "sound 3d <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound range spatial_one 3 60 1.25", &msg),
          "sound range <stem> succeeds");
    check(msg.find("2 voice(s): spatial_one min=3.00 max=60.00 rolloff=1.25") != std::string::npos,
          "sound range <stem> reports count, stem, min, max, rolloff");
    check(!runtime.executeConsoleCommand("sound range unknown_stem 3 60", &msg),
          "sound range <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("LOOP <id|all|stem> <on|off>") != std::string::npos,
          "sound help documents LOOP <id|all|stem> <on|off>");
    check(msg.find("3D <id|all|stem> <on|off>") != std::string::npos,
          "sound help documents 3D <id|all|stem> <on|off>");
    check(msg.find("RANGE <id|all|stem> <min> <max> [rolloff]") != std::string::npos,
          "sound help documents RANGE <id|all|stem> <min> <max> [rolloff]");
}

static void testStemPositionAndSeek() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(nullBackend.setStemPosition("foo", Vec3{1.0f, 2.0f, 3.0f}) == 0,
          "NullAudioBackend::setStemPosition returns 0");
    check(nullBackend.setStemPositionSec("foo", 0.5) == 0,
          "NullAudioBackend::setStemPositionSec returns 0");

    AudioClip clipA;
    clipA.stem = "pos_seek_a";
    clipA.sampleRate = 1000;
    clipA.pcm.assign(2000, 5000); // 2.0 s

    AudioClip clipB;
    clipB.stem = "pos_seek_b";
    clipB.sampleRate = 1000;
    clipB.pcm.assign(2000, 5000);

    SoftwareAudioMixer mixer(44100);
    SpatialSoundParams pA{};
    pA.positional = true;
    pA.loop = false;
    pA.position = Vec3{0.0f, 0.0f, 5.0f};
    SpatialSoundParams pALoop = pA;
    pALoop.loop = true;

    const VoiceHandle a1 = mixer.play(clipA, pA);
    const VoiceHandle a2 = mixer.play(clipA, pALoop);
    const VoiceHandle b1 = mixer.play(clipB, pA);
    check(a1 != kInvalidVoice && a2 != kInvalidVoice && b1 != kInvalidVoice,
          "played voices for setStemPosition/setStemPositionSec");

    // Validation guards
    check(mixer.setStemPosition("", Vec3{1.0f, 2.0f, 3.0f}) == 0,
          "setStemPosition rejects empty stem");
    check(mixer.setStemPosition("pos_seek_a", Vec3{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f}) == 0,
          "setStemPosition rejects NaN coordinate");
    check(mixer.setStemPositionSec("", 0.5) == 0,
          "setStemPositionSec rejects empty stem");
    check(mixer.setStemPositionSec("pos_seek_a", std::numeric_limits<double>::infinity()) == 0,
          "setStemPositionSec rejects non-finite seconds");

    // setStemPosition updates only matching stem (case-insensitive)
    check(mixer.setStemPosition("POS_SEEK_A", Vec3{10.0f, 0.0f, 0.0f}) == 2,
          "setStemPosition updates both matching voices case-insensitively");
    check(near(mixer.voicePosition(a1).x, 10.0f, 1e-4f) &&
              near(mixer.voicePosition(a2).x, 10.0f, 1e-4f),
          "matching voices moved to x=10");
    check(near(mixer.voicePosition(b1).x, 0.0f, 1e-4f) &&
              near(mixer.voicePosition(b1).z, 5.0f, 1e-4f),
          "non-matching voice position unchanged");

    // setStemPositionSec clamps non-looping and wraps looping voices
    check(mixer.setStemPositionSec("POS_SEEK_A", 2.5) == 2,
          "setStemPositionSec updates both matching voices case-insensitively");
    check(near(static_cast<float>(mixer.voicePositionSec(a1)), 1.999f, 1e-3f),
          "non-looping voice clamped to clip end");
    check(near(static_cast<float>(mixer.voicePositionSec(a2)), 0.5f, 1e-3f),
          "looping voice wrapped modulo clip length");
    check(near(static_cast<float>(mixer.voicePositionSec(b1)), 0.0f, 1e-3f),
          "non-matching voice cursor unchanged");

    // SoundRuntime console commands: sound pos <stem> / sound seek <stem>
    SoftwareAudioMixer rtMixer(44100);
    SoundRuntime runtime(rtMixer);
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);

    std::string msg;
    check(runtime.executeConsoleCommand("sound play pos_seek_a 0 0 5 1 0", &msg),
          "play pos_seek_a #1 for stem pos/seek");
    check(runtime.executeConsoleCommand("sound play pos_seek_a 0 0 5 1 1", &msg),
          "play pos_seek_a #2 for stem pos/seek");
    check(runtime.executeConsoleCommand("sound play pos_seek_b 0 0 5 1 0", &msg),
          "play pos_seek_b for stem pos/seek");

    msg.clear();
    check(runtime.executeConsoleCommand("sound pos pos_seek_a 3 4 5", &msg),
          "sound pos <stem> succeeds");
    check(msg.find("2 voice(s): pos_seek_a (3.00,4.00,5.00)") != std::string::npos,
          "sound pos <stem> reports count, stem, and coords");
    check(!runtime.executeConsoleCommand("sound pos unknown_stem 1 2 3", &msg),
          "sound pos <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound seek pos_seek_a 1.25", &msg),
          "sound seek <stem> succeeds");
    check(msg.find("2 voice(s): pos_seek_a pos=1.25s") != std::string::npos,
          "sound seek <stem> reports count, stem, and position");
    check(!runtime.executeConsoleCommand("sound seek unknown_stem 0.5", &msg),
          "sound seek <unknown> returns false");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("POS <id|all|stem> <x> <y> <z>") != std::string::npos,
          "sound help documents POS <id|all|stem> <x> <y> <z>");
    check(msg.find("SEEK <id|all|stem> <sec>") != std::string::npos,
          "sound help documents SEEK <id|all|stem> <sec>");
}

static void testSoundInfoStemAndAll() {
    using namespace pp::audio;

    AudioClip clipA;
    clipA.stem = "info_alpha";
    clipA.sampleRate = 1000;
    clipA.pcm.assign(2000, 4000);

    AudioClip clipB;
    clipB.stem = "info_beta";
    clipB.sampleRate = 1000;
    clipB.pcm.assign(2000, 4000);

    SoftwareAudioMixer mixer(44100);
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);

    std::string msg;
    check(!runtime.executeConsoleCommand("sound info all", &msg),
          "sound info all returns false when no sounds playing");
    check(msg == kMsgStopNoSounds,
          "sound info all reports no-sounds message when idle");

    check(runtime.executeConsoleCommand("sound play info_alpha 0 0 5 1 0", &msg),
          "play info_alpha #1");
    check(runtime.executeConsoleCommand("sound play info_alpha 0 0 8 1 1", &msg),
          "play info_alpha #2");
    check(runtime.executeConsoleCommand("sound play info_beta 0 0 3 1 0", &msg),
          "play info_beta #1");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info INFO_ALPHA", &msg),
          "sound info <stem> succeeds case-insensitively");
    check(msg.find("info_alpha") != std::string::npos &&
              msg.find("info_beta") == std::string::npos &&
              msg.find('\n') != std::string::npos,
          "sound info <stem> lists both matching voices and excludes others");

    msg.clear();
    check(!runtime.executeConsoleCommand("sound info missing_stem", &msg),
          "sound info <unknown_stem> returns false");
    check(msg.find(kMsgStopNotFoundPrefix) != std::string::npos,
          "sound info <unknown_stem> reports not-found prefix");

    msg.clear();
    check(runtime.executeConsoleCommand("sound info all", &msg),
          "sound info all succeeds when voices are active");
    check(msg.find("info_alpha") != std::string::npos &&
              msg.find("info_beta") != std::string::npos,
          "sound info all includes all active stems");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg),
          "sound help succeeds for INFO check");
    check(msg.find("INFO <id|all|stem>") != std::string::npos,
          "sound help documents INFO <id|all|stem>");
}

static void testSoundAllTargetSymmetry() {
    using namespace pp::audio;

    AudioClip clipA;
    clipA.stem = "all_alpha";
    clipA.sampleRate = 1000;
    clipA.pcm.assign(4000, 4000);

    AudioClip clipB;
    clipB.stem = "all_beta";
    clipB.sampleRate = 1000;
    clipB.pcm.assign(4000, 4000);

    SoftwareAudioMixer mixer(44100);
    SoundRuntime runtime(mixer);
    runtime.bank().addClip(clipA);
    runtime.bank().addClip(clipB);

    std::string msg;
    // Idle rejections return kMsgStopNoSounds.
    check(!runtime.executeConsoleCommand("sound rate all 1.5", &msg) && msg == kMsgStopNoSounds,
          "sound rate all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound gain all 0.5", &msg) && msg == kMsgStopNoSounds,
          "sound gain all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound loop all on", &msg) && msg == kMsgStopNoSounds,
          "sound loop all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound pos all 1 2 3", &msg) && msg == kMsgStopNoSounds,
          "sound pos all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound 3d all off", &msg) && msg == kMsgStopNoSounds,
          "sound 3d all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound range all 5 50 1.5", &msg) && msg == kMsgStopNoSounds,
          "sound range all reports no sounds when idle");
    check(!runtime.executeConsoleCommand("sound seek all 1.0", &msg) && msg == kMsgStopNoSounds,
          "sound seek all reports no sounds when idle");

    // Start two distinct voices.
    check(runtime.executeConsoleCommand("sound play all_alpha 0 0 5 1 0", &msg),
          "play all_alpha");
    check(runtime.executeConsoleCommand("sound play all_beta 0 0 8 1 0", &msg),
          "play all_beta");

    check(runtime.executeConsoleCommand("sound rate all 1.5", &msg) &&
              msg.find("2 voice(s) rate=1.50") != std::string::npos,
          "sound rate all updates both voices");
    check(runtime.executeConsoleCommand("sound gain all 0.5", &msg) &&
              msg.find("2 voice(s) gain=0.50") != std::string::npos,
          "sound gain all updates both voices");
    check(runtime.executeConsoleCommand("sound loop all on", &msg) &&
              msg.find("2 voice(s) loop=1") != std::string::npos,
          "sound loop all updates both voices");
    check(runtime.executeConsoleCommand("sound pos all 3 4 5", &msg) &&
              msg.find("2 voice(s) (3.00,4.00,5.00)") != std::string::npos,
          "sound pos all updates both voices");
    check(runtime.executeConsoleCommand("sound range all 2 60 1.25", &msg) &&
              msg.find("2 voice(s) min=2.00 max=60.00 rolloff=1.25") != std::string::npos,
          "sound range all updates both voices");
    check(runtime.executeConsoleCommand("sound seek all 1.25", &msg) &&
              msg.find("2 voice(s) pos=1.25s") != std::string::npos,
          "sound seek all updates both voices");

    const auto snaps = mixer.activeVoiceSnapshots();
    check(snaps.size() == 2, "two active snapshots present");
    for (const auto& s : snaps) {
        check(s.playbackRate > 1.49f && s.playbackRate < 1.51f, "rate applied to voice");
        check(s.baseGain > 0.49f && s.baseGain < 0.51f, "gain applied to voice");
        check(s.loop, "loop applied to voice");
        check(s.position.x == 3.0f && s.position.y == 4.0f && s.position.z == 5.0f,
              "position applied to voice");
        check(s.minDistance == 2.0f && s.maxDistance == 60.0f && s.rolloffFactor == 1.25f,
              "range applied to voice");
        check(s.frameCursor > 1200.0 && s.frameCursor < 1300.0, "seek applied to voice");
    }

    check(runtime.executeConsoleCommand("sound 3d all off", &msg) &&
              msg.find("2 voice(s) 3d=0") != std::string::npos,
          "sound 3d all off updates both voices");
    for (const auto& s : mixer.activeVoiceSnapshots()) {
        check(!s.positional, "3d=0 applied to voice");
    }

    // Invalid range against active voices returns false.
    check(!runtime.executeConsoleCommand("sound range all 50 10", &msg),
          "sound range all rejects invalid min>=max");

    check(runtime.executeConsoleCommand("sound stop all", &msg),
          "sound stop all succeeds");
    check(mixer.activeVoiceCount() == 0, "sound stop all stops all active voices");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("STOP [id|all|stem]") != std::string::npos &&
              msg.find("RATE <id|all|stem> <rate>") != std::string::npos &&
              msg.find("GAIN <id|all|stem> <gain>") != std::string::npos &&
              msg.find("LOOP <id|all|stem> <on|off>") != std::string::npos &&
              msg.find("POS <id|all|stem> <x> <y> <z>") != std::string::npos &&
              msg.find("3D <id|all|stem> <on|off>") != std::string::npos &&
              msg.find("RANGE <id|all|stem> <min> <max> [rolloff]") != std::string::npos &&
              msg.find("SEEK <id|all|stem> <sec>") != std::string::npos,
          "sound help documents <id|all|stem> across all live voice commands");
}

static void testOutputMuteAndMasterGain() {
    using namespace pp::audio;

    NullAudioBackend nullBackend;
    check(!nullBackend.isMuted(), "NullAudioBackend defaults unmuted");
    nullBackend.setMuted(true);
    check(nullBackend.isMuted(), "NullAudioBackend tracks setMuted(true)");
    nullBackend.setMuted(false);
    check(!nullBackend.isMuted(), "NullAudioBackend tracks setMuted(false)");

    WasapiAudioBackend wasapi;
    check(!wasapi.isMuted(), "WasapiAudioBackend defaults unmuted");
    wasapi.setMuted(true);
    check(wasapi.isMuted(), "WasapiAudioBackend forwards setMuted(true)");
    wasapi.setMuted(false);
    check(!wasapi.isMuted(), "WasapiAudioBackend forwards setMuted(false)");

    AudioClip clip;
    clip.stem = "mute_tone";
    clip.sampleRate = 1000;
    clip.pcm.assign(1000, 16000);

    SoftwareAudioMixer mixer(1000);
    mixer.setMasterGain(0.75f);
    check(!mixer.isMuted(), "SoftwareAudioMixer defaults unmuted");

    SpatialSoundParams p;
    p.positional = false;
    p.baseGain = 1.0f;
    p.loop = true;
    const VoiceHandle h = mixer.play(clip, p);
    check(h != kInvalidVoice, "mute test voice started");

    std::vector<float> buf;
    mixer.setMuted(true);
    check(mixer.isMuted(), "mixer reports muted");
    check(near(mixer.masterGain(), 0.75f), "mute preserves masterGain()");

    mixer.mixFloat(100, buf);
    bool allZero = true;
    for (float s : buf) {
        if (s != 0.0f) {
            allZero = false;
            break;
        }
    }
    check(allZero, "muted mixFloat outputs silence");
    const auto afterMuted = mixer.activeVoiceSnapshots();
    check(afterMuted.size() == 1 && near(static_cast<float>(afterMuted[0].frameCursor), 100.0f),
          "muted mixFloat keeps active voice advancing");

    mixer.setMuted(false);
    mixer.mixFloat(50, buf);
    check(!buf.empty() && buf[0] > 0.1f, "unmuted mixFloat restores non-zero signal");

    SoundRuntime runtime(mixer);
    std::string msg;
    check(runtime.executeConsoleCommand("sound master", &msg) &&
              msg.find("0.75") != std::string::npos,
          "sound master reports current gain");
    check(runtime.executeConsoleCommand("sound master 0.5", &msg) &&
              near(mixer.masterGain(), 0.5f) &&
              msg.find("0.50") != std::string::npos,
          "sound master sets gain");
    check(!runtime.executeConsoleCommand("sound master -1", &msg),
          "sound master rejects negative gain");
    check(!runtime.executeConsoleCommand("sound master nope", &msg),
          "sound master rejects non-numeric gain");

    check(runtime.executeConsoleCommand("sound mute", &msg) &&
              mixer.isMuted() && msg.find("Output mute on") != std::string::npos,
          "sound mute toggles on");
    check(runtime.executeConsoleCommand("sound master", &msg) &&
              msg.find("[muted]") != std::string::npos,
          "sound master notes muted state");
    check(runtime.executeConsoleCommand("sound mute off", &msg) &&
              !mixer.isMuted() && msg.find("Output mute off") != std::string::npos,
          "sound mute off unmutes");
    check(runtime.executeConsoleCommand("sound mute on", &msg) && mixer.isMuted(),
          "sound mute on mutes");
    check(runtime.executeConsoleCommand("sound mute toggle", &msg) && !mixer.isMuted(),
          "sound mute toggle unmutes");
    check(!runtime.executeConsoleCommand("sound mute maybe", &msg),
          "sound mute rejects invalid token");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds");
    check(msg.find("MUTE [on|off|toggle]") != std::string::npos &&
              msg.find("MASTER [gain]") != std::string::npos,
          "sound help documents MUTE and MASTER");
}

static void testOutputMetering() {
    pp::audio::NullAudioBackend nullBackend;
    const pp::audio::OutputMeterSnapshot nullMeter = nullBackend.outputMeter();
    check(nullMeter.mixedFrames == 0 && nullMeter.clippedSamples == 0 &&
              nullMeter.peakLeft == 0.0f && nullMeter.peakRight == 0.0f,
          "NullAudioBackend meter defaults to zero");
    nullBackend.resetOutputMeter();

    pp::audio::WasapiAudioBackend wasapi;
    const pp::audio::OutputMeterSnapshot wasapiMeter = wasapi.outputMeter();
    check(wasapiMeter.mixedFrames == 0 && wasapiMeter.clippedSamples == 0,
          "WasapiAudioBackend meter defaults to zero");
    wasapi.resetOutputMeter();

    pp::audio::SoftwareAudioMixer mixer(44100);
    pp::audio::AudioClip tone{};
    tone.stem = "meter_tone";
    tone.sampleRate = 44100;
    tone.pcm.assign(1024, 16384); // ~0.5 full scale

    pp::audio::SpatialSoundParams params{};
    params.positional = false;
    params.loop = true;
    params.baseGain = 1.0f;

    const pp::audio::VoiceHandle v = mixer.play(tone, params);
    check(v != pp::audio::kInvalidVoice, "meter voice starts");

    std::vector<float> buf;
    mixer.mixFloat(128, buf);
    const pp::audio::OutputMeterSnapshot m1 = mixer.outputMeter();
    check(m1.mixedFrames == 128, "meter counts mixed frames");
    check(m1.clippedSamples == 0, "meter reports zero clips for normal signal");
    check(m1.peakLeft > 0.3f && m1.peakRight > 0.3f, "meter tracks L/R peaks");
    check(m1.rmsLeft > 0.3f && m1.rmsRight > 0.3f, "meter tracks block L/R RMS");

    // Muted block advances frame count and reports zero block RMS while holding peak.
    mixer.setMuted(true);
    mixer.mixFloat(64, buf);
    const pp::audio::OutputMeterSnapshot mMuted = mixer.outputMeter();
    check(mMuted.mixedFrames == 192, "muted block still advances mixedFrames");
    check(mMuted.rmsLeft == 0.0f && mMuted.rmsRight == 0.0f,
          "muted block reports zero block RMS");
    check(mMuted.peakLeft == m1.peakLeft && mMuted.peakRight == m1.peakRight,
          "muted block preserves held peaks");
    mixer.setMuted(false);

    // Overdrive master gain to verify clip counting and output clamping.
    mixer.setMasterGain(4.0f);
    mixer.mixFloat(32, buf);
    const pp::audio::OutputMeterSnapshot mClip = mixer.outputMeter();
    check(mClip.mixedFrames == 224, "clipped block advances mixedFrames");
    check(mClip.clippedSamples > 0, "meter counts clipped samples when |s|>1");
    check(mClip.peakLeft <= 1.0f && mClip.peakRight <= 1.0f,
          "meter peak reflects clamped output");

    pp::audio::SoundRuntime runtime(mixer);
    std::string msg;
    check(runtime.executeConsoleCommand("sound meter", &msg),
          "sound meter command succeeds");
    check(msg.find("Output meter peak=") != std::string::npos &&
              msg.find("frames=224") != std::string::npos &&
              msg.find("clipped=") != std::string::npos,
          "sound meter reports peak/rms/frames/clipped");
    check(!runtime.executeConsoleCommand("sound meter bogus", &msg),
          "sound meter rejects invalid argument");
    check(runtime.executeConsoleCommand("sound meter reset", &msg) &&
              msg.find("reset") != std::string::npos,
          "sound meter reset succeeds");

    const pp::audio::OutputMeterSnapshot mReset = mixer.outputMeter();
    check(mReset.mixedFrames == 0 && mReset.clippedSamples == 0 &&
              mReset.peakLeft == 0.0f && mReset.peakRight == 0.0f &&
              mReset.rmsLeft == 0.0f && mReset.rmsRight == 0.0f,
          "sound meter reset clears all telemetry");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds for meter");
    check(msg.find("METER [reset]") != std::string::npos,
          "sound help documents METER");
}

static void testOutputLimiter() {
    check(std::string(pp::audio::outputLimiterModeName(pp::audio::OutputLimiterMode::HardClip)) == "hard",
          "outputLimiterModeName(HardClip) is hard");
    check(std::string(pp::audio::outputLimiterModeName(pp::audio::OutputLimiterMode::SoftClip)) == "soft",
          "outputLimiterModeName(SoftClip) is soft");

    pp::audio::NullAudioBackend nullBackend;
    check(nullBackend.limiterMode() == pp::audio::OutputLimiterMode::HardClip,
          "NullAudioBackend defaults to HardClip");
    nullBackend.setLimiterMode(pp::audio::OutputLimiterMode::SoftClip);
    check(nullBackend.limiterMode() == pp::audio::OutputLimiterMode::SoftClip,
          "NullAudioBackend stores SoftClip");

    pp::audio::WasapiAudioBackend wasapi;
    check(wasapi.limiterMode() == pp::audio::OutputLimiterMode::HardClip,
          "WasapiAudioBackend defaults to HardClip");
    wasapi.setLimiterMode(pp::audio::OutputLimiterMode::SoftClip);
    check(wasapi.limiterMode() == pp::audio::OutputLimiterMode::SoftClip,
          "WasapiAudioBackend forwards limiter mode");

    pp::audio::AudioClip clip;
    clip.stem = "limiter_tone";
    clip.sampleRate = 44100;
    clip.pcm.assign(128, 32767); // ~1.0f DC

    // HardClip vs SoftClip on overdriven signal (masterGain = 2.0 -> pre-limit ~1.414f per channel)
    pp::audio::SoftwareAudioMixer hardMixer(44100);
    hardMixer.setMasterGain(2.0f);
    pp::audio::SpatialSoundParams params{};
    params.positional = false;
    params.baseGain = 1.0f;
    params.loop = true;
    hardMixer.play(clip, params);
    std::vector<float> hardOut;
    hardMixer.mixFloat(16, hardOut);
    check(hardOut[0] == 1.0f && hardOut[1] == 1.0f,
          "HardClip clamps overdriven signal strictly to 1.0f");
    check(hardMixer.outputMeter().clippedSamples == 32,
          "HardClip records all pre-limit overdriven samples");

    pp::audio::SoftwareAudioMixer softMixer(44100);
    softMixer.setLimiterMode(pp::audio::OutputLimiterMode::SoftClip);
    softMixer.setMasterGain(2.0f);
    softMixer.play(clip, params);
    std::vector<float> softOut;
    softMixer.mixFloat(16, softOut);
    const float expectedSoft = std::tanh(hardMixer.masterGain() * (32767.0f / 32768.0f));
    check(softOut[0] < 1.0f && softOut[0] > 0.9f &&
              std::fabs(softOut[0] - expectedSoft) < 0.01f,
          "SoftClip applies smooth tanh saturation strictly below 1.0f");
    check(softMixer.outputMeter().clippedSamples == 32,
          "SoftClip still counts pre-limit overdriven samples");
    check(softMixer.outputMeter().peakLeft < 1.0f,
          "SoftClip peak remains strictly below 1.0f");

    // Silent block yields exact 0.0f under SoftClip
    softMixer.stopAll();
    softMixer.mixFloat(8, softOut);
    check(softOut[0] == 0.0f && softOut[1] == 0.0f,
          "SoftClip preserves exact silence");

    // SoundRuntime console commands
    pp::audio::SoftwareAudioMixer cmdMixer(44100);
    pp::audio::SoundRuntime runtime(cmdMixer);
    std::string msg;
    check(runtime.executeConsoleCommand("sound limiter", &msg), "sound limiter query succeeds");
    check(msg == "Output limiter: hard", "sound limiter default reports hard");
    check(runtime.executeConsoleCommand("sound limiter soft", &msg), "sound limiter soft succeeds");
    check(msg == "Output limiter: soft" &&
              cmdMixer.limiterMode() == pp::audio::OutputLimiterMode::SoftClip,
          "sound limiter soft switches mixer to SoftClip");
    check(runtime.executeConsoleCommand("sound limiter toggle", &msg), "sound limiter toggle succeeds");
    check(msg == "Output limiter: hard" &&
              cmdMixer.limiterMode() == pp::audio::OutputLimiterMode::HardClip,
          "sound limiter toggle flips back to HardClip");
    check(runtime.executeConsoleCommand("sound limiter tanh", &msg), "sound limiter tanh alias succeeds");
    check(cmdMixer.limiterMode() == pp::audio::OutputLimiterMode::SoftClip,
          "sound limiter tanh sets SoftClip");
    check(runtime.executeConsoleCommand("sound limiter clip", &msg), "sound limiter clip alias succeeds");
    check(cmdMixer.limiterMode() == pp::audio::OutputLimiterMode::HardClip,
          "sound limiter clip sets HardClip");
    check(!runtime.executeConsoleCommand("sound limiter bogus", &msg),
          "sound limiter invalid arg returns false");
    check(msg.find("Usage: sound limiter") != std::string::npos,
          "sound limiter invalid arg prints usage");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds for limiter");
    check(msg.find("LIMITER [hard|soft|clip|tanh|toggle]") != std::string::npos,
          "sound help documents LIMITER");
}

static void testOutputBalanceAndMono() {
    // 1. NullAudioBackend defaults, clamping, non-finite rejection, and mono toggle.
    pp::audio::NullAudioBackend nullBackend(44100);
    check(nullBackend.outputBalance() == 0.0f && !nullBackend.isOutputMono(),
          "NullAudioBackend defaults to center stereo");
    nullBackend.setOutputBalance(-2.5f);
    check(near(nullBackend.outputBalance(), -1.0f),
          "NullAudioBackend clamps balance below -1.0 to -1.0");
    nullBackend.setOutputBalance(3.0f);
    check(near(nullBackend.outputBalance(), 1.0f),
          "NullAudioBackend clamps balance above +1.0 to +1.0");
    nullBackend.setOutputBalance(std::numeric_limits<float>::quiet_NaN());
    check(near(nullBackend.outputBalance(), 1.0f),
          "NullAudioBackend ignores NaN balance");
    nullBackend.setOutputBalance(std::numeric_limits<float>::infinity());
    check(near(nullBackend.outputBalance(), 1.0f),
          "NullAudioBackend ignores Inf balance");
    nullBackend.setOutputMono(true);
    check(nullBackend.isOutputMono(), "NullAudioBackend tracks mono=true");

    // 2. WasapiAudioBackend forwards balance and mono under lock.
    pp::audio::WasapiAudioBackend wasapi(44100);
    check(wasapi.outputBalance() == 0.0f && !wasapi.isOutputMono(),
          "WasapiAudioBackend defaults to center stereo");
    wasapi.setOutputBalance(-0.4f);
    wasapi.setOutputMono(true);
    check(near(wasapi.outputBalance(), -0.4f, 1e-4f) && wasapi.isOutputMono(),
          "WasapiAudioBackend forwards balance and mono");

    // 3. SoftwareAudioMixer stereo balance & mono folddown math.
    pp::audio::AudioClip clip{};
    clip.stem = "bal_tone";
    clip.sampleRate = 44100;
    clip.pcm.assign(256, 16384); // +0.5 constant DC sample

    pp::audio::SpatialSoundParams params{};
    params.positional = false;
    params.loop = true;
    params.baseGain = 1.0f;

    auto mixOnce = [&](float balance, bool mono, bool positionalRight) {
        pp::audio::SoftwareAudioMixer m(44100);
        m.setOutputBalance(balance);
        m.setOutputMono(mono);
        pp::audio::SpatialSoundParams p = params;
        if (positionalRight) {
            p.positional = true;
            p.position = {10.0f, 0.0f, 0.0f};
            p.minDistance = 10.0f;
            p.maxDistance = 100.0f;
        }
        m.play(clip, p);
        std::vector<float> buf;
        m.mixFloat(16, buf);
        return std::pair<float, float>{buf[0], buf[1]};
    };

    const auto center = mixOnce(0.0f, false, false);
    check(near(center.first, 0.5f, 1e-3f) && near(center.second, 0.5f, 1e-3f),
          "center balance preserves unity L and R");

    const auto fullLeft = mixOnce(-1.0f, false, false);
    check(near(fullLeft.first, 0.5f, 1e-3f) && near(fullLeft.second, 0.0f, 1e-5f),
          "balance -1.0 keeps L and silences R");

    const auto fullRight = mixOnce(1.0f, false, false);
    check(near(fullRight.first, 0.0f, 1e-5f) && near(fullRight.second, 0.5f, 1e-3f),
          "balance +1.0 silences L and keeps R");

    const auto halfRight = mixOnce(0.5f, false, false);
    check(near(halfRight.first, 0.25f, 1e-3f) && near(halfRight.second, 0.5f, 1e-3f),
          "balance +0.5 halves L and keeps R at unity");

    const auto hardRightStereo = mixOnce(0.0f, false, true);
    const auto hardRightMono = mixOnce(0.0f, true, true);
    const float expectedMid = 0.5f * (hardRightStereo.first + hardRightStereo.second);
    check(hardRightStereo.second > hardRightStereo.first + 0.1f,
          "positional right source is louder in R before mono folddown");
    check(near(hardRightMono.first, expectedMid, 1e-4f) &&
              near(hardRightMono.second, expectedMid, 1e-4f),
          "mono folddown sets L=R=0.5*(L+R)");

    const auto monoPannedLeft = mixOnce(-1.0f, true, true);
    check(near(monoPannedLeft.first, expectedMid, 1e-4f) &&
              near(monoPannedLeft.second, 0.0f, 1e-5f),
          "mono folddown applies before stereo balance");

    // 4. SoundRuntime console commands.
    pp::audio::SoftwareAudioMixer cmdMixer(44100);
    pp::audio::SoundRuntime runtime(cmdMixer);
    std::string msg;
    check(runtime.executeConsoleCommand("sound balance", &msg), "sound balance query succeeds");
    check(msg == "Output balance: 0.00", "sound balance query reports 0.00");
    check(runtime.executeConsoleCommand("sound balance -0.5", &msg), "sound balance -0.5 succeeds");
    check(msg == "Output balance: -0.50" && near(cmdMixer.outputBalance(), -0.5f, 1e-4f),
          "sound balance -0.5 updates mixer");
    check(runtime.executeConsoleCommand("sound balance center", &msg), "sound balance center succeeds");
    check(msg == "Output balance: 0.00" && cmdMixer.outputBalance() == 0.0f,
          "sound balance center resets to 0.00");
    check(!runtime.executeConsoleCommand("sound balance 2.0", &msg),
          "sound balance out-of-range returns false");
    check(msg.find("Usage: sound balance") != std::string::npos,
          "sound balance out-of-range prints usage");
    check(!runtime.executeConsoleCommand("sound balance bogus", &msg),
          "sound balance invalid arg returns false");

    check(runtime.executeConsoleCommand("sound mono", &msg), "sound mono query succeeds");
    check(msg == "Output mono: off", "sound mono query reports off");
    check(runtime.executeConsoleCommand("sound mono on", &msg), "sound mono on succeeds");
    check(msg == "Output mono: on" && cmdMixer.isOutputMono(), "sound mono on enables mono");
    check(runtime.executeConsoleCommand("sound mono toggle", &msg), "sound mono toggle succeeds");
    check(msg == "Output mono: off" && !cmdMixer.isOutputMono(), "sound mono toggle disables mono");
    check(!runtime.executeConsoleCommand("sound mono bogus", &msg),
          "sound mono invalid arg returns false");
    check(msg.find("Usage: sound mono") != std::string::npos,
          "sound mono invalid arg prints usage");

    msg.clear();
    check(runtime.executeConsoleCommand("sound help", &msg), "sound help succeeds for balance/mono");
    check(msg.find("BALANCE [center|-1.0..1.0]") != std::string::npos &&
              msg.find("MONO [on|off|toggle]") != std::string::npos,
          "sound help documents BALANCE and MONO");
}

void testDinoSoundAttenuationAndCullParity() {
    using namespace pp::audio;
    // Constants from original binary disassembly (0x004C009A..0x004C0144, 0x004C48A4, 0x004C5A0C).
    check(near(kSoundDefaultMinDistance, 50.0f), "default min distance == 50.0f (0x004C00BB)");
    check(near(kSoundDefaultMaxDistance, 400.0f), "default max distance == 400.0f (0x004C00C2)");
    check(near(kSoundAttenuationHalfSlope, 0.5f), "attenuation half slope == 0.5f (0x005C18F0)");
    check(kDsbcaps3DBuffer == 0x200B2u, "3D DSBCAPS == 0x200B2 (0x004C48DB)");
    check(kDsbcaps2DBuffer == 0x000E2u, "2D DSBCAPS == 0x000E2 (0x004C4A45)");

    // Millibel attenuation curve checks.
    check(computeDinoSoundMillibels(0.0f) == 0, "d=0 -> 0 mB");
    check(computeDinoSoundMillibels(50.0f) == 0, "d=minDistance(50) -> 0 mB");
    check(computeDinoSoundMillibels(225.0f) == -2500, "d=midpoint(225) -> -2500 mB");
    check(computeDinoSoundMillibels(400.0f) == -5000, "d=maxDistance(400) -> -5000 mB");
    check(computeDinoSoundMillibels(400.01f) == -10000, "d>maxDistance -> -10000 mB");
    check(computeDinoSoundMillibels(kSoundMaxDistance10000) == -10000, "fallback 10000 -> -10000 mB");
    check(computeDinoSoundMillibels(std::numeric_limits<float>::quiet_NaN()) == -10000,
          "NaN distance -> -10000 mB");

    // Cull threshold checks (0x004C5A0C: distance >= 400.0f).
    check(!shouldCull3DSoundAtDistance(0.0f), "d=0 not culled");
    check(!shouldCull3DSoundAtDistance(399.99f), "d=399.99 not culled");
    check(shouldCull3DSoundAtDistance(400.0f), "d=400.0 culled");
    check(shouldCull3DSoundAtDistance(kSoundMaxDistance10000), "fallback 10000 culled");
    check(shouldCull3DSoundAtDistance(std::numeric_limits<float>::infinity()), "inf culled");

    // computeSpatialGains with AttenuationModel::DinoLinearMillibel.
    ListenerState listener;
    listener.position = {0.0f, 0.0f, 0.0f};
    listener.forward = {0.0f, 0.0f, 1.0f};
    listener.right = {1.0f, 0.0f, 0.0f};
    listener.up = {0.0f, 1.0f, 0.0f};

    SpatialSoundParams p;
    p.minDistance = kSoundDefaultMinDistance;
    p.maxDistance = kSoundDefaultMaxDistance;
    p.attenuationModel = AttenuationModel::DinoLinearMillibel;

    p.position = {0.0f, 0.0f, 25.0f};
    auto gNear = computeSpatialGains(listener, p);
    check(near(gNear.attenuation, 1.0f), "DinoLinearMillibel near == 1.0");

    p.position = {0.0f, 0.0f, 225.0f};
    auto gMid = computeSpatialGains(listener, p);
    check(near(gMid.attenuation, millibelsToLinear(-2500), 1e-4f),
          "DinoLinearMillibel midpoint == millibelsToLinear(-2500)");

    p.position = {0.0f, 0.0f, 400.0f};
    auto gEdge = computeSpatialGains(listener, p);
    check(near(gEdge.attenuation, millibelsToLinear(-5000), 1e-4f),
          "DinoLinearMillibel edge(400) == millibelsToLinear(-5000)");

    p.position = {0.0f, 0.0f, 401.0f};
    auto gFar = computeSpatialGains(listener, p);
    check(near(gFar.attenuation, 0.0f), "DinoLinearMillibel beyond maxDistance == 0.0");

    check(std::string(attenuationModelName(AttenuationModel::InverseClamped)) == "inverse",
          "attenuationModelName(InverseClamped) == inverse");
    check(std::string(attenuationModelName(AttenuationModel::DinoLinearMillibel)) == "dino",
          "attenuationModelName(DinoLinearMillibel) == dino");

    // SoundRuntime console commands and runtime wiring for atten / cull3d.
    SoftwareAudioMixer rtMixer;
    SoundRuntime rt(rtMixer);
    AudioClip clip = makeConstClip("dino_atten_clip", 22050, 2205, 16384);
    rt.bank().addClip(clip);

    std::string msg;
    check(rt.executeConsoleCommand("sound atten", &msg) && msg == "Attenuation model: inverse",
          "sound atten defaults to inverse");
    check(rt.executeConsoleCommand("sound atten dino", &msg) &&
              msg == "Attenuation model: dino" &&
              rt.attenuationModel() == AttenuationModel::DinoLinearMillibel,
          "sound atten dino switches runtime model");
    check(rt.executeConsoleCommand("sound probe dino_atten_clip 225", &msg) &&
              msg.find("mB=-2500") != std::string::npos &&
              msg.find("model=dino") != std::string::npos &&
              msg.find("culled=0") != std::string::npos,
          "sound probe uses DinoLinearMillibel curve and reports model/culled");
    check(rt.executeConsoleCommand("sound probe dino_atten_clip 400", &msg) &&
              msg.find("mB=-5000") != std::string::npos &&
              msg.find("culled=1") != std::string::npos,
          "sound probe reports culled=1 at exact 400.0 boundary");
    check(rt.executeConsoleCommand("sound atten toggle", &msg) &&
              msg == "Attenuation model: inverse" &&
              rt.attenuationModel() == AttenuationModel::InverseClamped,
          "sound atten toggle switches back to inverse");
    check(!rt.executeConsoleCommand("sound atten bogus", &msg) &&
              msg.find("Usage: sound atten") != std::string::npos,
          "sound atten rejects unknown mode");

    check(rt.executeConsoleCommand("sound cull3d", &msg) && msg == "3D cull at 400: off",
          "sound cull3d defaults to off");
    check(rt.executeConsoleCommand("sound cull3d on", &msg) &&
              msg == "3D cull at 400: on" && rt.cull3DAt400(),
          "sound cull3d on enables cull");

    // playCueById respects cull3d at >= 400.0f while allowing < 400.0f.
    SpatialSoundParams farPlay{};
    farPlay.position = {0.0f, 0.0f, 400.0f};
    farPlay.minDistance = 50.0f;
    farPlay.maxDistance = 1000.0f;
    farPlay.positional = true;
    auto culledRes = rt.playCueById("dino_atten_clip", farPlay, &msg);
    check(!culledRes.ok() && msg.find("culled") != std::string::npos,
          "playCueById culls positional sound at distance 400.0 when cull3d is on");
    check(rt.stats().culledSounds == 1, "playCueById increments culledSounds");

    // playDinoCueAt and playProjectileImpactAt also respect cull3d.
    auto culledDino = rt.playDinoCueAt("trex", DinoCueKind::Vocal, farPlay);
    check(!culledDino.ok() && rt.stats().culledSounds == 2,
          "playDinoCueAt culls at distance 400.0 and increments culledSounds");
    auto culledProj = rt.playProjectileImpactAt("rifle", "dirt", farPlay);
    check(!culledProj.ok() && rt.stats().culledSounds == 3,
          "playProjectileImpactAt culls at distance 400.0 and increments culledSounds");

    SpatialSoundParams nearPlay = farPlay;
    nearPlay.position = {0.0f, 0.0f, 399.0f};
    auto nearRes = rt.playCueById("dino_atten_clip", nearPlay, &msg);
    check(nearRes.ok(), "playCueById allows positional sound at distance 399.0");

    // updateEmitters respects cull3d even when emitter maxDistance > 400.0f.
    rt.stopAllSounds();
    AmbientEmitter em{};
    em.id = "far_dino_em";
    em.cueOrStem = "dino_atten_clip";
    em.params.position = {0.0f, 0.0f, 450.0f};
    em.params.minDistance = 50.0f;
    em.params.maxDistance = 1000.0f;
    em.params.loop = true;
    em.params.positional = true;
    rt.addEmitter(em);
    pp::hud::HudSnapshot snap{};
    snap.viewerX = 0.0f;
    snap.viewerZ = 0.0f;
    rt.update(snap, 0.016);
    check(rt.stats().activeEmitters == 0,
          "updateEmitters culls emitter at distance 450 when cull3d is on");

    check(rt.executeConsoleCommand("sound cull3d toggle", &msg) &&
              msg == "3D cull at 400: off" && !rt.cull3DAt400(),
          "sound cull3d toggle disables cull");
    rt.update(snap, 0.016);
    check(rt.stats().activeEmitters == 1,
          "updateEmitters resumes emitter at distance 450 when cull3d is off");

    // Re-enabling cull3d stops the live far emitter and increments culledSounds.
    check(rt.executeConsoleCommand("sound cull3d on", &msg),
          "sound cull3d on re-enables cull");
    rt.update(snap, 0.016);
    check(rt.stats().activeEmitters == 0 && rt.stats().culledSounds == 4,
          "updateEmitters stops live emitter beyond 400 and increments culledSounds");

    // formatSoundStatus reports atten, cull3d, cull_ev, muted, mono, bal, lim.
    check(rt.executeConsoleCommand("sound show", &msg) &&
              msg.find("atten=inverse") != std::string::npos &&
              msg.find("cull3d=1") != std::string::npos &&
              msg.find("cull_ev=4") != std::string::npos &&
              msg.find("muted=0") != std::string::npos &&
              msg.find("mono=0") != std::string::npos &&
              msg.find("bal=0.0") != std::string::npos &&
              msg.find("lim=hard") != std::string::npos,
          "sound show reports attenuation, cull3d, culled count, and output controls");

    check(rt.executeConsoleCommand("sound cull3d off", &msg),
          "sound cull3d off disables cull");
    check(!rt.executeConsoleCommand("sound cull3d maybe", &msg) &&
              msg.find("Usage: sound cull3d") != std::string::npos,
          "sound cull3d rejects invalid boolean token");
}

void testPlayerDamageHurtDeathParity() {
    using namespace pp::audio;

    // SPlayer::vtable[35] (0x004B687E): dead states are {7, 8, 9}.
    check(!isPlayerDeadState(0) && !isPlayerDeadState(4) && !isPlayerDeadState(6),
          "isPlayerDeadState false for non-dead states");
    check(isPlayerDeadState(7) && isPlayerDeadState(8) && isPlayerDeadState(9),
          "isPlayerDeadState true for states 7, 8, 9");

    // SPlayer::vtable[36] (0x004B68D0): hurt states {4, 5, 6} require active equipment.
    check(!isPlayerHurtState(4, false) && !isPlayerHurtState(5, false) && !isPlayerHurtState(6, false),
          "isPlayerHurtState false without active equipment");
    check(isPlayerHurtState(4, true) && isPlayerHurtState(5, true) && isPlayerHurtState(6, true),
          "isPlayerHurtState true for states 4, 5, 6 with active equipment");
    check(!isPlayerHurtState(1, true) && !isPlayerHurtState(7, true),
          "isPlayerHurtState false for non-hurt states");

    // SPlayer::vtable[27] (0x004B5FE6): invulnerable skips damage.
    const auto invuln = evaluatePlayerProjectileDamage(1.0f, 1, true, 1000.0f, 0);
    check(!invuln.applied && near(invuln.newHealth, 1.0f) && !invuln.triggeredDeath,
          "vtable[27] invulnerable skips damage");

    // Normal projectile damage divides by 2000.0f (0x005C1FC4).
    const auto normalHit = evaluatePlayerProjectileDamage(1.0f, 1, false, 500.0f, 0);
    check(normalHit.applied && near(normalHit.normalizedDamage, 0.25f) &&
              near(normalHit.newHealth, 0.75f) && !normalHit.halvedAndStunned &&
              !normalHit.triggeredDeath,
          "vtable[27] divides raw damage by 2000.0f");

    // Damage type 3 halves damage and sets stun timer 30.0f ([this+0x248]).
    const auto stunHit = evaluatePlayerProjectileDamage(1.0f, 1, false, 1000.0f, 3);
    check(stunHit.applied && stunHit.halvedAndStunned && near(stunHit.stunTimerSec, 30.0f) &&
              near(stunHit.normalizedDamage, 0.25f) && near(stunHit.newHealth, 0.75f),
          "vtable[27] damageType==3 halves damage and sets 30s stun timer");

    // Lethal hit triggers death only if not already dead (<= 0.0f or NaN per 0x004B60BA..0x004B60C5).
    const auto exactZeroHit = evaluatePlayerProjectileDamage(0.25f, 1, false, 500.0f, 0);
    check(exactZeroHit.triggeredDeath && near(exactZeroHit.newHealth, 0.0f),
          "vtable[27] exact 0.0f health triggers death when alive");
    const auto lethalHit = evaluatePlayerProjectileDamage(0.2f, 1, false, 600.0f, 0);
    check(lethalHit.triggeredDeath && lethalHit.newHealth <= 0.0f,
          "vtable[27] lethal hit triggers death when alive");
    const auto nanHit = evaluatePlayerProjectileDamage(
        0.5f, 1, false, std::numeric_limits<float>::quiet_NaN(), 0);
    check(nanHit.applied && nanHit.triggeredDeath && std::isnan(nanHit.newHealth),
          "vtable[27] NaN health triggers death matching fcomp/test ah,0x41/je");
    const auto overkill = evaluatePlayerProjectileDamage(0.2f, 7, false, 600.0f, 0);
    check(!overkill.triggeredDeath,
          "vtable[27] lethal hit does not re-trigger death when already dead");

    // SPlayer::vtable[37] (0x004B669C): strict-`>` hurt thresholds 0.5 / 0.25, flash params, pain slots 11..13.
    const auto hurtDead = planPlayerHurtReaction(0.1f, 8, true, 0);
    check(!hurtDead.applied, "vtable[37] ignores hurt when dead");

    const auto hurtHigh = planPlayerHurtReaction(0.51f, 1, true, 0);
    check(hurtHigh.applied && hurtHigh.state == PlayerAnimState::HurtHigh &&
              hurtHigh.triggerFlashAndPain &&
              hurtHigh.painSlot == PlayerSoundSlot::Pain1 &&
              hurtHigh.cueId == kPlayerCuePain &&
              near(hurtHigh.flash.durationOrScale, 1.125f) &&
              near(hurtHigh.flash.r, 1.0f) &&
              near(hurtHigh.flash.g, 0.0f) &&
              near(hurtHigh.flash.b, 0.0f) &&
              near(hurtHigh.flash.alpha, 0.8f),
          "vtable[37] health>0.5 selects HurtHigh, flash (1.125,1,0,0,0.8), and pain slot 11");

    const auto hurtAtHigh = planPlayerHurtReaction(0.5f, 1, true, 1);
    check(hurtAtHigh.applied && hurtAtHigh.state == PlayerAnimState::HurtMid &&
              hurtAtHigh.painSlot == PlayerSoundSlot::Pain2,
          "vtable[37] health==0.5 selects HurtMid (strict >) and pain slot 12");

    const auto hurtMid = planPlayerHurtReaction(0.26f, 1, true, 1);
    check(hurtMid.applied && hurtMid.state == PlayerAnimState::HurtMid &&
              hurtMid.painSlot == PlayerSoundSlot::Pain2,
          "vtable[37] health>0.25 selects HurtMid and pain slot 12");

    const auto hurtAtLow = planPlayerHurtReaction(0.25f, 1, true, -1);
    check(hurtAtLow.applied && hurtAtLow.state == PlayerAnimState::HurtLow &&
              hurtAtLow.painSlot == PlayerSoundSlot::Pain3,
          "vtable[37] health==0.25 selects HurtLow (strict >) and wraps negative rand to pain slot 13");

    const auto hurtLow = planPlayerHurtReaction(0.24f, 1, true, -1);
    check(hurtLow.applied && hurtLow.state == PlayerAnimState::HurtLow &&
              hurtLow.painSlot == PlayerSoundSlot::Pain3,
          "vtable[37] health<0.25 selects HurtLow and wraps negative rand to pain slot 13");

    const auto hurtNan = planPlayerHurtReaction(std::numeric_limits<float>::quiet_NaN(), 1, true, 0);
    check(hurtNan.applied && hurtNan.state == PlayerAnimState::HurtLow,
          "vtable[37] NaN health falls through test ah,0x41 to HurtLow");

    const auto alreadyHurt = planPlayerHurtReaction(0.1f, 5, true, 0);
    check(alreadyHurt.applied && alreadyHurt.state == PlayerAnimState::HurtLow &&
              !alreadyHurt.triggerFlashAndPain,
          "vtable[37] suppresses flash and pain sound when already in hurt state with active equipment");

    // SPlayer::vtable[40] (0x004B6173): death states 7/8/9 and sound slot order.
    const auto dieAlready = planPlayerDeathReaction(9, 1);
    check(!dieAlready.applied, "vtable[40] ignores death when already dead");

    const auto dieDefault = planPlayerDeathReaction(1, 0);
    check(dieDefault.applied && dieDefault.state == PlayerAnimState::DieDefault &&
              dieDefault.clearActiveTimer &&
              dieDefault.soundSlots.size() == 1 &&
              dieDefault.soundSlots[0] == PlayerSoundSlot::Death &&
              dieDefault.cueIds[0] == kPlayerCueDeath,
          "vtable[40] default attacker selects DieDefault and slot 9");

    const auto dieMaul = planPlayerDeathReaction(1, 1);
    check(dieMaul.applied && dieMaul.state == PlayerAnimState::DieMaul &&
              dieMaul.clearActiveTimer &&
              dieMaul.soundSlots.size() == 2 &&
              dieMaul.soundSlots[0] == PlayerSoundSlot::BoneCrunch &&
              dieMaul.soundSlots[1] == PlayerSoundSlot::Death &&
              dieMaul.cueIds[0] == kPlayerCueBoneCrunch &&
              dieMaul.cueIds[1] == kPlayerCueDeath,
          "vtable[40] attacker==1 selects DieMaul, plays bone crunch (10) then death (9)");

    const auto dieOther = planPlayerDeathReaction(1, 2);
    check(dieOther.applied && dieOther.state == PlayerAnimState::DieOther &&
              dieOther.soundSlots.size() == 1 &&
              dieOther.soundSlots[0] == PlayerSoundSlot::Death,
          "vtable[40] attacker==2 selects DieOther and slot 9");

    // Dispatch slot sequence through SoftwareAudioMixer + AudioCueTable.
    AudioBank bank;
    bank.addClip(makeConstClip("bone-crunch", 22050, 2205, 16384));
    bank.addClip(makeConstClip("player-death", 22050, 2205, 12000));
    bank.addClip(makeConstClip("player-pain01", 22050, 2205, 20000));
    AudioCueTable cues;
    cues.bind(kPlayerCueBoneCrunch, "bone-crunch");
    cues.bind(kPlayerCueDeath, "player-death");
    cues.bind(kPlayerCuePain, "player-pain01");

    SoftwareAudioMixer mixer;
    ListenerState listener{};
    const auto dispatched = dispatchPlayerSoundSlots(mixer, bank, cues, dieMaul.soundSlots, listener, 0.9f);
    check(dispatched.size() == 2 && dispatched[0].ok() && dispatched[1].ok() &&
              dispatched[0].stem == "bone-crunch" && dispatched[1].stem == "player-death",
          "dispatchPlayerSoundSlots plays BoneCrunch then Death in exact order");
}

void testPlayerPostureAndSessionReactions() {
    using namespace pp::audio;
    using namespace pp::hud;

    // SPlayer::vtable[38]/[39] posture transitions.
    const auto crouchOk = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::Stand), PlayerAnimState::Crouch);
    check(crouchOk.applied && crouchOk.state == PlayerAnimState::Crouch,
          "vtable[39] transitions Stand -> Crouch when alive");

    const auto standOk = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::Crouch), PlayerAnimState::Stand);
    check(standOk.applied && standOk.state == PlayerAnimState::Stand,
          "vtable[38] transitions Crouch -> Stand when alive");

    const auto deadNoOp1 = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::DieDefault), PlayerAnimState::Stand);
    const auto deadNoOp2 = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::DieMaul), PlayerAnimState::Crouch);
    const auto deadNoOp3 = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::DieOther), PlayerAnimState::Stand);
    check(!deadNoOp1.applied && deadNoOp1.state == PlayerAnimState::DieDefault &&
              !deadNoOp2.applied && deadNoOp2.state == PlayerAnimState::DieMaul &&
              !deadNoOp3.applied && deadNoOp3.state == PlayerAnimState::DieOther,
          "vtable[38]/[39] ignore posture requests while dead");

    const auto invalidReq = planPlayerPostureTransition(
        static_cast<int>(PlayerAnimState::Stand), PlayerAnimState::HurtHigh);
    check(!invalidReq.applied && invalidReq.state == PlayerAnimState::Stand,
          "planPlayerPostureTransition rejects non-posture target state");

    // End-to-end AudioHudSession wiring.
    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    auto& rt = session.sound();
    rt.bank().addClip(makeConstClip("bone-crunch", 22050, 2205, 16384));
    rt.bank().addClip(makeConstClip("player-death", 22050, 2205, 12000));
    rt.bank().addClip(makeConstClip("player-pain01", 22050, 2205, 20000));
    rt.bank().addClip(makeConstClip("ws-railgun-loop", 22050, 256, 1000));
    rt.populateDefaultCues();
    rt.cues().bind(kPlayerCueBoneCrunch, "bone-crunch");
    rt.cues().bind(kPlayerCueDeath, "player-death");
    rt.cues().bind(kPlayerCuePain, "player-pain01");

    // Start an active weapon loop so we can confirm death stops it.
    HudSnapshot snap{};
    snap.weapon.name = "Railgun";
    snap.vitals.health = 1.0f;
    snap.areaLimitations.valid = true;
    snap.areaLimitations.soundPct = 50.0f;
    session.step(snap, 0.016);
    check(rt.activeWeaponLoop() != kInvalidVoice,
          "session starts railgun loop before hit tests");

    // Posture request while alive.
    const auto crouchRes = session.requestPlayerPosture(PlayerAnimState::Crouch);
    check(crouchRes.applied && session.playerAnimState() == PlayerAnimState::Crouch,
          "session requestPlayerPosture crouches alive player");

    // Invulnerable hit is ignored.
    const auto invulnHit = session.applyPlayerProjectileHit(
        1.0f, true, 500.0f, 0, true, 0, 0, &snap.areaLimitations);
    check(!invulnHit.damage.applied && invulnHit.soundEvents.empty() &&
              session.stats().playerDamageHits == 0,
          "session ignores projectile hit when invulnerable");

    // Stun hit halves damage, sets 30s stun timer, activates hurt flash, plays pain.
    const auto stunHit = session.applyPlayerProjectileHit(
        1.0f, false, 800.0f, kPlayerStunDamageType, true, 0, 1, &snap.areaLimitations);
    check(stunHit.damage.applied && stunHit.damage.halvedAndStunned &&
              std::fabs(stunHit.damage.newHealth - 0.8f) < 1e-5f &&
              std::fabs(session.playerStunTimerSec() - kPlayerStunTimerSec) < 1e-4f &&
              session.playerAnimState() == PlayerAnimState::HurtHigh &&
              std::fabs(session.playerHurtFlashRemainingSec() - kPlayerHurtFlashDuration) < 1e-4f &&
              stunHit.soundEvents.size() == 1 && stunHit.soundEvents[0].ok() &&
              stunHit.soundEvents[0].stem == "player-pain01",
          "session stun hit halves damage, starts stun/flash timers, and plays pain cue");

    // Already-hurt hit suppresses duplicate flash/pain sound.
    const auto repeatHit = session.applyPlayerProjectileHit(
        0.8f, false, 800.0f, 0, true, 0, 2, &snap.areaLimitations);
    check(repeatHit.damage.applied && repeatHit.hurt.applied &&
              !repeatHit.hurt.triggerFlashAndPain && repeatHit.soundEvents.empty() &&
              session.playerAnimState() == PlayerAnimState::HurtMid,
          "session suppresses pain/flash when already in hurt state with active equip");

    // Timers decay cleanly in step().
    session.step(snap, 0.5);
    check(std::fabs(session.playerHurtFlashRemainingSec() - (kPlayerHurtFlashDuration - 0.5f)) < 1e-4f &&
              std::fabs(session.playerStunTimerSec() - (kPlayerStunTimerSec - 0.5f)) < 1e-4f,
          "session step decays hurt flash and stun timers");

    // Lethal maul hit plays bone crunch then death, clears timers, stops weapon loop.
    const auto lethalHit = session.applyPlayerProjectileHit(
        0.2f, false, 1000.0f, 0, true, 1, 0, &snap.areaLimitations);
    check(lethalHit.damage.triggeredDeath && lethalHit.death.applied &&
              session.playerAnimState() == PlayerAnimState::DieMaul &&
              session.playerStunTimerSec() == 0.0f &&
              session.playerHurtFlashRemainingSec() == 0.0f &&
              rt.activeWeaponLoop() == kInvalidVoice &&
              lethalHit.soundEvents.size() == 2 &&
              lethalHit.soundEvents[0].stem == "bone-crunch" &&
              lethalHit.soundEvents[1].stem == "player-death",
          "session lethal maul hit clears timers, stops weapon loop, and orders BoneCrunch -> Death");

    // Posture request while dead is ignored.
    const auto deadStand = session.requestPlayerPosture(PlayerAnimState::Stand);
    check(!deadStand.applied && session.playerAnimState() == PlayerAnimState::DieMaul,
          "session blocks Stand posture transition after death");

    // Collision toast routing and stats.
    const auto toast = session.applyPlayerCollisionToast(
        kPlayerCollisionTerrain | kPlayerCollisionWater, true, false);
    check(toast.matchedFlag == kPlayerCollisionTerrain &&
              toast.showOutOfBoundsToast &&
              toast.toastDurationMs == kHudToastDefaultDurationMs &&
              session.lastCollisionToast().showOutOfBoundsToast &&
              session.stats().collisionToastsShown == 1,
          "session routes out-of-bounds terrain collision toast");

    const std::string stats = session.formatStats();
    check(stats.find("dmgHits=3") != std::string::npos &&
              stats.find("toasts=1") != std::string::npos &&
              stats.find("pstate=8") != std::string::npos,
          "session formatStats reports dmgHits, toasts, and pstate");

    // Reset clears all player reaction state.
    session.reset();
    check(session.playerAnimState() == PlayerAnimState::Stand &&
              session.playerStunTimerSec() == 0.0f &&
              session.playerHurtFlashRemainingSec() == 0.0f &&
              !session.lastCollisionToast().showOutOfBoundsToast &&
              session.stats().playerDamageHits == 0 &&
              session.stats().collisionToastsShown == 0,
          "session reset clears player state, timers, toast, and counters");
}

void testPlayerMessageAttachmentAndEquipFrame() {
    using namespace pp::audio;
    // SPlayer::vtable[8] (0x004B0A8F): dead guard + msgKind 1/3 routing + base fallback.
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::DieDefault), 1, true) ==
              PlayerMessageRoute::IgnoredDead,
          "dead player ignores msgKind 1");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::DieMaul), 3, true) ==
              PlayerMessageRoute::IgnoredDead,
          "dead player ignores msgKind 3");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::DieOther), 99, false) ==
              PlayerMessageRoute::IgnoredDead,
          "dead player ignores other messages");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::Stand), 1, true) ==
              PlayerMessageRoute::HandledPrimary,
          "alive player routes handled msgKind 1 to primary");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::Stand), 1, false) ==
              PlayerMessageRoute::FallbackBase,
          "alive player falls back to base when msgKind 1 unhandled");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::Crouch), 3, true) ==
              PlayerMessageRoute::HandledTertiary,
          "alive player routes handled msgKind 3 to tertiary");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::Crouch), 3, false) ==
              PlayerMessageRoute::FallbackBase,
          "alive player falls back to base when msgKind 3 unhandled");
    check(routePlayerMessage(static_cast<int>(PlayerAnimState::Stand), 2, true) ==
              PlayerMessageRoute::FallbackBase,
          "alive player routes other msgKind to base");

    // SPlayer::vtable[11] (0x004B5223) + vtable[12] (0x004B5345):
    // position adds offset with y += height * scale; rotation converts radians via 57.2958.
    constexpr float kHalfPi = 1.57079632679f;
    const PlayerAttachmentPose pose = computePlayerAttachmentPose(
        Vec3{10.0f, 20.0f, 30.0f},
        Vec3{5.0f, 15.0f, -10.0f},
        Vec3{1.5f, -0.5f, 2.25f},
        Vec3{0.0f, kHalfPi, -kHalfPi},
        2.0f,
        1.5f);
    check(std::fabs(pose.worldPosition.x - 11.5f) < 1e-4f &&
              std::fabs(pose.worldPosition.y - 22.5f) < 1e-4f &&
              std::fabs(pose.worldPosition.z - 32.25f) < 1e-4f,
          "player attachment pose adds offset and height*scale on y");
    check(std::fabs(pose.rotationDeg.x - 5.0f) < 1e-3f &&
              std::fabs(pose.rotationDeg.y - 105.0f) < 1e-3f &&
              std::fabs(pose.rotationDeg.z - (-100.0f)) < 1e-3f,
          "player attachment pose converts attach radians via 57.2958");

    // SPlayer::vtable[34] (0x004B546C): active equip check, loop bit, and frame wrap.
    const auto inactive = stepPlayerEquipAnimationFrame(-1, true, 1, 4);
    check(!inactive.valid && inactive.nextFrame == 0 && !inactive.wrapped,
          "negative activeEquipIndex invalidates equip frame step");
    const auto nonLoop = stepPlayerEquipAnimationFrame(0, false, 2, 4);
    check(!nonLoop.valid && nonLoop.nextFrame == 2 && !nonLoop.wrapped,
          "disabled loop bit holds current equip frame");
    const auto advance = stepPlayerEquipAnimationFrame(0, true, 1, 4);
    check(advance.valid && advance.nextFrame == 2 && !advance.wrapped,
          "looping equip advances frame before count");
    const auto wrap = stepPlayerEquipAnimationFrame(0, true, 3, 4);
    check(wrap.valid && wrap.nextFrame == 0 && wrap.wrapped,
          "looping equip wraps frame back to 0 at count");
    const auto oob = stepPlayerEquipAnimationFrame(0, true, 4, 4);
    check(!oob.valid && oob.nextFrame == 4 && !oob.wrapped,
          "out-of-range equip frame does not advance");

    // AudioHudSession wiring for message routing, attachment pose, and equip frame stepping.
    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    check(session.routePlayerMessage(1, true) == PlayerMessageRoute::HandledPrimary &&
              session.routePlayerMessage(3, true) == PlayerMessageRoute::HandledTertiary &&
              session.routePlayerMessage(2, false) == PlayerMessageRoute::FallbackBase &&
              session.stats().playerMessagesRouted == 3,
          "session routes alive player messages and counts playerMessagesRouted");

    const PlayerAttachmentPose sPose = session.updatePlayerAttachmentPose(
        Vec3{10.0f, 20.0f, 30.0f},
        Vec3{5.0f, 15.0f, -10.0f},
        Vec3{1.5f, -0.5f, 2.25f},
        Vec3{0.0f, kHalfPi, -kHalfPi},
        2.0f,
        1.5f);
    check(std::fabs(sPose.worldPosition.y - 22.5f) < 1e-4f &&
              std::fabs(session.lastAttachmentPose().rotationDeg.y - 105.0f) < 1e-3f,
          "session caches computed player attachment pose");

    const auto sInactive = session.stepPlayerEquipAnimation(-1, true, 2);
    check(!sInactive.valid && session.playerEquipFrame() == 0 &&
              session.stats().equipFrameSteps == 0,
          "session ignores inactive equip frame step");
    const auto sStep1 = session.stepPlayerEquipAnimation(0, true, 2);
    const auto sStep2 = session.stepPlayerEquipAnimation(0, true, 2);
    check(sStep1.valid && sStep1.nextFrame == 1 && !sStep1.wrapped &&
              sStep2.valid && sStep2.nextFrame == 0 && sStep2.wrapped &&
              session.playerEquipFrame() == 0 &&
              session.stats().equipFrameSteps == 2,
          "session advances and wraps active equipment animation frame");

    // Kill player and verify message routing is blocked.
    session.applyPlayerProjectileHit(0.1f, false, 1000.0f, 0, true, 0, 0);
    check(session.routePlayerMessage(1, true) == PlayerMessageRoute::IgnoredDead &&
              session.stats().playerMessagesRouted == 3,
          "session ignores player messages after death");

    const std::string stats = session.formatStats();
    check(stats.find("msgs=3") != std::string::npos &&
              stats.find("eqSteps=2") != std::string::npos,
          "session formatStats includes msgs and eqSteps");

    session.reset();
    check(session.stats().playerMessagesRouted == 0 &&
              session.stats().equipFrameSteps == 0 &&
              session.playerEquipFrame() == 0 &&
              std::fabs(session.lastAttachmentPose().worldPosition.y) < 1e-6f,
          "session reset clears message/equip/attachment state");
}

void testSessionDeployablesAndReclaim() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    auto& rt = session.sound();
    rt.bank().addClip(makeConstClip("ws-stasis-mine", 22050, 256, 1000));
    rt.populateDefaultCues();

    check(session.dinoBaitState().remainingCount == kDinoBaitMaxCount &&
              session.stasisMineState().remainingCount == 1,
          "session initializes deployable bait=3 and stasis mine=1");

    const auto b1 = session.deployDinoBait(0x1111u);
    const auto b2 = session.deployDinoBait(0x2222u);
    const auto b3 = session.deployDinoBait(0x3333u);
    check(b1.plan.allowed && b1.plan.slotIndex == 0 && b1.newCount == 2 &&
              b2.plan.allowed && b2.plan.slotIndex == 1 && b2.newCount == 1 &&
              b3.plan.allowed && b3.plan.slotIndex == 2 && b3.newCount == 0 &&
              session.dinoBaitState().slots[0] == 0x1111u &&
              session.dinoBaitState().slots[1] == 0x2222u &&
              session.dinoBaitState().slots[2] == 0x3333u,
          "session deploys 3 baits into slots 0..2 and decrements count");

    const auto b4 = session.deployDinoBait(0x4444u);
    check(!b4.plan.allowed && b4.newCount == 0 &&
              session.stats().deployablesDeployed == 3,
          "session rejects 4th bait deploy when count is 0");

    const auto rBait = session.reclaimDinoBait(0x2222u);
    check(rBait.returnValue == 1 && rBait.clearedSlot == 1 &&
              rBait.clearedOffset == kDinoBaitSlotsOffset + 4u &&
              rBait.newCount == 1 &&
              session.dinoBaitState().slots[1] == 0u,
          "session reclaims matching bait slot 1 and increments count");

    const auto rMiss = session.reclaimDinoBait(0x9999u);
    check(rMiss.returnValue == 1 && rMiss.clearedSlot == -1 &&
              rMiss.newCount == 2,
          "session reclaim of unmatched bait handle still increments count");

    const auto m1 = session.deployStasisMine(0x5555u);
    check(m1.plan.allowed && m1.newCount == 0 &&
              session.stasisMineState().handle == 0x5555u &&
              !m1.soundEvents.empty() && m1.soundEvents[0].ok(),
          "session deploys stasis mine, stores handle, and plays cue");

    const auto m2 = session.deployStasisMine(0x6666u);
    check(!m2.plan.allowed && m2.plan.showItemUsedDialog &&
              session.stats().itemUsedDialogsShown == 1 &&
              session.lastItemUsedDialogKey() != nullptr &&
              std::string_view(session.lastItemUsedDialogKey()) == kDeployableItemUsedDialog &&
              session.lastItemUsedDialogMs() == kDeployableItemUsedDialogMs,
          "session shows itemuseddialog when deploying empty stasis mine");

    const auto rMine = session.reclaimStasisMine();
    check(rMine.returnValue == 1 && rMine.clearedSlot == 0 &&
              rMine.newCount == 1 &&
              session.stasisMineState().handle == 0u &&
              session.stats().deployablesDeployed == 4 &&
              session.stats().deployablesReclaimed == 3,
          "session reclaims stasis mine and clears handle");

    const std::string stats = session.formatStats();
    check(stats.find("deployed=4") != std::string::npos &&
              stats.find("reclaimed=3") != std::string::npos &&
              stats.find("itemUsed=1") != std::string::npos,
          "session formatStats includes deployed, reclaimed, and itemUsed");

    session.reset();
    check(session.dinoBaitState().remainingCount == kDinoBaitMaxCount &&
              session.stasisMineState().remainingCount == 1 &&
              session.lastItemUsedDialogKey() == nullptr &&
              session.lastItemUsedDialogMs() == 0u &&
              session.stats().deployablesDeployed == 0 &&
              session.stats().deployablesReclaimed == 0 &&
              session.stats().itemUsedDialogsShown == 0,
          "session reset restores deployable state and clears dialog counters");
}

void testSessionDeployableLifecycle() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100);
    AudioHudSession session(mixer);
    auto& rt = session.sound();
    rt.bank().addClip(makeConstClip("ws-stasis-mine", 22050, 256, 1000));
    rt.bank().addClip(makeConstClip("ws-mine-beep", 22050, 256, 1200));
    rt.bank().addClip(makeConstClip("ws-mine-explosion", 22050, 256, 1800));
    rt.populateDefaultCues();

    HudSnapshot snap{};
    snap.vitals.health = 100.0f;

    // 1. Armed stasis mine emits periodic ws-mine-beep cue at its deployed 3D position.
    const Vec3 minePos{12.0f, 0.0f, 0.0f};
    const auto dep = session.deployStasisMine(0x7777u, nullptr, &minePos);
    check(dep.plan.allowed && session.stasisMineState().handle == 0x7777u &&
              session.stasisMineBeepTimerSec() == 0.0f &&
              session.stasisMinePosition().x == 12.0f &&
              session.stasisMinePosition().y == 0.0f &&
              session.stasisMinePosition().z == 0.0f,
          "lifecycle deploys stasis mine at 3D position and zeroes beep timer");
    check(dep.soundEvents.size() == 1 &&
              dep.soundEvents[0].gains.distance > 11.0f &&
              dep.soundEvents[0].gains.pan > 0.5f,
          "lifecycle emits deploy cue attenuated/panned from mine 3D position");

    const auto s1 = session.step(snap, 0.6);
    check(session.stats().stasisMineBeeps == 0 &&
              s1.soundEvents.empty(),
          "lifecycle does not beep before interval elapses");

    const auto s2 = session.step(snap, 0.5);
    check(session.stats().stasisMineBeeps == 1 &&
              !s2.soundEvents.empty() && s2.soundEvents.back().ok() &&
              s2.soundEvents.back().gains.distance > 11.0f &&
              s2.soundEvents.back().gains.pan > 0.5f,
          "lifecycle emits ws-mine-beep from mine 3D position once interval elapses");

    // 2. Empty deploy triggers itemuseddialog which decays accurately across step(),
    // including sub-millisecond ticks.
    const auto empty = session.deployStasisMine(0x8888u);
    check(!empty.plan.allowed && empty.plan.showItemUsedDialog &&
              session.lastItemUsedDialogMs() == kDeployableItemUsedDialogMs &&
              session.lastItemUsedDialogKey() != nullptr,
          "lifecycle opens itemuseddialog on empty mine deploy");

    for (int i = 0; i < 5; ++i) {
        const auto subTick = session.step(snap, 0.0004);
        check(subTick.playerAlive,
              "lifecycle reports playerAlive=true during sub-ms ticks");
    }
    check(session.lastItemUsedDialogMs() == kDeployableItemUsedDialogMs - 2u,
          "lifecycle accumulates sub-millisecond itemuseddialog decay");

    const auto stepDecay = session.step(snap, 2.0);
    check(session.lastItemUsedDialogMs() == 2998u &&
              session.lastItemUsedDialogKey() != nullptr &&
              stepDecay.itemUsedDialogMs == 2998u &&
              stepDecay.itemUsedDialogKey != nullptr &&
              stepDecay.playerAlive,
          "lifecycle decays itemuseddialog timer by elapsed dt");

    const auto stepExpire = session.step(snap, 3.5);
    check(session.lastItemUsedDialogMs() == 0u &&
              session.lastItemUsedDialogKey() == nullptr &&
              stepExpire.itemUsedDialogMs == 0u &&
              stepExpire.itemUsedDialogKey == nullptr,
          "lifecycle clears itemuseddialog when timer expires");

    // 3. Detonate clears handle/timer/position and plays ws-mine-explosion once.
    const auto det1 = session.detonateStasisMine(Vec3{2.0f, 0.0f, 3.0f});
    check(det1.size() == 1 && det1[0].ok() &&
              session.stasisMineState().handle == 0u &&
              session.stasisMineBeepTimerSec() == 0.0f &&
              session.stasisMinePosition().x == 0.0f &&
              session.stasisMinePosition().y == 0.0f &&
              session.stasisMinePosition().z == 0.0f &&
              session.stats().stasisMineDetonations == 1,
          "lifecycle detonates armed stasis mine and clears handle/position");

    const auto det2 = session.detonateStasisMine(Vec3{2.0f, 0.0f, 3.0f});
    check(det2.empty() && session.stats().stasisMineDetonations == 1,
          "lifecycle ignores second detonate when no mine is armed");

    const std::string stats = session.formatStats();
    check(stats.find("mineBeeps=3") != std::string::npos &&
              stats.find("mineDet=1") != std::string::npos,
          "lifecycle formatStats includes mineBeeps and mineDet");

    // 4. Dead player cannot deploy bait or stasis mine, and step() gates
    // callbox/beep/loop audio even if snapshot.vitals.health is stale (> 0).
    session.resetDeployables(2, 1);
    const std::string statusArmed = session.formatStatus();
    check(statusArmed.find("bait=2") != std::string::npos &&
              statusArmed.find("mines=1") != std::string::npos &&
              statusArmed.find("mineArmed=0") != std::string::npos,
          "lifecycle formatStatus reports deployable counts and mineArmed");

    const auto depBeforeDeath = session.deployStasisMine(0x9999u, nullptr, &minePos);
    check(depBeforeDeath.plan.allowed,
          "lifecycle arms mine before death gating check");
    const auto emptyBeforeDeath = session.deployStasisMine(0x999Au);
    check(!emptyBeforeDeath.plan.allowed && session.lastItemUsedDialogMs() == kDeployableItemUsedDialogMs,
          "lifecycle opens itemuseddialog before lethal hit check");
    const std::string statusMineArmed = session.formatStatus();
    check(statusMineArmed.find("mineArmed=1") != std::string::npos &&
              statusMineArmed.find("stun=") != std::string::npos &&
              statusMineArmed.find("flash=") != std::string::npos &&
              statusMineArmed.find("itemUsedMs=5000") != std::string::npos,
          "lifecycle formatStatus reports mineArmed=1 and live timer fields");

    session.applyPlayerProjectileHit(0.1f, false, 1000.0f, 0, true, 0, 0);
    check(session.isPlayerDead() &&
              !session.isPlayerHurt() &&
              isPlayerDeadState(static_cast<int>(session.playerAnimState())) &&
              session.formatStatus().find("dead=1 hurt=0") != std::string::npos &&
              session.lastItemUsedDialogMs() == 0u &&
              session.lastItemUsedDialogKey() == nullptr,
          "lifecycle transitions player to dead state and clears itemuseddialog");

    const auto deadBait = session.deployDinoBait(0xAAAAu);
    const auto deadMine = session.deployStasisMine(0xBBBBu);
    check(!deadBait.plan.allowed && deadBait.newCount == 2 &&
              !deadMine.plan.allowed && deadMine.newCount == 0 &&
              deadMine.soundEvents.empty() &&
              session.lastItemUsedDialogKey() == nullptr,
          "lifecycle gates bait and stasis mine deploys when player is dead");

    const std::size_t reclaimedBeforeDead = session.stats().deployablesReclaimed;
    const auto deadReclaimBait = session.reclaimDinoBait(0xAAAAu);
    const auto deadReclaimMine = session.reclaimStasisMine();
    check(deadReclaimBait.returnValue == 0 &&
              deadReclaimBait.newCount == 2 &&
              deadReclaimMine.returnValue == 0 &&
              deadReclaimMine.newCount == 0 &&
              session.stasisMineState().handle == 0x9999u &&
              session.stats().deployablesReclaimed == reclaimedBeforeDead,
          "lifecycle gates bait and stasis mine reclaim when player is dead");

    const std::size_t beepsBeforeDeadStep = session.stats().stasisMineBeeps;
    session.executeConsoleCommand("usecallbox 1");
    session.executeConsoleCommand("callbox use");
    session.executeConsoleCommand("usestasismine");
    HudAudioTriggers deadTriggers{};
    deadTriggers.mineBeep = true;
    deadTriggers.mineExplosion = true;
    const auto deadStep = session.step(snap, 1.5, {}, deadTriggers);
    check(deadStep.soundEvents.empty() &&
              deadStep.hudFrame.equipmentUseEvents.empty() &&
              !session.hud().callBox().isEquipped() &&
              deadStep.callBoxSoundEvents.empty() &&
              deadStep.hurtFlashRemainingSec == 0.0f &&
              deadStep.stunTimerSec == 0.0f &&
              deadStep.itemUsedDialogMs == 0u &&
              deadStep.itemUsedDialogKey == nullptr &&
              !deadStep.playerAlive &&
              session.playerHurtFlash().durationOrScale == kPlayerHurtFlashDuration &&
              session.stats().stasisMineBeeps == beepsBeforeDeadStep &&
              !session.sound().weaponLoop().isActive(),
          "lifecycle gates HUD equipment, triggers, mine beeps, and non-LoopStop callbox events when playerAnimState is dead");

    const std::size_t equipStepsBeforeDead = session.stats().equipFrameSteps;
    const int equipFrameBeforeDead = session.playerEquipFrame();
    const auto deadEquipStep = session.stepPlayerEquipAnimation(0, true, 4);
    check(!deadEquipStep.valid &&
              deadEquipStep.nextFrame == equipFrameBeforeDead &&
              !deadEquipStep.wrapped &&
              session.playerEquipFrame() == equipFrameBeforeDead &&
              session.stats().equipFrameSteps == equipStepsBeforeDead,
          "lifecycle gates stepPlayerEquipAnimation when player is dead");

    // An armed stasis mine stays armed in the world and can still detonate after player death.
    const auto postDeathDet = session.detonateStasisMine(minePos);
    check(postDeathDet.size() == 1 && postDeathDet[0].ok() &&
              session.stasisMineState().handle == 0u,
          "lifecycle allows already-armed stasis mine to detonate after player death");

    // 5. External death (snapshot.vitals.health <= 0 while playerAnimState_ is alive)
    // clears stun, hurt flash, and itemuseddialog timers on step().
    session.reset();
    session.resetDeployables(1, 0);
    const auto extEmpty = session.deployStasisMine(0xCCCCu);
    check(!extEmpty.plan.allowed && session.lastItemUsedDialogMs() == kDeployableItemUsedDialogMs,
          "lifecycle sets itemuseddialog before external death check");
    const auto nonLethal = session.applyPlayerProjectileHit(
        1.0f, false, 800.0f, kPlayerStunDamageType, true, 0, 1);
    check(nonLethal.damage.applied &&
              !session.isPlayerDead() &&
              session.isPlayerHurt(true) &&
              !session.isPlayerHurt(false) &&
              session.formatStatus().find("dead=0 hurt=1") != std::string::npos &&
              !isPlayerDeadState(static_cast<int>(session.playerAnimState())) &&
              session.playerHurtFlashRemainingSec() > 0.0f &&
              session.playerStunTimerSec() > 0.0f,
          "lifecycle sets hurt flash, stun timers, and isPlayerHurt before external death check");
    // Pure hurt-flash overlay helpers grounded in SPlayer::vtable[37] (0x004B669C).
    {
        PlayerHurtFlashParams fp{};
        check(near(computePlayerHurtFlashAlpha(fp, 0.0f), 0.0f) &&
                  near(computePlayerHurtFlashAlpha(fp, -1.0f), 0.0f) &&
                  near(computePlayerHurtFlashAlpha(fp, kPlayerHurtFlashDuration), 0.8f) &&
                  near(computePlayerHurtFlashAlpha(fp, kPlayerHurtFlashDuration * 0.5f), 0.4f) &&
                  near(computePlayerHurtFlashAlpha(fp, kPlayerHurtFlashDuration * 2.0f), 0.8f) &&
                  near(computePlayerHurtFlashAlpha(fp, std::numeric_limits<float>::quiet_NaN()), 0.0f),
              "computePlayerHurtFlashAlpha clamps and decays linearly over 1.125s");

        const auto fullOverlay = buildPlayerHurtFlashOverlay(
            fp, kPlayerHurtFlashDuration, 1024.0f, 768.0f);
        check(fullOverlay.id == "player_hurt_flash" &&
                  fullOverlay.layer == 50 &&
                  fullOverlay.blend == CrosshairBlendMode::AlphaBlend &&
                  near(fullOverlay.rect.w, 1024.0f) &&
                  near(fullOverlay.rect.h, 768.0f) &&
                  fullOverlay.tint.r == 255 &&
                  fullOverlay.tint.g == 0 &&
                  fullOverlay.tint.b == 0 &&
                  fullOverlay.tint.a == 204,
              "buildPlayerHurtFlashOverlay produces full-screen red RGBA tint at full duration");

        const auto halfOverlay = buildPlayerHurtFlashOverlay(
            fp, kPlayerHurtFlashDuration * 0.5f, 800.0f, 600.0f);
        check(halfOverlay.tint.a == 102 &&
                  near(halfOverlay.rect.w, 800.0f) &&
                  near(halfOverlay.rect.h, 600.0f),
              "buildPlayerHurtFlashOverlay halves alpha at half duration");

        const auto offOverlay = buildPlayerHurtFlashOverlay(fp, 0.0f, 800.0f, 600.0f);
        check(offOverlay.tint.a == 0,
              "buildPlayerHurtFlashOverlay produces transparent overlay when inactive");
    }

    // Advance partially so flash stays active, then check expiry resets flash params.
    const auto flashTick = session.step(snap, 0.01);
    check(flashTick.hurtFlashRemainingSec > 0.0f &&
              flashTick.hurtFlashAlpha > 0.0f &&
              flashTick.hasHurtFlashOverlay &&
              flashTick.hurtFlashOverlay.id == "player_hurt_flash" &&
              flashTick.hurtFlashOverlay.tint.r == 255 &&
              flashTick.hurtFlashOverlay.tint.a > 0 &&
              session.isPlayerHurtFlashActive() &&
              session.playerHurtFlashAlpha() > 0.0f &&
              session.formatStatus().find("flashAlpha=") != std::string::npos &&
              flashTick.playerAlive &&
              session.playerHurtFlashRemainingSec() > 0.0f,
          "lifecycle keeps hurt flash overlay active before expiry");
    const auto flashExpire = session.step(snap, kPlayerHurtFlashDuration + 1.0f);
    check(flashExpire.hurtFlashRemainingSec == 0.0f &&
              flashExpire.hurtFlashAlpha == 0.0f &&
              !flashExpire.hasHurtFlashOverlay &&
              !session.isPlayerHurtFlashActive() &&
              session.playerHurtFlashAlpha() == 0.0f &&
              session.playerHurtFlashRemainingSec() == 0.0f &&
              session.playerHurtFlash().durationOrScale == kPlayerHurtFlashDuration,
          "lifecycle resets hurt flash params and overlay on natural expiry");
    // Re-trigger hurt flash before checking external death clears it.
    session.applyPlayerProjectileHit(
        1.0f, false, 800.0f, kPlayerStunDamageType, true, 0, 1);
    HudSnapshot deadSnap{};
    deadSnap.vitals.health = 0.0f;
    const auto extDeadStep = session.step(deadSnap, 0.01);
    check(extDeadStep.hurtFlashRemainingSec == 0.0f &&
              extDeadStep.hurtFlashAlpha == 0.0f &&
              !extDeadStep.hasHurtFlashOverlay &&
              !session.isPlayerHurtFlashActive() &&
              session.playerHurtFlashAlpha() == 0.0f &&
              extDeadStep.stunTimerSec == 0.0f &&
              extDeadStep.itemUsedDialogMs == 0u &&
              extDeadStep.itemUsedDialogKey == nullptr &&
              !extDeadStep.playerAlive &&
              session.playerHurtFlash().durationOrScale == kPlayerHurtFlashDuration &&
              session.playerHurtFlashRemainingSec() == 0.0f &&
              session.playerStunTimerSec() == 0.0f &&
              session.lastItemUsedDialogMs() == 0u &&
              session.lastItemUsedDialogKey() == nullptr,
          "lifecycle clears stun, hurt flash overlay, and itemuseddialog on external death");

    session.reset();
    check(session.stasisMineBeepTimerSec() == 0.0f &&
              session.stats().stasisMineBeeps == 0 &&
              session.stats().stasisMineDetonations == 0 &&
              session.formatStatus().find("dead=0 hurt=0") != std::string::npos &&
              session.formatStatus().find("flashAlpha=0") != std::string::npos,
          "lifecycle reset clears mine beep timer, detonation counters, and flashAlpha");
}

void testNonFiniteAndParseHardening() {
    using namespace pp::audio;
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float posInf = std::numeric_limits<float>::infinity();
    const float negInf = -posInf;

    // AudioBusController: clamp01 fails closed on +/-inf and NaN, parseFloatToken rejects non-finite.
    AudioBusController bus;
    bus.setBusGain(AudioBus::Master, posInf);
    check(bus.busGain(AudioBus::Master) == 0.0f,
          "AudioBusController::setBusGain(+inf) fails closed to 0");
    bus.setBusGain(AudioBus::Sfx, negInf);
    check(bus.busGain(AudioBus::Sfx) == 0.0f,
          "AudioBusController::setBusGain(-inf) fails closed to 0");
    bus.setBusGain(AudioBus::Ui, nanVal);
    check(bus.busGain(AudioBus::Ui) == 0.0f,
          "AudioBusController::setBusGain(NaN) fails closed to 0");
    bus.setDuckLevel(posInf);
    check(bus.duckLevel() == 0.0f,
          "AudioBusController::setDuckLevel(+inf) fails closed to 0");
    bus.setBusGain(AudioBus::Master, 0.75f);
    check(!bus.executeCommand("bus master inf") &&
              !bus.executeCommand("bus master -inf") &&
              !bus.executeCommand("bus master nan") &&
              !bus.executeCommand("bus master 1e40") &&
              std::fabs(bus.busGain(AudioBus::Master) - 0.75f) < 1e-6f,
          "AudioBusController::executeCommand rejects inf/-inf/nan/overflow float tokens");

    // SoftwareAudioMixer: non-finite gain/balance inputs never emit NaN/+inf/-inf or -1.0f DC.
    AudioClip clip = makeConstClip("finite_tone", 44100, 4, 8192);
    SoftwareAudioMixer mixer(44100);
    SpatialSoundParams p{};
    p.positional = false;
    p.baseGain = posInf;
    mixer.play(clip, p);
    std::vector<float> fbuf;
    mixer.mixFloat(4, fbuf);
    bool allFiniteFloat = (fbuf.size() == 8);
    for (float s : fbuf) {
        if (!std::isfinite(s)) allFiniteFloat = false;
    }
    check(allFiniteFloat,
          "SoftwareAudioMixer::mixFloat emits only finite samples on +inf baseGain");
    p.baseGain = nanVal;
    mixer.play(clip, p);
    std::vector<std::int16_t> ibuf;
    mixer.mixInt16(4, ibuf);
    check(ibuf.size() == 8 && ibuf[0] == 0 && ibuf[1] == 0,
          "SoftwareAudioMixer::mixInt16 emits silence on NaN baseGain");

    // SoundRuntime: strtod/strtol hardening rejects overflow and non-finite tokens.
    SoundRuntime sr(mixer);
    std::string msg;
    check(!sr.executeConsoleCommand("sound error 99999999999999999999", &msg),
          "SoundRuntime rejects overflowing sound error code");
    check(!sr.executeConsoleCommand("set snd_3dresolution 99999999999999999999", &msg),
          "SoundRuntime rejects overflowing snd_3dresolution");
    check(!sr.executeConsoleCommand("sound master 1e300", &msg) &&
              !sr.executeConsoleCommand("sound master inf", &msg) &&
              !sr.executeConsoleCommand("sound master nan", &msg),
          "SoundRuntime rejects non-finite/overflowing sound master gain");
    check(sr.executeConsoleCommand("sound error 0", &msg),
          "SoundRuntime accepts valid sound error 0");
    check(sr.executeConsoleCommand("set snd_3dresolution 2", &msg) &&
              sr.sound3DResolution() == 2,
          "SoundRuntime accepts valid snd_3dresolution 2");

    // HUD font & screens non-finite hardening.
    {
        using namespace pp::hud;
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float pinf = std::numeric_limits<float>::infinity();

        BitmapFontMetrics badMetrics{};
        badMetrics.glyphWidth = qnan;
        badMetrics.glyphHeight = -5.0f;
        badMetrics.advanceX = pinf;
        badMetrics.lineSpacing = qnan;
        BitmapFontAtlas badAtlas("bad", badMetrics);
        GlyphMetrics badGlyph{};
        badGlyph.ch = 'X';
        badGlyph.width = qnan;
        badGlyph.height = pinf;
        badGlyph.advanceX = -2.0f;
        badGlyph.bearingY = qnan;
        badAtlas.setGlyph(badGlyph);

        const GlyphMetrics resolvedFallback = badAtlas.resolveGlyph('A');
        check(resolvedFallback.width == 0.0f &&
                  resolvedFallback.height == 0.0f &&
                  resolvedFallback.advanceX == 0.0f,
              "BitmapFontAtlas::resolveGlyph clamps non-finite/negative fallback metrics to 0");
        const GlyphMetrics resolvedExplicit = badAtlas.resolveGlyph('X');
        check(resolvedExplicit.width == 0.0f &&
                  resolvedExplicit.height == 0.0f &&
                  resolvedExplicit.advanceX == 0.0f &&
                  resolvedExplicit.bearingY == 0.0f,
              "BitmapFontAtlas::resolveGlyph clamps non-finite/negative glyph metrics to 0");
        check(badAtlas.lineHeight(1.0f) == 0.0f &&
                  badAtlas.measureTextWidth("AX", 1.0f) == 0.0f,
              "BitmapFontAtlas::lineHeight and measureTextWidth stay finite for bad metrics");

        TextBoxStyle boxStyle{};
        const auto badRectLayout =
            BitmapFontAtlas::makeDefaultLarge().layoutTextBox(
                "Hello", HudRect{qnan, 0.0f, 100.0f, 50.0f}, boxStyle);
        check(badRectLayout.truncated && badRectLayout.textCommands.empty(),
              "BitmapFontAtlas::layoutTextBox rejects non-finite bounds");

        const auto unwrappedNaN =
            wrapHudText("one two three", badMetrics, qnan, 1.0f);
        check(unwrappedNaN.size() == 1 && unwrappedNaN[0] == "one two three",
              "wrapHudText returns unwrapped text for NaN maxWidthPixels");

        HudDialogContent content{};
        content.font = badMetrics;
        content.bodyLines = {"alpha beta", "gamma delta"};
        content.showStats = true;
        content.elapsedSeconds = qnan;
        content.trophyWeightKg = pinf;
        const HudPanelLayout panel =
            buildGameInfoPanel(pinf, qnan, ScreenLayoutSlot::MissionCompleteDialog, content);
        check(std::isfinite(panel.bounds.x) && std::isfinite(panel.bounds.y) &&
                  std::isfinite(panel.bounds.w) && std::isfinite(panel.bounds.h),
              "buildGameInfoPanel produces finite bounds for non-finite viewport");
        bool sawZeroWeight = false;
        for (const auto& t : panel.texts) {
            if (t.id == "panel_stats") {
                sawZeroWeight = (t.text.find("TROPHY 0.0 kg") != std::string::npos) &&
                                (t.text.find("TIME 00:00") != std::string::npos);
            }
        }
        check(sawZeroWeight,
              "buildGameInfoPanel formats non-finite trophy weight and elapsed time as zero");

        PlayerHurtFlashParams badFlash{};
        badFlash.durationOrScale = pinf;
        badFlash.alpha = pinf;
        check(computePlayerHurtFlashAlpha(badFlash, pinf) == 0.0f &&
                  computePlayerHurtFlashAlpha(badFlash, qnan) == 0.0f,
              "computePlayerHurtFlashAlpha returns 0 for non-finite inputs");
        const auto badFlashCmd =
            buildPlayerHurtFlashOverlay(badFlash, 0.5f, qnan, pinf);
        check(badFlashCmd.rect.w == 0.0f && badFlashCmd.rect.h == 0.0f &&
                  badFlashCmd.tint.a == 0,
              "buildPlayerHurtFlashOverlay sanitizes non-finite viewport and alpha");

        RadarBlipInput badBlip{};
        badBlip.id = "bad";
        badBlip.worldX = qnan;
        badBlip.worldZ = pinf;
        const ProjectedBlip projBad =
            projectRadarBlip(0.0f, 0.0f, qnan, qnan, qnan, badBlip);
        check(std::isfinite(projBad.distance) && std::isfinite(projBad.worldBearingDeg) &&
                  std::isfinite(projBad.relativeBearingDeg) &&
                  std::isfinite(projBad.radarX) && std::isfinite(projBad.radarY) &&
                  std::isfinite(projBad.compassStripU),
              "projectRadarBlip produces finite outputs for non-finite inputs");

        RadarDiscConfig badDisc{};
        badDisc.diameter = qnan;
        const auto badDiscSprites = computeRadarDiscLayout(badDisc, qnan, {projBad});
        bool allDiscFinite = true;
        for (const auto& s : badDiscSprites) {
            if (!std::isfinite(s.rect.x) || !std::isfinite(s.rect.y) ||
                !std::isfinite(s.rect.w) || !std::isfinite(s.rect.h)) {
                allDiscFinite = false;
            }
        }
        check(!badDiscSprites.empty() && allDiscFinite,
              "computeRadarDiscLayout produces finite rects for non-finite diameter/yaw");

        OpticsState optics;
        optics.setBinoc(true, false);
        const OpticsOverlayLayout badOptics =
            optics.buildOverlayLayout(qnan, pinf, BitmapFontMetrics{});
        check(badOptics.sprites.empty() && badOptics.texts.empty(),
              "OpticsState::buildOverlayLayout rejects non-finite viewport");
    }

    // AudioBusController::updateDuck, applyAreaSoundLimitation, weather_audio
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float pinf = std::numeric_limits<float>::infinity();

        AudioBusController bus;
        bus.setDuckLevel(0.25f);
        bus.setDuckRampTimes(0.05f, 0.05f);
        bus.setDuckActive(true);
        bus.updateDuck(1.0);
        bus.setDuckLevel(1.0f);
        bus.setDuckActive(false);
        bus.updateDuck(1e300);
        check(std::isfinite(bus.currentDuckGain()) &&
                  std::fabs(bus.currentDuckGain() - 1.0f) < 1e-5f,
              "AudioBusController::updateDuck guards 0*inf NaN on huge dtSec");

        SpatialSoundParams sp{};
        sp.baseGain = qnan;
        sp = applyAreaSoundLimitation(sp, 50.0f);
        check(sp.baseGain == 0.0f,
              "applyAreaSoundLimitation sanitizes NaN baseGain");
        sp.baseGain = pinf;
        sp = applyAreaSoundLimitation(sp, 50.0f);
        check(sp.baseGain == 0.0f,
              "applyAreaSoundLimitation sanitizes +inf baseGain");

        WeatherElementAudio elem{};
        elem.maxElements = 10;
        elem.loopMinVolumeMb = -50000;
        const std::int32_t clampedMidMb = computeWeatherLoopMillibels(elem, 5.0f);
        check(clampedMidMb >= kMinMillibels && clampedMidMb <= kMaxMillibels,
              "computeWeatherLoopMillibels clamps extreme negative loopMinVolumeMb");
        check(computeWeatherLoopMillibels(elem, 0.0f) == kMinMillibels,
              "computeWeatherLoopMillibels clamps loopMinVolumeMb at zero count");
        elem.loopMinVolumeMb = 50000;
        check(computeWeatherLoopMillibels(elem, 0.0f) == kMaxMillibels,
              "computeWeatherLoopMillibels clamps positive loopMinVolumeMb at zero count");

        WeatherAudioController weather;
        const float beforeScale = weather.currentGainScale();
        weather.updateElementCount(1.0f, nullptr, pinf);
        check(weather.currentGainScale() == beforeScale,
              "WeatherAudioController::updateElementCount ignores +inf gainScale");
    }

    // computeListenerFromHud sanitizes non-finite position, eyeHeight, and yaw.
    {
        pp::hud::HudSnapshot snap{};
        snap.viewerX = nanVal;
        snap.viewerZ = posInf;
        snap.viewerYawDeg = nanVal;
        const auto listener = pp::audio::computeListenerFromHud(snap, negInf);
        check(listener.position.x == 0.0f && listener.position.y == 0.0f &&
                  listener.position.z == 0.0f,
              "computeListenerFromHud sanitizes non-finite position and eyeHeight");
        check(std::isfinite(listener.forward.x) && std::isfinite(listener.forward.z) &&
                  std::isfinite(listener.right.x) && std::isfinite(listener.right.z),
              "computeListenerFromHud sanitizes non-finite yaw");
    }

    // stepPlayerEquipAnimationFrame avoids signed overflow at INT_MAX.
    {
        const auto step = pp::audio::stepPlayerEquipAnimationFrame(
            0, true, std::numeric_limits<int>::max(), 10);
        check(!step.valid && step.nextFrame == std::numeric_limits<int>::max(),
              "stepPlayerEquipAnimationFrame handles INT_MAX without overflow");
    }

    // dispatchCallBoxEvents, WeaponLoopController, and dispatchPlayerSoundSlots
    // clamp non-finite gainScale/gain to 0.
    {
        pp::audio::AudioBank bank;
        pp::audio::AudioClip clip{};
        clip.stem = "ws-railgun-loop";
        clip.sampleRate = 44100;
        clip.pcm = {1000, -1000, 1000, -1000};
        bank.addClip(clip);
        pp::audio::AudioClip roarClip{};
        roarClip.stem = "test-roar";
        roarClip.sampleRate = 44100;
        roarClip.pcm = {1000, -1000};
        bank.addClip(roarClip);
        pp::audio::AudioClip painClip{};
        painClip.stem = "player-pain01";
        painClip.sampleRate = 44100;
        painClip.pcm = {1000, -1000};
        bank.addClip(painClip);

        pp::audio::AudioCueTable cues;
        cues.bind(pp::audio::kWeaponCueRailgunLoop, "ws-railgun-loop");
        cues.bind(pp::audio::kPlayerCuePain, "player-pain01");
        pp::audio::SoftwareAudioMixer mixer(44100);
        pp::audio::ListenerState listener{};

        pp::audio::WeaponLoopController loop;
        const bool started = loop.update(mixer, bank, cues, "railgun", listener, posInf);
        check(started && loop.effectiveGain() == 0.0f,
              "WeaponLoopController::update clamps +inf gainScale to 0");
        const bool updated = loop.updateGain(mixer, listener, posInf);
        check(updated && loop.effectiveGain() == 0.0f,
              "WeaponLoopController::updateGain clamps +inf gainScale to 0");

        pp::audio::VoiceHandle activeLoop = pp::audio::kInvalidVoice;
        std::vector<pp::hud::CallBoxAudioEvent> events;
        pp::hud::CallBoxAudioEvent ev{};
        ev.kind = pp::hud::CallBoxAudioEventKind::Roar;
        ev.stem = "test-roar";
        ev.lureRangeMeters = posInf;
        events.push_back(ev);
        const auto cbRes = pp::audio::dispatchCallBoxEvents(
            mixer, bank, cues, events, listener, activeLoop, posInf);
        check(cbRes.size() == 1 && cbRes[0].ok() && cbRes[0].gains.leftGain == 0.0f &&
                  cbRes[0].gains.rightGain == 0.0f,
              "dispatchCallBoxEvents clamps +inf gainScale and ignores +inf lureRangeMeters");

        const auto playerRes = pp::audio::dispatchPlayerSoundSlots(
            mixer, bank, cues, {pp::audio::PlayerSoundSlot::Pain1}, listener, posInf);
        check(playerRes.size() == 1 && playerRes[0].ok() &&
                  playerRes[0].gains.leftGain == 0.0f &&
                  playerRes[0].gains.rightGain == 0.0f,
              "dispatchPlayerSoundSlots clamps +inf gain to 0");
    }

    // AudioHudSession::step ignores non-finite and float-overflowing dtSec for stasis mine beep.
    {
        pp::audio::SoftwareAudioMixer sessionMixer(44100);
        pp::audio::AudioHudSession session(sessionMixer);
        pp::audio::AudioClip beepClip{};
        beepClip.stem = "ws-mine-beep";
        beepClip.sampleRate = 44100;
        beepClip.pcm = {1000, -1000};
        session.sound().bank().addClip(beepClip);
        session.sound().cues().bind(pp::audio::kWeaponCueMineBeep, "ws-mine-beep");
        session.deployStasisMine(static_cast<std::uintptr_t>(0x1234));
        const std::size_t beepsBefore = session.stats().stasisMineBeeps;

        pp::hud::HudSnapshot snap{};
        snap.vitals.health = 100.0f;
        session.step(snap, posInf);
        session.step(snap, 1e300);
        check(session.stats().stasisMineBeeps == beepsBefore,
              "AudioHudSession::step ignores +inf and float-overflowing dtSec for mine beep");
    }

    // HUD layout non-finite and overflow hardening (hud_layout.cpp).
    {
        const auto ret = pp::hud::computeReticleLayout(
            posInf, nanVal, pp::hud::ReticleMode::Default, pp::hud::ReticleColor::Neutral, posInf);
        bool retFinite = !ret.sprites.empty();
        for (const auto& s : ret.sprites) {
            retFinite = retFinite && std::isfinite(s.rect.x) && std::isfinite(s.rect.y) &&
                        std::isfinite(s.rect.w) && std::isfinite(s.rect.h);
        }
        check(retFinite, "computeReticleLayout produces finite rects for non-finite inputs");

        pp::hud::RadarBlipInput farBlip{};
        farBlip.id = "far";
        farBlip.worldX = 1e20f;
        farBlip.worldZ = 0.0f;
        const auto projFar = pp::hud::projectRadarBlip(0.0f, 0.0f, 0.0f, 100.0f, 120.0f, farBlip);
        check(std::isfinite(projFar.distance) && projFar.distance > 1e19f && projFar.clampedToEdge,
              "projectRadarBlip uses hypot to avoid overflow on large finite coordinates");

        pp::hud::RadarDiscConfig badDisc{};
        badDisc.centerX = nanVal;
        badDisc.centerY = posInf;
        badDisc.diameter = posInf;
        badDisc.blipSize = posInf;
        const auto discSprites = pp::hud::computeRadarDiscLayout(badDisc, nanVal, {projFar});
        bool discFinite = !discSprites.empty();
        for (const auto& s : discSprites) {
            discFinite = discFinite && std::isfinite(s.rect.x) && std::isfinite(s.rect.y) &&
                         std::isfinite(s.rect.w) && std::isfinite(s.rect.h);
        }
        check(discFinite, "computeRadarDiscLayout produces finite rects for non-finite inputs");

        pp::hud::BitmapFontMetrics fm{};
        check(std::isfinite(fm.measureTextWidth("HUD", posInf)) &&
                  fm.measureTextWidth("HUD", posInf) > 0.0f,
              "BitmapFontMetrics::measureTextWidth falls back to scale 1 for +inf");

        const auto digits = pp::hud::layoutNumericDigits(42, nanVal, posInf, posInf, -5.0f, posInf, "d");
        bool digitsFinite = digits.size() == 2;
        for (const auto& d : digits) {
            digitsFinite = digitsFinite && std::isfinite(d.rect.x) && std::isfinite(d.rect.y) &&
                           std::isfinite(d.rect.w) && std::isfinite(d.rect.h) && d.rect.h == 0.0f;
        }
        check(digitsFinite, "layoutNumericDigits sanitizes non-finite and negative geometry");

        const auto anchors = pp::hud::computeHudScreenAnchors(posInf, nanVal, posInf);
        check(std::isfinite(anchors.hudWeapon.x) && std::isfinite(anchors.hudCallbox.x) &&
                  std::isfinite(anchors.hudTime.x) && std::isfinite(anchors.binocInfo.x),
              "computeHudScreenAnchors produces finite rects for non-finite inputs");

        pp::hud::HudConfig badCfg{};
        badCfg.viewportWidth = posInf;
        badCfg.viewportHeight = nanVal;
        badCfg.clShowWind = true;
        pp::hud::HudSnapshot badSnap{};
        badSnap.crosshairBarValue = posInf;
        badSnap.vitals.health = posInf;
        badSnap.vitals.maxHealth = posInf;
        badSnap.vitals.stamina = nanVal;
        badSnap.vitals.maxStamina = posInf;
        badSnap.vitals.windSpeedMps = posInf;
        badSnap.binocTarget.active = true;
        badSnap.binocTarget.distanceMeters = posInf;
        badSnap.binocTarget.zoomFactor = posInf;
        const auto layout = pp::hud::computeHudLayout(badCfg, badSnap);
        check(layout.crosshairBar.empty(),
              "computeHudLayout ignores non-finite crosshairBarValue");
        bool textsValid = !layout.texts.empty();
        for (const auto& t : layout.texts) {
            textsValid = textsValid && std::isfinite(t.x) && std::isfinite(t.y) &&
                         t.text.find("inf") == std::string::npos &&
                         t.text.find("nan") == std::string::npos;
        }
        check(textsValid, "computeHudLayout emits finite text coords and avoids inf/nan strings");

        pp::hud::HudSpriteCatalog cat;
        pp::hud::HudSpriteMeta m{};
        m.stem = "hud_icon_0";
        m.width = 16;
        m.height = 16;
        cat.addEntry(m);
        pp::hud::BitmapFontMetrics derived{};
        check(cat.deriveDigitFontMetrics(derived, posInf) && derived.glyphWidth == 16.0f,
              "HudSpriteCatalog::deriveDigitFontMetrics falls back to scale 1 for +inf");
    }

    // parseDinoAudio clamps negative DeathDropSoundDelay to 0.
    {
        const auto dinoDoc = pp::sss::parse(R"(
object TestDino
{
    set DeathDropSoundDelay -2.5
    set FootSound01 "[Dino:step01]"
}
)");
        const auto dinos = pp::audio::parseDinoAudio(dinoDoc);
        check(dinos.size() == 1 && dinos[0].deathDropSoundDelaySec == 0.0f,
              "parseDinoAudio clamps negative DeathDropSoundDelay to 0");
    }

    // SoundRuntime emitter sanitization and sound seek clamping.
    {
        SoftwareAudioMixer mixer(44100);
        SoundRuntime rt(mixer);
        AudioClip clip{};
        clip.stem = "emit_test";
        clip.sampleRate = 44100;
        clip.pcm.assign(44100, 0.2f);
        rt.bank().addClip(std::move(clip));

        AmbientEmitter badEm{};
        badEm.id = "bad_em";
        badEm.cueOrStem = "emit_test";
        badEm.params.position = Vec3{nanVal, 1.0f, posInf};
        badEm.params.minDistance = posInf;
        badEm.params.maxDistance = posInf;
        badEm.params.rolloffFactor = nanVal;
        badEm.params.baseGain = posInf;
        badEm.intervalSec = posInf;
        badEm.params.loop = false;
        check(rt.addEmitter(badEm), "addEmitter accepts and sanitizes non-finite fields");
        const AmbientEmitter* found = rt.findEmitter("bad_em");
        check(found != nullptr &&
                  found->params.position.x == 0.0f &&
                  found->params.position.y == 0.0f &&
                  found->params.position.z == 0.0f &&
                  found->params.minDistance == 2.0f &&
                  found->params.maxDistance == 120.0f &&
                  found->params.rolloffFactor == 1.0f &&
                  found->params.baseGain == 0.0f &&
                  found->intervalSec == 0.0,
              "addEmitter sanitizes non-finite position/range/rolloff/gain/interval");

        check(rt.registerMapSoundEmitter("inv_em", "emit_test", Vec3{0.0f, 0.0f, 0.0f},
                                         false, 200.0f, 100.0f, 5.0, 0.5f),
              "registerMapSoundEmitter handles inverted min/max distance");
        const AmbientEmitter* invFound = rt.findEmitter("inv_em");
        check(invFound != nullptr &&
                  invFound->params.minDistance == 200.0f &&
                  invFound->params.maxDistance >= invFound->params.minDistance,
              "registerMapSoundEmitter keeps maxDistance >= minDistance when minDistance > 120");

        pp::hud::HudSnapshot snap{};
        rt.update(snap, posInf);
        rt.update(snap, nanVal);

        SpatialSoundParams sp{};
        sp.positional = false;
        sp.baseGain = 0.5f;
        sp.loop = true;
        const VoiceHandle emitVoice = mixer.play(*rt.bank().findClip("emit_test"), sp);
        check(emitVoice != kInvalidVoice,
              "play emit_test for negative seek clamp check");
        std::string msg;
        check(rt.executeConsoleCommand("sound seek all -5", &msg) &&
                  msg.find("pos=0.00s") != std::string::npos,
              "sound seek all clamps negative seconds to pos=0.00s in output");
        check(rt.executeConsoleCommand("sound fade all -5 0", &msg) &&
                  msg.find("target=0.00") != std::string::npos &&
                  near(mixer.voiceGain(emitVoice), 0.0f, 1e-4f),
              "sound fade all clamps negative target gain to 0.0");
        check(rt.executeConsoleCommand("sound fade all 10 0", &msg) &&
                  msg.find("target=2.00") != std::string::npos &&
                  near(mixer.voiceGain(emitVoice), 2.0f, 1e-4f),
              "sound fade all clamps excessive target gain to 2.0");

        // WeatherElement minElements/maxElements clamping against overflow/negatives.
        const std::string weatherText =
            "object WeatherElementRain\n"
            "{\n"
            "  set LoopSound \"Ambient:rain\"\n"
            "  set MinElements -50\n"
            "  set MaxElements 999999999999\n"
            "}\n";
        const auto weatherDoc = pp::sss::parse(weatherText);
        const auto wcfg = parseWeatherAudioConfig(weatherDoc);
        const WeatherElementAudio* rainElem = wcfg.findElement("WeatherElementRain");
        check(rainElem != nullptr &&
                  rainElem->minElements == 0 &&
                  rainElem->maxElements == std::numeric_limits<std::int32_t>::max(),
              "parseWeatherAudioConfig clamps minElements/maxElements to [0, INT32_MAX]");

        // sound format rejects negative and >UINT16_MAX channel/bit values.
        check(!rt.executeConsoleCommand("sound format -44100 2 16", &msg),
              "sound format rejects negative sample rate");
        check(!rt.executeConsoleCommand("sound format 44100 65536 16", &msg),
              "sound format rejects channels > UINT16_MAX");
        check(!rt.executeConsoleCommand("sound format 44100 2 70000", &msg),
              "sound format rejects bits > UINT16_MAX");
        check(rt.executeConsoleCommand("sound format 44100 2 16", &msg),
              "sound format accepts valid 44100 2 16");

        // voice-ID parsing rejects leading signs and uint64 overflow without throwing.
        check(!rt.executeConsoleCommand("sound stop -1", &msg) &&
                  msg.find(kMsgStopNotFoundPrefix) != std::string::npos,
              "sound stop rejects negative voice id");
        check(!rt.executeConsoleCommand("sound stop +1", &msg) &&
                  msg.find(kMsgStopNotFoundPrefix) != std::string::npos,
              "sound stop rejects leading plus voice id");
        check(!rt.executeConsoleCommand("sound stop 99999999999999999999", &msg) &&
                  msg.find(kMsgStopNotFoundPrefix) != std::string::npos,
              "sound stop rejects overflowing voice id");
        check(!rt.executeConsoleCommand("sound pause 99999999999999999999", &msg),
              "sound pause rejects overflowing voice id");
        check(!rt.executeConsoleCommand("sound info 99999999999999999999", &msg),
              "sound info rejects overflowing voice id");

        // hud_optics readout clamping on huge finite floats.
        check(pp::hud::computeEquipReadoutValue(false, 0, 1e20f) == std::numeric_limits<int>::max(),
              "computeEquipReadoutValue clamps +1e20f to INT_MAX");
        check(pp::hud::computeEquipReadoutValue(false, 0, -1e20f) == std::numeric_limits<int>::min(),
              "computeEquipReadoutValue clamps -1e20f to INT_MIN");
        check(pp::hud::dispatchEquipAmmoReadout(false, 0, 1e20f) == std::numeric_limits<int>::max(),
              "dispatchEquipAmmoReadout clamps +1e20f to INT_MAX");
        check(pp::hud::dispatchEquipAmmoReadout(false, 0, -1e20f) == std::numeric_limits<int>::min(),
              "dispatchEquipAmmoReadout clamps -1e20f to INT_MIN");

        // Hex-float token rejection in SoundRuntime and HudRuntime.
        check(!rt.executeConsoleCommand("sound fade all 0x1p0 0", &msg),
              "sound fade rejects hex float gain token 0x1p0");
        check(!rt.executeConsoleCommand("sound fade all -0x1p2 0", &msg),
              "sound fade rejects signed hex float gain token -0x1p2");
        check(!rt.executeConsoleCommand("sound fade all 0.5 0X1p0", &msg),
              "sound fade rejects uppercase hex float duration token 0X1p0");

        pp::hud::HudRuntime hudRt;
        check(!hudRt.executeConsoleCommand("setclhuddepth 0x1p0"),
              "HudRuntime rejects hex float token on float command");
        check(!hudRt.executeConsoleCommand("cl_huddepth 0x1p0"),
              "HudRuntime rejects hex float token on cl_huddepth");
        check(hudRt.executeConsoleCommand("cl_hud ON") && hudRt.config().clHud,
              "HudRuntime accepts mixed-case boolean ON");
        check(hudRt.executeConsoleCommand("cl_hud False") && !hudRt.config().clHud,
              "HudRuntime accepts mixed-case boolean False");

        // Hex-float token rejection parity in AudioBusController, weather_audio, and script_audio.
        pp::audio::AudioBusController busCtrl;
        std::string busMsg;
        check(!busCtrl.executeCommand("bus master 0x1p0", &busMsg),
              "AudioBusController rejects hex float gain token 0x1p0");
        check(!busCtrl.executeCommand("set duck -0x1p0", &busMsg),
              "AudioBusController rejects signed hex float duck token -0x1p0");
        check(!busCtrl.executeCommand("snd_music 0X1p0", &busMsg),
              "AudioBusController rejects uppercase hex float music token 0X1p0");

        constexpr const char* kHexWeather = R"(
object Weather
{
    set Thunder00 "0x1p0:1.0:[Weather:thunder_hex_min]"
    set Thunder01 "0.0:0X1p0:[Weather:thunder_hex_max]"
    set Thunder02 "0.8:0.2:[Weather:thunder_inv]"
    set Thunder03 "0.2:0.8:[Weather:thunder_ok]"
}
object WeatherElementInverted:WeatherElement
{
    set MinElements 200
    set MaxElements 50
}
)";
        const auto hexWeather = pp::audio::parseWeatherAudioConfig(pp::sss::parse(kHexWeather));
        check(hexWeather.thunder.size() == 1 && hexWeather.thunder[0].soundStem == "thunder_ok",
              "parseWeatherAudioConfig rejects hex float and inverted thunder bounds");
        const auto* invElem = hexWeather.findElement("WeatherElementInverted");
        check(invElem != nullptr && invElem->minElements == 200 && invElem->maxElements == 200,
              "parseWeatherAudioConfig normalizes maxElements >= minElements");

        constexpr const char* kHexDino = R"(
object HexDino
{
    set DeathDropSoundDelay "0x1p0"
    set DeathSound00 "[Dino:hex_die]"
}
)";
        const auto hexDinos = pp::audio::parseDinoAudio(pp::sss::parse(kHexDino));
        check(hexDinos.size() == 1 && near(hexDinos[0].deathDropSoundDelaySec, 0.0f),
              "parseDinoAudio rejects hex float DeathDropSoundDelay string");
    }

    // BitmapFontAtlas::populateDigitsFromCatalog rejects non-positive/non-finite scale.
    {
        using namespace pp::hud;
        HudSpriteCatalog synthCatalog;
        for (int d = 0; d <= 9; ++d) {
            synthCatalog.addEntry({"hud_icon_" + std::to_string(d), "", 64, 64, 1, true});
        }
        BitmapFontAtlas atlas = BitmapFontAtlas::makeDefaultLarge();
        const float origLineHeight = atlas.lineHeight(1.0f);
        check(atlas.populateDigitsFromCatalog(synthCatalog, 0.0f) == 0,
              "populateDigitsFromCatalog rejects zero scale");
        check(atlas.populateDigitsFromCatalog(synthCatalog, -0.5f) == 0,
              "populateDigitsFromCatalog rejects negative scale");
        check(atlas.populateDigitsFromCatalog(synthCatalog, nanVal) == 0,
              "populateDigitsFromCatalog rejects NaN scale");
        check(near(atlas.lineHeight(1.0f), origLineHeight),
              "populateDigitsFromCatalog preserves fallback metrics on rejected scale");
    }

    // computeTsuKeyLegend sanitizes non-finite and negative geometry.
    {
        using namespace pp::hud;
        TsuKeyLegendConfig badCfg{};
        badCfg.x = nanVal;
        badCfg.y = posInf;
        badCfg.width = -40.0f;
        badCfg.rowHeight = nanVal;
        badCfg.iconSize = -8.0f;
        const auto legend = computeTsuKeyLegend(badCfg);
        check(std::isfinite(legend.bounds.x) && std::isfinite(legend.bounds.y) &&
                  legend.bounds.x == 0.0f && legend.bounds.y == 0.0f &&
                  legend.bounds.w == 0.0f && std::isfinite(legend.bounds.h) &&
                  legend.bounds.h >= 0.0f,
              "computeTsuKeyLegend sanitizes non-finite/negative config bounds");
        bool allSpritesFinite = true;
        for (const auto& sp : legend.sprites) {
            if (!std::isfinite(sp.rect.x) || !std::isfinite(sp.rect.y) ||
                !std::isfinite(sp.rect.w) || !std::isfinite(sp.rect.h) ||
                sp.rect.w < 0.0f || sp.rect.h < 0.0f) {
                allSpritesFinite = false;
            }
        }
        check(allSpritesFinite, "computeTsuKeyLegend emits only finite non-negative sprites");
        bool allTextsFinite = true;
        for (const auto& t : legend.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) {
                allTextsFinite = false;
            }
        }
        check(allTextsFinite, "computeTsuKeyLegend emits only finite text coordinates");
    }

    // BitmapFontMetrics::measureTextWidth rejects negative/non-finite glyph metrics.
    {
        using namespace pp::hud;
        BitmapFontMetrics badFont{};
        badFont.glyphWidth = -12.0f;
        badFont.advanceX = nanVal;
        check(badFont.measureTextWidth("A") == 0.0f,
              "measureTextWidth clamps negative glyphWidth to 0 for single char");
        check(badFont.measureTextWidth("ABC") == 0.0f,
              "measureTextWidth clamps negative glyphWidth and NaN advanceX to 0");
        badFont.glyphWidth = 8.0f;
        badFont.advanceX = -4.0f;
        check(near(badFont.measureTextWidth("ABC"), 8.0f),
              "measureTextWidth clamps negative advanceX to 0");
    }

    // computeHudLayout and CallBoxState::buildLayout sanitize font metrics & anchor rects.
    {
        using namespace pp::hud;
        HudConfig badHudCfg{};
        badHudCfg.viewportWidth = 800.0f;
        badHudCfg.viewportHeight = 600.0f;
        badHudCfg.clHud = true;
        badHudCfg.clAmmoString = true;
        badHudCfg.font.glyphWidth = -10.0f;
        badHudCfg.font.glyphHeight = nanVal;
        badHudCfg.font.advanceX = posInf;
        badHudCfg.font.lineSpacing = -16.0f;

        HudSnapshot snap{};
        snap.weapon.name = "Rifle";
        snap.weapon.ammoInMag = 5;
        snap.weapon.ammoReserve = 20;
        snap.equipment.push_back({0, "Binoculars", true, true, 1.0f});
        snap.callboxActive = true;
        snap.callboxText = "READY";
        snap.showHudTime = true;
        snap.missionTimeSeconds = 42.0f;
        snap.binocTarget = {true, "RAPTOR", 50.0f, 90.0f, 4.0f};
        snap.areaLimitations = {true, 50.0f, 50.0f, 50.0f};

        const HudLayout hudLayout = computeHudLayout(badHudCfg, snap);
        bool allHudTextsFinite = true;
        for (const auto& t : hudLayout.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) {
                allHudTextsFinite = false;
            }
        }
        check(allHudTextsFinite,
              "computeHudLayout emits finite text coordinates on bad font metrics");

        CallBoxState cb;
        cb.setTargets(makeDefaultCallBoxTargets());
        cb.equip();
        HudScreenAnchors badAnchors{};
        badAnchors.hudCallbox = {nanVal, posInf, -50.0f, nanVal};
        const CallBoxLayout cbLayout = cb.buildLayout(badHudCfg, badAnchors);
        check(cbLayout.visible &&
                  std::isfinite(cbLayout.anchorRect.x) &&
                  std::isfinite(cbLayout.anchorRect.y) &&
                  cbLayout.anchorRect.x == 0.0f &&
                  cbLayout.anchorRect.y == 0.0f &&
                  cbLayout.anchorRect.w == 0.0f &&
                  cbLayout.anchorRect.h == 0.0f,
              "CallBoxState::buildLayout sanitizes non-finite/negative anchor rect");
        bool allCbTextsFinite = true;
        for (const auto& t : cbLayout.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) {
                allCbTextsFinite = false;
            }
        }
        check(allCbTextsFinite,
              "CallBoxState::buildLayout emits finite text coordinates on bad font metrics");
    }

    // OpticsState::buildOverlayLayout must sanitize non-finite lineSpacing (+Inf/NaN/neg).
    {
        pp::hud::OpticsState optics;
        optics.setBinoc(true, false);
        optics.setTargetTelemetry(true, "Raptor", 42.0f, 90.0f);
        pp::hud::BitmapFontMetrics infFont;
        infFont.lineSpacing = std::numeric_limits<float>::infinity();
        const auto overlayInf = optics.buildOverlayLayout(1024.0f, 768.0f, infFont);
        check(overlayInf.texts.size() == 3,
              "buildOverlayLayout emits 3 telemetry lines with target");
        bool allOpticsFinite = true;
        for (const auto& t : overlayInf.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) {
                allOpticsFinite = false;
            }
        }
        check(allOpticsFinite,
              "buildOverlayLayout emits finite text coordinates when lineSpacing is +Inf");
        check(std::fabs((overlayInf.texts[1].y - overlayInf.texts[0].y) - 14.0f) < 1e-4f,
              "buildOverlayLayout falls back to 14.0f lineStep when lineSpacing is +Inf");

        pp::hud::BitmapFontMetrics nanFont;
        nanFont.lineSpacing = std::numeric_limits<float>::quiet_NaN();
        const auto overlayNan = optics.buildOverlayLayout(1024.0f, 768.0f, nanFont);
        check(overlayNan.texts.size() == 3 && std::isfinite(overlayNan.texts[2].y) &&
                  std::fabs((overlayNan.texts[2].y - overlayNan.texts[1].y) - 14.0f) < 1e-4f,
              "buildOverlayLayout falls back to 14.0f lineStep when lineSpacing is NaN");
    }

    // buildGameInfoPanel must remain finite under bad font metrics, elapsedSeconds, and trophyWeightKg.
    {
        pp::hud::HudDialogContent content;
        content.title = "TEST";
        content.bodyLines = {"Alpha beta gamma delta"};
        content.showStats = true;
        content.elapsedSeconds = std::numeric_limits<float>::quiet_NaN();
        content.trophyWeightKg = std::numeric_limits<float>::infinity();
        content.font.glyphWidth = -5.0f;
        content.font.advanceX = std::numeric_limits<float>::quiet_NaN();
        content.font.lineSpacing = std::numeric_limits<float>::infinity();
        const auto panel = pp::hud::buildGameInfoPanel(
            1024.0f, 768.0f, pp::hud::ScreenLayoutSlot::MissionDialog, content);
        bool allFinite = std::isfinite(panel.bounds.x) && std::isfinite(panel.bounds.y) &&
                         std::isfinite(panel.bounds.w) && std::isfinite(panel.bounds.h);
        for (const auto& t : panel.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) {
                allFinite = false;
            }
        }
        check(allFinite,
              "buildGameInfoPanel emits finite bounds and text coords on bad metrics/stats");
    }

    // HudRuntime hardening: setHudDepth, NaN health reset, partial bad dialog font,
    // and diagnostic formatter sanitization on mutated config fields.
    {
        pp::hud::HudRuntime rt;
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float posInf = std::numeric_limits<float>::infinity();
        rt.setHudDepth(nanVal);
        check(rt.hudDepth() == 0.0f, "HudRuntime::setHudDepth sanitizes NaN to 0.0");
        rt.setHudDepth(posInf);
        check(rt.hudDepth() == 0.0f, "HudRuntime::setHudDepth sanitizes +Inf to 0.0");
        rt.setHudDepth(1.5f);
        check(std::fabs(rt.hudDepth() - 1.5f) < 1e-4f,
              "HudRuntime::setHudDepth preserves finite values");

        // NaN health must trigger dead-player reset (clear optics/callbox/pending equip).
        rt.executeConsoleCommand("usebinoculars 1");
        rt.executeConsoleCommand("callbox on");
        rt.executeConsoleCommand("usebait");
        pp::hud::HudSnapshot nanHealthSnap;
        nanHealthSnap.vitals.health = nanVal;
        const pp::hud::HudFrameOutput deadOut = rt.update(nanHealthSnap, 0.1);
        check(rt.optics().mode() == pp::hud::OpticsMode::None,
              "HudRuntime::update clears optics when health is NaN");
        check(!rt.callBox().isEquipped(),
              "HudRuntime::update unequips callbox when health is NaN");
        check(deadOut.equipmentUseEvents.empty(),
              "HudRuntime::update clears pending equipment events when health is NaN");

        // Partial bad dialog font (valid glyphWidth, bad height/advanceX/lineSpacing).
        pp::hud::HudSnapshot aliveSnap;
        aliveSnap.vitals.health = 100.0f;
        pp::hud::HudRuntimeInputs badDialogInputs;
        badDialogInputs.showGameInfoDialog = true;
        badDialogInputs.dialogContent.title = "PARTIAL";
        badDialogInputs.dialogContent.bodyLines = {"Hello world"};
        badDialogInputs.dialogContent.font.glyphWidth = 7.0f;
        badDialogInputs.dialogContent.font.glyphHeight = -4.0f;
        badDialogInputs.dialogContent.font.advanceX = nanVal;
        badDialogInputs.dialogContent.font.lineSpacing = posInf;
        const pp::hud::HudFrameOutput dlgOut = rt.update(aliveSnap, 0.1, badDialogInputs);
        bool dlgFinite = dlgOut.hasDialogPanel &&
                         std::isfinite(dlgOut.dialogPanel.bounds.w) &&
                         std::isfinite(dlgOut.dialogPanel.bounds.h);
        for (const auto& t : dlgOut.dialogPanel.texts) {
            if (!std::isfinite(t.x) || !std::isfinite(t.y)) dlgFinite = false;
        }
        check(dlgFinite,
              "HudRuntime::update sanitizes partial bad dialogContent.font fields");

        // Mutated config fields must not leak nan/inf/negative values into formatters.
        rt.config().viewportWidth = nanVal;
        rt.config().viewportHeight = -10.0f;
        rt.config().radarRange = posInf;
        rt.config().font.glyphWidth = -2.0f;
        rt.config().font.glyphHeight = nanVal;
        rt.config().font.advanceX = posInf;
        rt.config().font.lineSpacing = -8.0f;
        const std::string anchorsStr = rt.formatAnchors();
        const std::string fontsStr = rt.formatFonts();
        const std::string radarStr = rt.formatRadar();
        check(anchorsStr.find("viewport=0.0x0.0") != std::string::npos,
              "HudRuntime::formatAnchors sanitizes non-finite/negative viewport");
        check(fontsStr.find("config.font=0.00x0.00 adv=0.00 line=0.00") != std::string::npos,
              "HudRuntime::formatFonts sanitizes non-finite/negative config.font");
        check(radarStr.find("range=0.0") != std::string::npos,
              "HudRuntime::formatRadar sanitizes non-finite radarRange");
    }

    // AudioMixer & SoundRuntime non-finite/negative input hardening.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float posInf = std::numeric_limits<float>::infinity();

        pp::audio::NullAudioBackend nullBackend;
        nullBackend.setMasterGain(0.75f);
        nullBackend.setMasterGain(nanVal);
        check(std::fabs(nullBackend.masterGain() - 0.75f) < 1e-4f,
              "NullAudioBackend::setMasterGain ignores NaN");
        nullBackend.setMasterGain(-2.0f);
        check(nullBackend.masterGain() == 0.0f,
              "NullAudioBackend::setMasterGain clamps negative gain to 0.0");

        pp::audio::ListenerState badListener{};
        badListener.right = pp::audio::Vec3{posInf, 0.0f, 0.0f};
        pp::audio::SpatialSoundParams sp{};
        sp.position = pp::audio::Vec3{10.0f, 0.0f, 0.0f};
        sp.minDistance = posInf;
        sp.maxDistance = posInf;
        sp.rolloffFactor = nanVal;
        const pp::audio::SpatialGainResult gains =
            pp::audio::computeSpatialGains(badListener, sp);
        check(std::isfinite(gains.attenuation) && std::isfinite(gains.pan) &&
                  std::fabs(gains.pan) < 1e-4f,
              "computeSpatialGains sanitizes +Inf min/maxDistance and right vector");

        pp::audio::SoftwareAudioMixer mixer(44100);
        mixer.setMasterGain(0.8f);
        mixer.setMasterGain(nanVal);
        check(std::fabs(mixer.masterGain() - 0.8f) < 1e-4f,
              "SoftwareAudioMixer::setMasterGain ignores NaN");

        pp::audio::AudioClip clip{};
        clip.stem = "hardening_test";
        clip.sampleRate = 44100;
        clip.pcm = {0, 1000, -1000, 0};
        pp::audio::SpatialSoundParams badParams{};
        badParams.position = pp::audio::Vec3{nanVal, 0.0f, 0.0f};
        badParams.minDistance = -5.0f;
        badParams.maxDistance = nanVal;
        badParams.rolloffFactor = -1.0f;
        badParams.baseGain = posInf;
        badParams.playbackRate = nanVal;
        const pp::audio::VoiceHandle vh = mixer.play(clip, badParams);
        check(vh != pp::audio::kInvalidVoice,
              "SoftwareAudioMixer::play accepts and sanitizes non-finite params");
        check(std::fabs(mixer.voicePlaybackRate(vh) - 1.0f) < 1e-4f,
              "SoftwareAudioMixer::play falls back to 1.0 playbackRate on NaN");
        check(mixer.voiceGain(vh) == 0.0f,
              "SoftwareAudioMixer::play sanitizes +Inf baseGain to 0.0");

        pp::audio::SoundRuntime srt(mixer);
        pp::hud::HudSnapshot nanHealthSnap;
        nanHealthSnap.vitals.health = nanVal;
        nanHealthSnap.areaLimitations.valid = true;
        nanHealthSnap.areaLimitations.soundPct = nanVal;
        srt.update(nanHealthSnap, 0.05);
        const std::string statusStr = srt.formatSoundStatus();
        check(statusStr.find("area_sound_pct=100.0") != std::string::npos,
              "SoundRuntime::formatSoundStatus sanitizes NaN area_sound_pct");

        pp::hud::HudSnapshot badPosSnap;
        badPosSnap.viewerX = nanVal;
        badPosSnap.viewerZ = posInf;
        badPosSnap.vitals.health = 100.0f;
        srt.update(badPosSnap, 0.0);
        const std::string listenerStr = srt.formatListenerStatus();
        check(listenerStr.find("nan") == std::string::npos &&
                  listenerStr.find("inf") == std::string::npos,
              "SoundRuntime::formatListenerStatus sanitizes non-finite listener");
    }

    // HudAudioDispatcher, WeatherAudioController, and AudioBusController hardening.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float posInf = std::numeric_limits<float>::infinity();

        pp::audio::HudAudioDispatcher disp;
        pp::hud::HudSnapshot nanSnap;
        nanSnap.vitals.health = nanVal;
        nanSnap.viewerX = nanVal;
        nanSnap.viewerZ = posInf;
        pp::audio::HudAudioTriggers trig;
        trig.dryFireAttempt = true;
        trig.footstep = true;
        trig.tsuOn = true;
        trig.boneCrunch = true; // still emits even when dead, with sanitized pos
        const auto evs = disp.diff(nanSnap, trig);
        check(evs.size() == 1 && evs[0].cueId == pp::audio::kPlayerCueBoneCrunch,
              "HudAudioDispatcher::diff treats NaN health as dead");
        check(!evs.empty() && evs[0].params.position.x == 0.0f &&
                  evs[0].params.position.z == 0.0f,
              "HudAudioDispatcher::diff sanitizes non-finite viewer position");

        pp::audio::WeatherAudioConfig wcfg;
        pp::audio::WeatherElementAudio we;
        we.name = "WeatherElementRain";
        we.loopSoundStem = "rain";
        we.loopMinVolumeMb = -2000;
        we.minElements = 10;
        we.maxElements = 100;
        wcfg.elements.push_back(we);
        pp::audio::WeatherAudioController wctrl(wcfg);
        pp::audio::AudioBank wbank;
        wbank.addClip(makeConstClip("rain", 22050, 32, 1000));
        pp::audio::SoftwareAudioMixer wmixer(44100);
        check(wctrl.setActiveElement(wmixer, wbank, "WeatherElementRain", 50.0f, 0.5f),
              "WeatherAudioController starts loop for hardening check");
        wctrl.updateElementCount(50.0f, &wmixer, nanVal);
        check(std::fabs(wctrl.currentGainScale() - 0.5f) < 1e-4f,
              "WeatherAudioController::updateElementCount preserves gainScale on NaN");
        wctrl.setActiveElement(wmixer, wbank, "WeatherElementRain", 50.0f, nanVal);
        check(wctrl.currentGainScale() == 0.0f,
              "WeatherAudioController::setActiveElement clamps NaN gainScale to 0.0");

        pp::audio::AudioBusController bus;
        bus.setBusGain(pp::audio::AudioBus::Sfx, -1.0f);
        check(bus.busGain(pp::audio::AudioBus::Sfx) == 0.0f,
              "AudioBusController::setBusGain clamps negative gain to 0.0");
        bus.setBusGain(pp::audio::AudioBus::Ambient, nanVal);
        check(bus.busGain(pp::audio::AudioBus::Ambient) == 0.0f,
              "AudioBusController::setBusGain clamps NaN gain to 0.0");
        bus.setDuckActive(true);
        bus.updateDuck(std::numeric_limits<double>::quiet_NaN());
        check(std::fabs(bus.currentDuckGain() - 1.0f) < 1e-4f,
              "AudioBusController::updateDuck ignores NaN dtSec");
    }

    // ScheduledSoundQueue and AudioHudSession hardening.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float posInf = std::numeric_limits<float>::infinity();

        pp::audio::AudioBank qbank;
        qbank.addClip(makeConstClip("drop01", 22050, 32, 1000));
        pp::audio::AudioCueTable qcues;
        qcues.bind("dino:raptor:deathdrop", "drop01");
        pp::audio::SoftwareAudioMixer qmixer(44100);
        pp::audio::ListenerState qlistener{};

        pp::audio::ScriptAudioConfig scfg;
        pp::audio::DinoAudioEntry dino{};
        dino.name = "Raptor";
        dino.deathDropSoundDelaySec = posInf;
        scfg.dinos.push_back(dino);

        pp::audio::ScheduledSoundQueue sq;
        pp::audio::SpatialSoundParams badSp{};
        badSp.position = pp::audio::Vec3{nanVal, 1.0f, posInf};
        badSp.baseGain = posInf;
        sq.scheduleDinoDeathDrop(scfg, "Raptor", badSp);
        const auto fired = sq.tick(0.0, qmixer, qbank, qcues, qlistener);
        check(fired.size() == 1 && fired[0].ok() &&
                  fired[0].gains.leftGain == 0.0f &&
                  fired[0].gains.rightGain == 0.0f,
              "ScheduledSoundQueue sanitizes +Inf death drop delay, position, and baseGain");

        pp::audio::SoftwareAudioMixer smixer(44100);
        pp::audio::AudioHudSession sess(smixer);
        sess.resetDeployables(-3, -2);
        check(sess.dinoBaitState().remainingCount == 0 &&
                  sess.stasisMineState().remainingCount == 0,
              "AudioHudSession::resetDeployables clamps negative counts to 0");
        sess.resetDeployables(2, 1);
        const pp::audio::Vec3 badMinePos{nanVal, posInf, -posInf};
        sess.deployStasisMine(static_cast<std::uintptr_t>(0x5555), nullptr, &badMinePos);
        check(sess.stasisMinePosition().x == 0.0f &&
                  sess.stasisMinePosition().y == 0.0f &&
                  sess.stasisMinePosition().z == 0.0f,
              "AudioHudSession::deployStasisMine sanitizes non-finite deployPosition");
    }

    // script_audio parser hardening: reject placeholder/whitespace refs and orphan stems.
    {
        const char* kEquipBad =
            "object BadEquip {\n"
            "  set Sound_Use \"none\"\n"
            "  set Sound_NoAmmo \"   \"\n"
            "}\n"
            "object GoodEquip {\n"
            "  set Sound_Use \"[Weapon:ps-rifle01]\"\n"
            "  set Sound_NoAmmo \"null\"\n"
            "}\n";
        const auto equipEntries = pp::audio::parseEquipAudio(pp::sss::parse(kEquipBad));
        check(equipEntries.size() == 1 && equipEntries[0].name == "GoodEquip" &&
                  equipEntries[0].soundUseStem == "ps-rifle01" &&
                  equipEntries[0].soundNoAmmoStem.empty(),
              "parseEquipAudio ignores none/null/whitespace sound refs");

        const char* kDinoBad =
            "object OrphanDino {\n"
            "  set FootSound00 \"[Cat:]\"\n"
            "  set SplashSound00 \"[]\"\n"
            "}\n";
        const auto dinoEntries = pp::audio::parseDinoAudio(pp::sss::parse(kDinoBad));
        check(dinoEntries.empty(),
              "parseDinoAudio skips foot/splash refs with empty extracted stem");

        const char* kProjBad =
            "object BadProj {\n"
            "  set Sound00 \"   :[Projectile:hit01]\"\n"
            "  set Sound01 \"dirt wood:[Projectile:hit02]\"\n"
            "  set Sound02 \" dirt :[Projectile:hit03]\"\n"
            "}\n";
        const auto projEntries = pp::audio::parseProjectileCollisionAudio(pp::sss::parse(kProjBad));
        check(projEntries.size() == 1 &&
                  projEntries[0].stemsByMaterial.size() == 1 &&
                  projEntries[0].stemsByMaterial.count("dirt") == 1 &&
                  projEntries[0].stemsByMaterial.at("dirt")[0] == "hit03",
              "parseProjectileCollisionAudio trims valid material and rejects blank/spaced material");
    }

    // HUD screens and layout hardening: trailing tokens, NaN viewport, negative ammo, empty stem suffix.
    {
        pp::hud::ScreenLayoutCommand cmd{};
        check(!pp::hud::parseLayoutCommand("layout s gameinfo screens.scr:windialog extra", cmd),
              "parseLayoutCommand rejects unexpected trailing tokens");

        pp::hud::HudScreenState scr;
        scr.setBinocVisible(true, nanVal);
        check(scr.isVisible(pp::hud::ScreenLayoutSlot::BinocInfoLowRes) &&
                  !scr.isVisible(pp::hud::ScreenLayoutSlot::BinocInfoHiRes),
              "HudScreenState::setBinocVisible falls back to low-res on NaN viewport");

        pp::hud::HudConfig cfg{};
        cfg.clAmmoString = true;
        pp::hud::HudSnapshot snap{};
        snap.weapon.name = "Rifle";
        snap.weapon.ammoInMag = -4;
        snap.weapon.ammoReserve = -12;
        const auto layout = pp::hud::computeHudLayout(cfg, snap);
        bool sawClampedAmmo = false;
        for (const auto& t : layout.texts) {
            if (t.id == "hud_ammo_text") {
                sawClampedAmmo = (t.text == "Rifle 0/0");
                break;
            }
        }
        check(sawClampedAmmo, "computeHudLayout clamps negative ammo counts in hud_ammo_text");

        check(pp::hud::HudSpriteCatalog::normalizeStxStem("0123-.stx") == "0123-",
              "normalizeStxStem preserves numeric prefix when nothing follows dash");
    }

    // audio_mixer, hud_callbox, and hud_optics hardening.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        pp::audio::SoftwareAudioMixer mixer(44100);
        const auto clip = makeConstClip("seek_overflow", 44100, 64, 1000);
        pp::audio::SpatialSoundParams sp{};
        sp.loop = true;
        const auto h = mixer.play(clip, sp);
        check(mixer.setVoicePositionSec(h, 1e308) &&
                  std::isfinite(mixer.voicePositionSec(h)) &&
                  mixer.voicePositionSec(h) == 0.0,
              "setVoicePositionSec avoids NaN when seconds*sampleRate overflows on loop");

        pp::hud::CallBoxState cb;
        cb.setTargets(pp::hud::makeDefaultCallBoxTargets());
        check(!cb.executeCommand("usecallbox on extra"),
              "CallBoxState::executeCommand rejects trailing tokens on usecallbox");
        check(!cb.executeCommand("callbox next extra"),
              "CallBoxState::executeCommand rejects trailing tokens on callbox next");
        check(!cb.executeCommand("callbox select TRex extra"),
              "CallBoxState::executeCommand rejects trailing tokens on callbox select");

        pp::hud::HudConfig cbCfg{};
        pp::hud::HudScreenAnchors badAnchors{};
        badAnchors.hudCallbox = pp::hud::HudRect{nanVal, nanVal, -5.0f, nanVal};
        const auto hiddenCb = cb.buildLayout(cbCfg, badAnchors);
        check(!hiddenCb.visible && hiddenCb.anchorRect.x == 0.0f &&
                  hiddenCb.anchorRect.y == 0.0f &&
                  hiddenCb.anchorRect.w == 0.0f &&
                  hiddenCb.anchorRect.h == 0.0f,
              "CallBoxState::buildLayout sanitizes anchorRect even when hidden");

        check(pp::hud::evaluateEquipUseGate(true, nanVal, 1.0f, 5, 10.0f, 1.0f) ==
                  pp::hud::EquipUseGateOutcome::BlockedCooldown,
              "evaluateEquipUseGate blocks on NaN cooldownTimer");
        check(pp::hud::evaluateEquipUseGate(false, 2.0f, 1.0f, 0, nanVal, 1.0f) ==
                  pp::hud::EquipUseGateOutcome::BlockedLowEnergy,
              "evaluateEquipUseGate blocks on NaN currentEnergy");

        // SoundRuntime::executeConsoleCommand("sound range") rejects negative/inverted ranges.
        {
            pp::audio::SoftwareAudioMixer rangeMixer;
            pp::audio::SoundRuntime rangeRt(rangeMixer);
            pp::audio::AudioClip clip{};
            clip.stem = "range_clip";
            clip.sampleRate = 22050;
            clip.channels = 1;
            clip.pcm.assign(22050, 1000);
            rangeRt.bank().addClip(clip);
            std::string msg;
            pp::audio::SpatialSoundParams sp{};
            sp.positional = true;
            sp.loop = true;
            const auto res = rangeRt.playCueById("range_clip", sp, &msg);
            check(res.ok(), "range hardening clip plays");
            const std::string hStr = std::to_string(res.handle);
            check(!rangeRt.executeConsoleCommand("sound range " + hStr + " -1 10", &msg),
                  "sound range rejects negative minDist");
            check(!rangeRt.executeConsoleCommand("sound range " + hStr + " 20 10", &msg),
                  "sound range rejects inverted minDist/maxDist");
            check(!rangeRt.executeConsoleCommand("sound range " + hStr + " 5 50 0", &msg),
                  "sound range rejects non-positive rolloff");
        }

        // ScheduledSoundQueue::schedule sanitizes NaN/negative range and rolloff.
        {
            pp::audio::ScheduledSoundQueue q;
            pp::audio::SpatialSoundParams sp{};
            sp.positional = true;
            sp.minDistance = nanVal;
            sp.maxDistance = -5.0f;
            sp.rolloffFactor = 0.0f;
            sp.baseGain = 1.0f;
            q.schedule("missing", 0.0, sp, pp::audio::AudioCueCategory::UiClick, 0);
            pp::audio::AudioBank qBank;
            pp::audio::AudioClip clip{};
            clip.stem = "click_ok";
            clip.sampleRate = 22050;
            clip.channels = 1;
            clip.pcm.assign(1000, 500);
            qBank.addClip(clip);
            pp::audio::AudioCueTable qCues;
            qCues.populateDefaultsFromBank(qBank);
            pp::audio::SoftwareAudioMixer qMixer;
            const pp::audio::ListenerState qListener{};
            const auto fired = q.tick(0.1, qMixer, qBank, qCues, qListener);
            check(fired.size() == 1, "ScheduledSoundQueue fires sanitized event");
            check(std::isfinite(fired[0].gains.attenuation) &&
                      std::isfinite(fired[0].gains.leftGain) &&
                      std::isfinite(fired[0].gains.rightGain),
                  "ScheduledSoundQueue sanitizes NaN/negative range and rolloff");
        }

        // BitmapFontAtlas::layoutTextBox rejects negative bounds dimensions.
        {
            const auto font = pp::hud::BitmapFontAtlas::makeDefaultSmall();
            pp::hud::TextBoxStyle style{};
            const auto negW = font.layoutTextBox("Hello", {0.0f, 0.0f, -10.0f, 20.0f}, style);
            check(negW.truncated && negW.textCommands.empty() && negW.lines.empty(),
                  "layoutTextBox rejects negative width");
            const auto negH = font.layoutTextBox("Hello", {0.0f, 0.0f, 50.0f, -5.0f}, style);
            check(negH.truncated && negH.textCommands.empty() && negH.lines.empty(),
                  "layoutTextBox rejects negative height");
        }

        // HudRuntime::executeConsoleCommand rejects trailing tokens and non-finite/hex floats.
        {
            pp::hud::HudRuntime hud;
            std::string msg;
            check(!hud.executeConsoleCommand("cl_hud 1 extra", &msg),
                  "HudRuntime rejects trailing token on cl_hud");
            check(!hud.executeConsoleCommand("set cl_fov 90 junk", &msg),
                  "HudRuntime rejects trailing token on set cl_fov");
            check(!hud.executeConsoleCommand("set cl_scopeindex 1 extra", &msg),
                  "HudRuntime rejects trailing token on set cl_scopeindex");
            check(!hud.executeConsoleCommand("cl_huddepth nan", &msg),
                  "HudRuntime rejects NaN cl_huddepth");
            check(!hud.executeConsoleCommand("cl_fov 0x1.0p4", &msg),
                  "HudRuntime rejects hex float cl_fov");
            check(hud.executeConsoleCommand("set cl_fov 80", &msg) && msg == "cl_fov=80.00",
                  "HudRuntime accepts exact-arity set cl_fov");
        }

        // SoftwareAudioMixer rejects zero sampleRate clip and handles zero-frame mix safely.
        {
            pp::audio::SoftwareAudioMixer mixer(44100);
            pp::audio::AudioClip badClip{};
            badClip.stem = "bad_zero_sr";
            badClip.sampleRate = 0;
            badClip.channels = 1;
            badClip.pcm.assign(64, 100);
            check(mixer.play(badClip, {}) == pp::audio::kInvalidVoice,
                  "SoftwareAudioMixer rejects zero sampleRate clip");
            std::vector<float> out;
            mixer.mixFloat(0, out);
            check(out.empty(), "SoftwareAudioMixer zero-frame mix returns empty buffer");
        }

        // WeatherAudioController resets loop gain state when backend.play() fails.
        {
            pp::audio::WeatherAudioConfig wcfg;
            pp::audio::WeatherElementAudio we;
            we.name = "WeatherElementRain";
            we.loopSoundStem = "rain";
            we.loopMinVolumeMb = -2000;
            we.minElements = 10;
            we.maxElements = 100;
            wcfg.elements.push_back(we);
            pp::audio::WeatherAudioController wctrl(wcfg);
            pp::audio::AudioBank wbank;
            wbank.addClip(makeConstClip("rain", 22050, 32, 1000));
            pp::audio::NullAudioBackend nullBackend;
            check(!wctrl.setActiveElement(nullBackend, wbank, "WeatherElementRain", 100.0f, 0.5f),
                  "WeatherAudioController::setActiveElement fails with NullAudioBackend");
            check(wctrl.activeElementName().empty() &&
                      wctrl.currentLoopMillibels() == pp::audio::kMinMillibels &&
                      wctrl.currentLoopGain() == 0.0f &&
                      wctrl.currentGainScale() == 1.0f,
                  "WeatherAudioController resets loop gain state after failed backend.play");
        }

        // AudioBusController::executeCommand rejects trailing tokens and non-finite/hex floats.
        {
            pp::audio::AudioBusController bus;
            std::string msg;
            check(!bus.executeCommand("bus sfx 0.5 extra", &msg),
                  "AudioBusController rejects trailing token on bus");
            check(!bus.executeCommand("duck 1 junk", &msg),
                  "AudioBusController rejects trailing token on duck");
            check(!bus.executeCommand("interfacemusic 1 extra", &msg),
                  "AudioBusController rejects trailing token on interfacemusic");
            check(!bus.executeCommand("snd_music 0.5 extra", &msg),
                  "AudioBusController rejects trailing token on snd_music");
            check(!bus.executeCommand("bus sfx nan", &msg),
                  "AudioBusController rejects NaN bus gain");
            check(!bus.executeCommand("bus sfx 0x1.0p0", &msg),
                  "AudioBusController rejects hex float bus gain");
        }

        // dispatchCallBoxEvents, WeaponLoopController, and dispatchPlayerSoundSlots
        // upper-clamp gainScale/gain > 1.0 to 1.0.
        {
            pp::audio::AudioBank bank;
            bank.addClip(makeConstClip("ws-railgun-loop", 44100, 32, 1000));
            bank.addClip(makeConstClip("test-roar", 44100, 32, 1000));
            bank.addClip(makeConstClip("player-pain01", 44100, 32, 1000));
            pp::audio::AudioCueTable cues;
            cues.bind(pp::audio::kWeaponCueRailgunLoop, "ws-railgun-loop");
            cues.bind(pp::audio::kPlayerCuePain, "player-pain01");
            pp::audio::SoftwareAudioMixer mixer(44100);
            pp::audio::ListenerState listener{};

            pp::audio::WeaponLoopController loop;
            check(loop.update(mixer, bank, cues, "railgun", listener, 5.0f) &&
                      std::fabs(loop.effectiveGain() - pp::audio::kWeaponLoopBaseGain) < 1e-6f,
                  "WeaponLoopController::update upper-clamps gainScale to 1.0");
            check(loop.updateGain(mixer, listener, 3.0f) &&
                      std::fabs(loop.effectiveGain() - pp::audio::kWeaponLoopBaseGain) < 1e-6f,
                  "WeaponLoopController::updateGain upper-clamps gainScale to 1.0");

            pp::audio::VoiceHandle activeLoop = pp::audio::kInvalidVoice;
            pp::hud::CallBoxAudioEvent ev{};
            ev.kind = pp::hud::CallBoxAudioEventKind::Roar;
            ev.stem = "test-roar";
            const auto cbRes = pp::audio::dispatchCallBoxEvents(
                mixer, bank, cues, {ev}, listener, activeLoop, 4.0f);
            check(cbRes.size() == 1 && cbRes[0].ok() &&
                      cbRes[0].gains.leftGain <= 1.0f &&
                      cbRes[0].gains.rightGain <= 1.0f,
                  "dispatchCallBoxEvents upper-clamps gainScale to 1.0");

            const auto playerRes = pp::audio::dispatchPlayerSoundSlots(
                mixer, bank, cues, {pp::audio::PlayerSoundSlot::Pain1}, listener, 4.0f);
            check(playerRes.size() == 1 && playerRes[0].ok() &&
                      playerRes[0].gains.leftGain <= 1.0f &&
                      playerRes[0].gains.rightGain <= 1.0f,
                  "dispatchPlayerSoundSlots upper-clamps gain to 1.0");
        }

        // ScheduledSoundQueue sanitizes huge minDistance and non-finite paramsTransform outputs.
        {
            pp::audio::AudioBank bank;
            bank.addClip(makeConstClip("test-sfx", 44100, 32, 1000));
            pp::audio::AudioCueTable cues;
            cues.bind("cue:sfx", "test-sfx");
            pp::audio::SoftwareAudioMixer mixer(44100);
            pp::audio::ListenerState listener{};
            pp::audio::ScheduledSoundQueue q;
            pp::audio::SpatialSoundParams huge{};
            huge.baseGain = 0.5f;
            huge.minDistance = 1e38f;
            huge.maxDistance = 1e38f;
            q.schedule("cue:sfx", 0.0, huge);
            const auto fired = q.tick(
                0.01, mixer, bank, cues, listener,
                [](pp::audio::SpatialSoundParams p) {
                    p.position.x = std::numeric_limits<float>::quiet_NaN();
                    p.baseGain = std::numeric_limits<float>::quiet_NaN();
                    p.minDistance = -5.0f;
                    p.maxDistance = std::numeric_limits<float>::infinity();
                    p.rolloffFactor = 0.0f;
                    return p;
                });
            check(fired.size() == 1 && fired[0].ok() &&
                      std::isfinite(fired[0].gains.leftGain) &&
                      std::isfinite(fired[0].gains.rightGain) &&
                      fired[0].gains.leftGain == 0.0f &&
                      fired[0].gains.rightGain == 0.0f,
                  "ScheduledSoundQueue sanitizes huge minDistance and NaN paramsTransform");
        }

        // AudioHudSession::executeConsoleCommand rejects trailing tokens.
        {
            pp::audio::SoftwareAudioMixer mixer(44100);
            pp::audio::AudioHudSession session(mixer);
            std::string msg;
            check(!session.executeConsoleCommand("session status extra", &msg),
                  "AudioHudSession rejects trailing token on session status");
            check(!session.executeConsoleCommand("session reset extra", &msg),
                  "AudioHudSession rejects trailing token on session reset");
            check(session.executeConsoleCommand("session stats", &msg),
                  "AudioHudSession accepts valid session stats command");
        }

        // SoundRuntime emitter distance sanitization and reset() cleanup.
        {
            pp::audio::SoftwareAudioMixer mixer(44100);
            pp::audio::SoundRuntime rt(mixer);
            pp::audio::AudioClip clip;
            clip.stem = "reset_test_clip";
            clip.sampleRate = 44100;
            clip.pcm.assign(44100, 0.25f);
            rt.bank().addClip(std::move(clip));

            pp::audio::AmbientEmitter em{};
            em.id = "huge_min";
            em.cueOrStem = "reset_test_clip";
            em.params.minDistance = 1e38f;
            em.params.maxDistance = std::numeric_limits<float>::quiet_NaN();
            check(rt.addEmitter(em), "SoundRuntime::addEmitter accepts huge minDistance");
            const auto* stored = rt.findEmitter("huge_min");
            check(stored != nullptr &&
                      std::isfinite(stored->params.maxDistance) &&
                      stored->params.maxDistance > stored->params.minDistance,
                  "SoundRuntime::addEmitter ensures maxDistance > minDistance for huge minDistance");

            std::string regMsg;
            check(rt.registerMapSoundEmitter(
                      "huge_map", "reset_test_clip", {0.0f, 0.0f, 0.0f}, true,
                      200.0f, 150.0f, 0.0, 0.5f, false, &regMsg),
                  "SoundRuntime::registerMapSoundEmitter accepts minDistance >= 120 with smaller maxDistance");
            const auto* storedMap = rt.findEmitter("huge_map");
            check(storedMap != nullptr &&
                      std::isfinite(storedMap->params.maxDistance) &&
                      storedMap->params.maxDistance > storedMap->params.minDistance,
                  "SoundRuntime::registerMapSoundEmitter ensures maxDistance > minDistance");

            rt.setAttenuationModel(pp::audio::AttenuationModel::DinoLinearMillibel);
            rt.setCull3DAt400(true);
            pp::audio::SpatialSoundParams sp{};
            sp.positional = false;
            sp.loop = true;
            sp.baseGain = 0.5f;
            const auto played = rt.playCueById("reset_test_clip", sp);
            check(played.ok() && mixer.activeVoiceCount() > 0,
                  "SoundRuntime::playCueById starts standalone voice before reset");

            rt.reset();
            check(mixer.activeVoiceCount() == 0,
                  "SoundRuntime::reset stops standalone voices on backend");
            check(rt.attenuationModel() == pp::audio::AttenuationModel::InverseClamped &&
                      !rt.cull3DAt400(),
                  "SoundRuntime::reset restores attenuationModel and cull3DAt400 defaults");

            // loadMapSoundEmitters rejects negative bounds/interval/gain and empty quoted id.
            const std::string badCfg =
                "MapSoundLoop \"\" reset_test_clip 0 0 0 50\n"
                "MapSoundLoop neg_max reset_test_clip 0 0 0 -10\n"
                "MapSoundLoop neg_min reset_test_clip 0 0 0 50 -2\n"
                "MapSound neg_int reset_test_clip 0 0 0 -1.0 50\n"
                "MapSound neg_gain reset_test_clip 0 0 0 1.0 50 -0.5\n";
            std::vector<std::string> badLogs;
            std::vector<std::string> badErrs;
            check(rt.loadMapSoundEmitters(badCfg, &badLogs, &badErrs) == 0 &&
                      badErrs.size() == 5,
                  "loadMapSoundEmitters rejects empty id and negative maxDist/minDist/interval/gain");

            // sound play rejects trailing extra tokens beyond [x y z] [gain] [loop].
            std::string playMsg;
            check(!rt.executeConsoleCommand("sound play reset_test_clip 0 0 0 0.5 1 extra", &playMsg),
                  "sound play rejects trailing extra token");

            // sound stop <stem> prunes active emitter tracking immediately.
            std::string emMsg;
            check(rt.registerMapSoundEmitter("stem_stop_em", "reset_test_clip",
                                             {0.0f, 0.0f, 0.0f}, true, 2.0f, 100.0f,
                                             0.0, 0.5f, false, &emMsg),
                  "register emitter for sound stop <stem> pruning check");
            pp::hud::HudSnapshot snap{};
            rt.update(snap, 0.016);
            check(rt.stats().activeEmitters == 1,
                  "emitter active after update before sound stop <stem>");
            check(rt.executeConsoleCommand("sound stop reset_test_clip", &emMsg) &&
                      rt.stats().activeEmitters == 0,
                  "sound stop <stem> clears activeEmitters immediately");

            // sound fade / sound range usage-error symmetry and fade-stop pruning.
            std::string cmdMsg;
            check(!rt.executeConsoleCommand("sound fade all 0 0 stop", &cmdMsg) &&
                      cmdMsg == pp::audio::kMsgStopNoSounds,
                  "sound fade all returns false with kMsgStopNoSounds when idle");
            check(!rt.executeConsoleCommand("sound fade reset_test_clip nan 0.5", &cmdMsg) &&
                      cmdMsg.find("Usage: sound fade") == 0,
                  "sound fade rejects non-finite targetGain with usage message");
            check(!rt.executeConsoleCommand("sound fade reset_test_clip 0.5 -1", &cmdMsg) &&
                      cmdMsg.find("Usage: sound fade") == 0,
                  "sound fade rejects negative duration with usage message");
            check(!rt.executeConsoleCommand("sound fade reset_test_clip 0.5 0.5 bogus", &cmdMsg) &&
                      cmdMsg.find("Usage: sound fade") == 0,
                  "sound fade rejects invalid stop token with usage message");
            check(!rt.executeConsoleCommand("sound range reset_test_clip -1 10", &cmdMsg) &&
                      cmdMsg.find("Usage: sound range") == 0,
                  "sound range rejects negative minDist with usage message");
            check(!rt.executeConsoleCommand("sound range reset_test_clip 10 5", &cmdMsg) &&
                      cmdMsg.find("Usage: sound range") == 0,
                  "sound range rejects maxDist <= minDist with usage message");
            check(!rt.executeConsoleCommand("sound range reset_test_clip 2 50 0", &cmdMsg) &&
                      cmdMsg.find("Usage: sound range") == 0,
                  "sound range rejects non-positive rolloff with usage message");
            check(!rt.executeConsoleCommand("sound range reset_test_clip 2 inf 1", &cmdMsg) &&
                      cmdMsg.find("Usage: sound range") == 0,
                  "sound range rejects non-finite maxDist with usage message");

            rt.update(snap, 0.016);
            check(rt.stats().activeEmitters == 1,
                  "emitter restarted before sound fade <stem> 0 0 stop");
            check(rt.executeConsoleCommand("sound fade reset_test_clip 0 0 stop", &cmdMsg) &&
                      rt.stats().activeEmitters == 0,
                  "sound fade <stem> 0 0 stop clears activeEmitters immediately");

            // sound rate / gain / loop / pos / 3d / seek usage-error symmetry.
            check(!rt.executeConsoleCommand("sound rate reset_test_clip nan", &cmdMsg) &&
                      cmdMsg.find("Usage: sound rate") == 0,
                  "sound rate rejects non-finite rate with usage message");
            check(!rt.executeConsoleCommand("sound rate all bogus", &cmdMsg) &&
                      cmdMsg.find("Usage: sound rate") == 0,
                  "sound rate rejects non-numeric rate with usage message");
            check(!rt.executeConsoleCommand("sound gain reset_test_clip inf", &cmdMsg) &&
                      cmdMsg.find("Usage: sound gain") == 0,
                  "sound gain rejects non-finite gain with usage message");
            check(!rt.executeConsoleCommand("sound gain all bogus", &cmdMsg) &&
                      cmdMsg.find("Usage: sound gain") == 0,
                  "sound gain rejects non-numeric gain with usage message");
            check(!rt.executeConsoleCommand("sound loop reset_test_clip maybe", &cmdMsg) &&
                      cmdMsg.find("Usage: sound loop") == 0,
                  "sound loop rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("sound pos reset_test_clip 1 nan 3", &cmdMsg) &&
                      cmdMsg.find("Usage: sound pos") == 0,
                  "sound pos rejects non-finite coordinate with usage message");
            check(!rt.executeConsoleCommand("sound 3d reset_test_clip maybe", &cmdMsg) &&
                      cmdMsg.find("Usage: sound 3d") == 0,
                  "sound 3d rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("sound seek reset_test_clip inf", &cmdMsg) &&
                      cmdMsg.find("Usage: sound seek") == 0,
                  "sound seek rejects non-finite seconds with usage message");
            check(!rt.executeConsoleCommand("sound seek all bogus", &cmdMsg) &&
                      cmdMsg.find("Usage: sound seek") == 0,
                  "sound seek rejects non-numeric seconds with usage message");

            // playsound / sound play / mapsoundremove / mapsoundactive / sound format /
            // sound probe / sound error usage-error symmetry.
            check(!rt.executeConsoleCommand("playsound", &cmdMsg) &&
                      cmdMsg.find("Usage: PLAY") == 0,
                  "playsound with no args returns usage message");
            check(!rt.executeConsoleCommand("sound play", &cmdMsg) &&
                      cmdMsg.find("Usage: PLAY") == 0,
                  "sound play with no cue returns usage message");
            check(!rt.executeConsoleCommand("sound play reset_test_clip nan 0 0", &cmdMsg) &&
                      cmdMsg.find("Usage: PLAY") == 0,
                  "sound play rejects non-finite coordinates with usage message");
            check(!rt.executeConsoleCommand("sound play reset_test_clip inf", &cmdMsg) &&
                      cmdMsg.find("Usage: PLAY") == 0,
                  "sound play rejects non-finite gain with usage message");
            check(!rt.executeConsoleCommand("sound play reset_test_clip 0 0 0 0.5 maybe", &cmdMsg) &&
                      cmdMsg.find("Usage: PLAY") == 0,
                  "sound play rejects invalid loop flag with usage message");
            check(!rt.executeConsoleCommand("mapsoundremove", &cmdMsg) &&
                      cmdMsg.find("Usage: mapsoundremove") == 0,
                  "mapsoundremove with missing id returns usage message");
            check(!rt.executeConsoleCommand("mapsoundactive stem_stop_em", &cmdMsg) &&
                      cmdMsg.find("Usage: mapsoundactive") == 0,
                  "mapsoundactive with missing bool returns usage message");
            check(!rt.executeConsoleCommand("mapsoundactive stem_stop_em maybe", &cmdMsg) &&
                      cmdMsg.find("Usage: mapsoundactive") == 0,
                  "mapsoundactive rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("sound format -44100 2 16", &cmdMsg) &&
                      cmdMsg.find("Usage: sound format") == 0,
                  "sound format rejects negative sample rate with usage message");
            check(!rt.executeConsoleCommand("sound probe reset_test_clip nan", &cmdMsg) &&
                      cmdMsg.find("Usage: sound probe") == 0,
                  "sound probe rejects non-finite distance with usage message");
            check(!rt.executeConsoleCommand("sound probe reset_test_clip 10 inf", &cmdMsg) &&
                      cmdMsg.find("Usage: sound probe") == 0,
                  "sound probe rejects non-finite panX with usage message");
            check(!rt.executeConsoleCommand("sound error notanint", &cmdMsg) &&
                      cmdMsg.find("Usage: sound error") == 0,
                  "sound error rejects non-integer code with usage message");

            // Single-arg sound diagnostic commands and cvar handlers usage-error symmetry.
            check(!rt.executeConsoleCommand("sound driver", &cmdMsg) &&
                      cmdMsg == "Usage: sound driver <module>",
                  "sound driver with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound duration", &cmdMsg) &&
                      cmdMsg == "Usage: sound duration <stem>",
                  "sound duration with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound format 44100", &cmdMsg) &&
                      cmdMsg == "Usage: sound format [rate channels bits]",
                  "sound format with wrong arity returns usage message");
            check(!rt.executeConsoleCommand("sound buffer", &cmdMsg) &&
                      cmdMsg == "Usage: sound buffer <stem>",
                  "sound buffer with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound 3dbuffer", &cmdMsg) &&
                      cmdMsg == "Usage: sound 3dbuffer <stem>",
                  "sound 3dbuffer with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound probe reset_test_clip", &cmdMsg) &&
                      cmdMsg == "Usage: sound probe <stem> <dist> [panX]",
                  "sound probe with missing dist returns usage message");
            check(!rt.executeConsoleCommand("sound error 1 2", &cmdMsg) &&
                      cmdMsg == "Usage: sound error [code]",
                  "sound error with extra arg returns usage message");
            check(!rt.executeConsoleCommand("sound wave", &cmdMsg) &&
                      cmdMsg == "Usage: sound wave <stem>",
                  "sound wave with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound waveload", &cmdMsg) &&
                      cmdMsg == "Usage: sound waveload <stem>",
                  "sound waveload with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound waveconvert", &cmdMsg) &&
                      cmdMsg == "Usage: sound waveconvert <stem>",
                  "sound waveconvert with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound wavechunks", &cmdMsg) &&
                      cmdMsg == "Usage: sound wavechunks <stem>",
                  "sound wavechunks with missing arg returns usage message");
            check(!rt.executeConsoleCommand("sound emitterpath", &cmdMsg) &&
                      cmdMsg == "Usage: sound emitterpath <id>",
                  "sound emitterpath with missing arg returns usage message");
            check(!rt.executeConsoleCommand("set snd_3dresolution nope", &cmdMsg) &&
                      cmdMsg == "Usage: snd_3dresolution <int>",
                  "set snd_3dresolution rejects invalid int with usage message");
            check(!rt.executeConsoleCommand("set sound maybe", &cmdMsg) &&
                      cmdMsg == "Usage: sound <0|1|on|off>",
                  "set sound rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("sound3d maybe", &cmdMsg) &&
                      cmdMsg == "Usage: sound3d <0|1|on|off>",
                  "sound3d rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("set snd_3dsoftware maybe", &cmdMsg) &&
                      cmdMsg == "Usage: snd_3dsoftware <0|1|on|off>",
                  "set snd_3dsoftware rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("set ambisounds maybe", &cmdMsg) &&
                      cmdMsg == "Usage: ambisounds <0|1|on|off>",
                  "set ambisounds rejects invalid bool with usage message");
            check(!rt.executeConsoleCommand("set ambientanimals maybe", &cmdMsg) &&
                      cmdMsg == "Usage: ambientanimals <0|1|on|off>",
                  "set ambientanimals rejects invalid bool with usage message");
        }

        // AudioBusController::executeCommand usage-error symmetry.
        {
            pp::audio::AudioBusController bus;
            std::string busMsg;
            check(!bus.executeCommand("set interfacemusic", &busMsg) &&
                      busMsg == "Usage: set <interfacemusic|snd_music|bus|duck> <value>",
                  "AudioBusController set with missing value returns usage message");
            check(!bus.executeCommand("interfacemusic maybe", &busMsg) &&
                      busMsg == "Usage: [set] interfacemusic <0|1>",
                  "AudioBusController interfacemusic rejects invalid token with usage message");
            check(!bus.executeCommand("set snd_music", &busMsg) &&
                      busMsg == "Usage: set <interfacemusic|snd_music|bus|duck> <value>",
                  "AudioBusController set snd_music missing value returns usage message");
            check(!bus.executeCommand("snd_music nan", &busMsg) &&
                      busMsg == "Usage: [set] snd_music <0|1|float>",
                  "AudioBusController snd_music rejects nan with usage message");
            check(!bus.executeCommand("bus invalid 0.5", &busMsg) &&
                      busMsg == "Usage: bus <master|sfx|ambient|music|ui> <float>",
                  "AudioBusController bus rejects unknown bus with usage message");
            check(!bus.executeCommand("bus sfx inf", &busMsg) &&
                      busMsg == "Usage: bus <master|sfx|ambient|music|ui> <float>",
                  "AudioBusController bus rejects non-finite gain with usage message");
            check(!bus.executeCommand("duck", &busMsg) &&
                      busMsg == "Usage: duck <0|1>",
                  "AudioBusController duck with missing arg returns usage message");
            check(!bus.executeCommand("duck bogus", &busMsg) &&
                      busMsg == "Usage: duck <0|1>",
                  "AudioBusController duck rejects invalid token with usage message");
            check(!bus.executeCommand("unknownbuscmd 1", &busMsg) &&
                      busMsg == "Unknown audio bus command: unknownbuscmd",
                  "AudioBusController unknown command reports error message");
        }

        // HudRuntime::executeConsoleCommand usage-error symmetry.
        {
            pp::hud::HudRuntime hud;
            std::string hudMsg;
            check(!hud.executeConsoleCommand("hud status extra", &hudMsg) &&
                      hudMsg == "Usage: hud status",
                  "hud status rejects extra arg with usage message");
            check(!hud.executeConsoleCommand("hud sprites a b", &hudMsg) &&
                      hudMsg == "Usage: hud sprites [prefix]",
                  "hud sprites rejects extra args with usage message");
            check(!hud.executeConsoleCommand("hud sprite", &hudMsg) &&
                      hudMsg == "Usage: hud sprite <stem>",
                  "hud sprite with missing stem returns usage message");
            check(!hud.executeConsoleCommand("hud bogus", &hudMsg) &&
                      hudMsg == "Unknown hud subcommand: bogus",
                  "hud unknown subcommand reports error message");
            check(!hud.executeConsoleCommand("layout bad", &hudMsg) &&
                      hudMsg == "Usage: layout s|h|sm <layer> [target]",
                  "layout rejects invalid syntax with usage message");
            check(!hud.executeConsoleCommand("callbox bogus", &hudMsg) &&
                      hudMsg == "Unknown callbox action: bogus",
                  "callbox rejects invalid subcommand with usage message");
            check(!hud.executeConsoleCommand("usecallbox maybe", &hudMsg) &&
                      hudMsg == "Usage: usecallbox [0|1|on|off]",
                  "usecallbox rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("usestasismine extra", &hudMsg) &&
                      hudMsg == "Usage: usestasismine",
                  "usestasismine rejects extra arg with usage message");
            check(!hud.executeConsoleCommand("usebait extra", &hudMsg) &&
                      hudMsg == "Usage: usebait",
                  "usebait rejects extra arg with usage message");
            check(!hud.executeConsoleCommand("setbinoc", &hudMsg) &&
                      hudMsg == "Usage: setbinoc <0|1|on|off> [nightvision|0|1]",
                  "setbinoc with missing arg returns usage message");
            hud.optics().unloadScope();
            check(!hud.executeConsoleCommand("usescope 1", &hudMsg) &&
                      hudMsg == "usescope requires loaded scope",
                  "usescope without loaded scope returns usage message");
            check(!hud.executeConsoleCommand("cl_scopeindex nope", &hudMsg) &&
                      hudMsg == "Usage: cl_scopeindex <int>",
                  "cl_scopeindex rejects non-int with usage message");
            check(!hud.executeConsoleCommand("set", &hudMsg) &&
                      hudMsg == "Usage: set <cvar> <value>",
                  "set with missing cvar/value returns usage message");
            check(!hud.executeConsoleCommand("set cl_hud maybe", &hudMsg) &&
                      hudMsg == "Usage: cl_hud <0|1|on|off>",
                  "set cl_hud rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("set cl_ammostring maybe", &hudMsg) &&
                      hudMsg == "Usage: cl_ammostring <0|1|on|off>",
                  "set cl_ammostring rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("set cl_showwind maybe", &hudMsg) &&
                      hudMsg == "Usage: cl_showwind <0|1|on|off>",
                  "set cl_showwind rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("set cl_lgunimage maybe", &hudMsg) &&
                      hudMsg == "Usage: cl_lgunimage <0|1|on|off>",
                  "set cl_lgunimage rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("set cl_huddepth nan", &hudMsg) &&
                      hudMsg == "Usage: cl_huddepth <float>",
                  "set cl_huddepth rejects nan with usage message");
            check(!hud.executeConsoleCommand("set cl_fov inf", &hudMsg) &&
                      hudMsg == "Usage: cl_fov <deg>",
                  "set cl_fov rejects inf with usage message");
            check(!hud.executeConsoleCommand("tsu_key maybe", &hudMsg) &&
                      hudMsg == "Usage: tsu_key <0|1|on|off>",
                  "tsu_key rejects invalid bool with usage message");
            check(!hud.executeConsoleCommand("set cl_scopeindex nope", &hudMsg) &&
                      hudMsg == "Usage: cl_scopeindex <int>",
                  "set cl_scopeindex rejects non-int with usage message");
            check(!hud.executeConsoleCommand("unknownhudcmd 1", &hudMsg) &&
                      hudMsg == "Unknown HUD command: unknownhudcmd",
                  "HudRuntime unknown command reports error message");

            // Direct CallBoxState::executeCommand outMessage & arity symmetry.
            {
                pp::hud::CallBoxState cb;
                pp::hud::HudScreenState cbScreens;
                std::string msg;
                check(!cb.executeCommand("", &cbScreens, &msg) && msg.rfind("Usage:", 0) == 0,
                      "CallBoxState empty command returns Usage");
                check(!cb.executeCommand("other on", &cbScreens, &msg) &&
                          msg == "Unknown callbox command: other",
                      "CallBoxState unknown command reports error");
                check(!cb.executeCommand("callbox", &cbScreens, &msg) &&
                          msg.rfind("Usage: callbox", 0) == 0,
                      "CallBoxState missing action returns Usage");
                check(!cb.executeCommand("callbox bogus", &cbScreens, &msg) &&
                          msg == "Unknown callbox action: bogus",
                      "CallBoxState unknown action reports error");
                check(!cb.executeCommand("callbox select", &cbScreens, &msg) &&
                          msg == "Usage: callbox select <dino>",
                      "CallBoxState select missing arg returns Usage");
                check(!cb.executeCommand("callbox select TRex extra", &cbScreens, &msg) &&
                          msg == "Usage: callbox select <dino>",
                      "CallBoxState select extra arg returns Usage");
                check(!cb.executeCommand("callbox select MissingDino", &cbScreens, &msg) &&
                          msg == "Unknown callbox target: MissingDino",
                      "CallBoxState select unknown target reports error");
                check(!cb.executeCommand("callbox on extra", &cbScreens, &msg) &&
                          msg == "Usage: callbox on",
                      "CallBoxState on extra arg returns Usage");
                check(!cb.executeCommand("callbox next", &cbScreens, &msg) &&
                          msg == "Callbox has no targets",
                      "CallBoxState next with empty targets reports error");
                check(!cb.executeCommand("callbox prev", &cbScreens, &msg) &&
                          msg == "Callbox has no targets",
                      "CallBoxState prev with empty targets reports error");
                check(!cb.executeCommand("callbox use", &cbScreens, &msg) &&
                          msg == "Callbox has no targets",
                      "CallBoxState use with empty targets reports error");
                check(!cb.executeCommand("callbox stop", &cbScreens, &msg) &&
                          msg == "Callbox is not calling",
                      "CallBoxState stop when not calling reports error");
                check(!cb.executeCommand("usecallbox 1 extra", &cbScreens, &msg) &&
                          msg == "Usage: usecallbox [0|1|on|off]",
                      "CallBoxState usecallbox extra arg returns Usage");
                check(!cb.executeCommand("usecallbox maybe", &cbScreens, &msg) &&
                          msg == "Usage: usecallbox [0|1|on|off]",
                      "CallBoxState usecallbox invalid bool returns Usage");
            }

            // Direct OpticsState::executeConsoleCommand outMessage & excess-arity symmetry.
            {
                pp::hud::OpticsState op;
                std::string msg;
                check(!op.executeConsoleCommand("", &msg) && msg.rfind("Usage:", 0) == 0,
                      "OpticsState empty command returns Usage");
                check(!op.executeConsoleCommand("bogus", &msg) &&
                          msg == "Unknown optics command: bogus",
                      "OpticsState unknown command reports error");
                check(!op.executeConsoleCommand("setbinoc 1 bogus", &msg) &&
                          msg == "Usage: setbinoc <0|1|on|off> [nightvision|0|1]",
                      "OpticsState setbinoc rejects bogus mode token");
                check(!op.executeConsoleCommand("setbinoc 1 nightvision extra", &msg) &&
                          msg == "Usage: setbinoc <0|1|on|off> [nightvision|0|1]",
                      "OpticsState setbinoc rejects extra arg");
                check(!op.executeConsoleCommand("setscope 1 0 extra", &msg) &&
                          msg == "Usage: setscope <0|1|on|off> [index]",
                      "OpticsState setscope rejects extra arg");
                check(!op.executeConsoleCommand("setscopefov 25 extra", &msg) &&
                          msg == "Usage: setscopefov <fovInt>",
                      "OpticsState setscopefov rejects extra arg");
                check(!op.executeConsoleCommand("usebinoculars 1 extra", &msg) &&
                          msg == "Usage: usebinoculars [0|1|on|off]",
                      "OpticsState usebinoculars rejects extra arg");
                check(!op.executeConsoleCommand("usenightvision 1 extra", &msg) &&
                          msg == "Usage: usenightvision [0|1|on|off]",
                      "OpticsState usenightvision rejects extra arg");
                check(!op.executeConsoleCommand("usethermal 1 extra", &msg) &&
                          msg == "Usage: usethermal [0|1|on|off]",
                      "OpticsState usethermal rejects extra arg");
                check(!op.executeConsoleCommand("loadscope extra", &msg) &&
                          msg == "Usage: loadscope",
                      "OpticsState loadscope rejects extra arg");
                check(!op.executeConsoleCommand("usescope 1 extra", &msg) &&
                          msg.rfind("Usage: usescope", 0) == 0,
                      "OpticsState usescope rejects extra arg");
                op.unloadScope();
                check(!op.executeConsoleCommand("usescope 1", &msg) &&
                          msg == "usescope requires loaded scope",
                      "OpticsState usescope reports unloaded scope error");
                check(!op.executeConsoleCommand("unusescope extra", &msg) &&
                          msg == "Usage: unusescope",
                      "OpticsState unusescope rejects extra arg");
                check(!op.executeConsoleCommand("cl_scopeindex 2 extra", &msg) &&
                          msg == "Usage: cl_scopeindex <int>",
                      "OpticsState cl_scopeindex rejects extra arg");
            }

            // Direct HudScreenState::executeCommand outMessage symmetry.
            {
                pp::hud::HudScreenState sc;
                std::string msg;
                check(!sc.executeCommand("layout bad", &msg) &&
                          msg == "Usage: layout s|h|sm <layer> [target]",
                      "HudScreenState invalid syntax returns Usage");
                check(!sc.executeCommand("layout s hudweapon", &msg) &&
                          msg == "Usage: layout s|h|sm <layer> [target]",
                      "HudScreenState layout s missing target returns Usage");
                check(!sc.executeCommand("layout s hudweapon screens.scr:missing", &msg) &&
                          msg == "Unknown layout slot: hudweapon screens.scr:missing",
                      "HudScreenState unknown slot on show reports error");
                check(!sc.executeCommand("layout h hudweapon screens.scr:missing", &msg) &&
                          msg == "Unknown layout slot: hudweapon screens.scr:missing",
                      "HudScreenState unknown slot on hide reports error");
            }

            // HudRuntime::executeConsoleCommand forwards delegate outMessage.
            {
                pp::hud::HudRuntime hr;
                std::string msg;
                check(!hr.executeConsoleCommand("layout s hudweapon screens.scr:missing", &msg) &&
                          msg == "Unknown layout slot: hudweapon screens.scr:missing",
                      "HudRuntime forwards HudScreenState unknown layout slot error");
                check(!hr.executeConsoleCommand("callbox select nonexistent", &msg) &&
                          msg == "Unknown callbox target: nonexistent",
                      "HudRuntime forwards CallBoxState unknown target error");
                check(!hr.executeConsoleCommand("callbox bogus", &msg) &&
                          msg == "Unknown callbox action: bogus",
                      "HudRuntime forwards CallBoxState unknown action error");
                hr.optics().unloadScope();
                check(!hr.executeConsoleCommand("usescope 1", &msg) &&
                          msg == "usescope requires loaded scope",
                      "HudRuntime forwards OpticsState usescope unloaded error");
                check(!hr.executeConsoleCommand("setbinoc 1 bogus", &msg) &&
                          msg == "Usage: setbinoc <0|1|on|off> [nightvision|0|1]",
                      "HudRuntime forwards OpticsState setbinoc usage error");
            }

            // AudioHudSession::executeConsoleCommand outMessage symmetry & sound error preservation.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::AudioHudSession sess(nullBackend);
                std::string msg = "stale";
                check(!sess.executeConsoleCommand("   ", &msg),
                      "AudioHudSession rejects empty command");
                check(!sess.executeConsoleCommand("session bogus", &msg) &&
                          msg == "Unknown session subcommand: bogus",
                      "AudioHudSession unknown session subcommand sets outMessage");
                check(!sess.executeConsoleCommand("session status extra", &msg) &&
                          msg == "Usage: session [status|stats|audit|help|?|reset]",
                      "AudioHudSession session excess arity sets Usage");
                check(!sess.executeConsoleCommand("session help extra", &msg) &&
                          msg == "Usage: session [status|stats|audit|help|?|reset]",
                      "AudioHudSession session help excess arity sets Usage");
                check(!sess.executeConsoleCommand("sound format 44100 extra", &msg) &&
                          msg == "Usage: sound format [rate channels bits]",
                      "AudioHudSession preserves SoundRuntime usage error instead of HudRuntime overwrite");
                check(!sess.executeConsoleCommand("layout s hudweapon screens.scr:missing", &msg) &&
                          msg == "Unknown layout slot: hudweapon screens.scr:missing",
                      "AudioHudSession forwards HudRuntime layout error");
                check(!sess.executeConsoleCommand("totallyunknown 1", &msg) &&
                          msg == "Unknown HUD command: totallyunknown",
                      "AudioHudSession falls back to HudRuntime unknown command message");
            }

            // SoundRuntime::executeConsoleCommand subcommand arity/usage symmetry.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::SoundRuntime rt(nullBackend);
                std::string msg;
                check(!rt.executeConsoleCommand("sound help extra", &msg) &&
                          msg == "Usage: sound [help|?]",
                      "sound help rejects excess arity");
                check(!rt.executeConsoleCommand("sound cleanup extra", &msg) &&
                          msg == "Usage: sound cleanup",
                      "sound cleanup rejects excess arity");
                check(!rt.executeConsoleCommand("sound reset extra", &msg) &&
                          msg == "Usage: sound reset",
                      "sound reset rejects excess arity");
                check(!rt.executeConsoleCommand("sound listener bogus", &msg) &&
                          msg == "Usage: sound listener [create]",
                      "sound listener rejects invalid sub-arg");
                check(!rt.executeConsoleCommand("sound drivers extra", &msg) &&
                          msg == "Usage: sound drivers",
                      "sound drivers rejects excess arity");
                check(!rt.executeConsoleCommand("sound caps extra", &msg) &&
                          msg == "Usage: sound caps",
                      "sound caps rejects excess arity");
                check(!rt.executeConsoleCommand("sound show extra", &msg) &&
                          msg == "Usage: sound show",
                      "sound show rejects excess arity");
                check(!rt.executeConsoleCommand("sound showemitter extra", &msg) &&
                          msg == "Usage: sound showemitter",
                      "sound showemitter rejects excess arity");
                check(!rt.executeConsoleCommand("sound queued extra", &msg) &&
                          msg == "Usage: sound queued",
                      "sound queued rejects excess arity");
                check(!rt.executeConsoleCommand("sound list extra", &msg) &&
                          msg == "Usage: sound list",
                      "sound list rejects excess arity");
                check(!rt.executeConsoleCommand("sound bank extra", &msg) &&
                          msg == "Usage: sound bank",
                      "sound bank rejects excess arity");
                check(!rt.executeConsoleCommand("sound stats extra", &msg) &&
                          msg == "Usage: sound stats",
                      "sound stats rejects excess arity");
                check(!rt.executeConsoleCommand("sound stop 1 2", &msg) &&
                          msg == "Usage: sound stop [all|id|stem]",
                      "sound stop rejects excess arity");
                check(!rt.executeConsoleCommand("sound pause", &msg) &&
                          msg == "Usage: sound pause <all|id|stem>",
                      "sound pause rejects missing arg");
                check(!rt.executeConsoleCommand("sound resume all extra", &msg) &&
                          msg == "Usage: sound resume <all|id|stem>",
                      "sound resume rejects excess arity");
                check(!rt.executeConsoleCommand("sound rate all", &msg) &&
                          msg == "Usage: sound rate <all|id|stem> <rate>",
                      "sound rate rejects missing arg");
                check(!rt.executeConsoleCommand("sound gain all", &msg) &&
                          msg == "Usage: sound gain <all|id|stem> <gain>",
                      "sound gain rejects missing arg");
                check(!rt.executeConsoleCommand("sound fade all 0.5", &msg) &&
                          msg == "Usage: sound fade <all|id|stem> <gain> <sec> [stop|0|1]",
                      "sound fade rejects missing arg");
                check(!rt.executeConsoleCommand("sound loop all", &msg) &&
                          msg == "Usage: sound loop <all|id|stem> <0|1|on|off>",
                      "sound loop rejects missing arg");
                check(!rt.executeConsoleCommand("sound pos all 1 2", &msg) &&
                          msg == "Usage: sound pos <all|id|stem> <x> <y> <z>",
                      "sound pos rejects missing arg");
                check(!rt.executeConsoleCommand("sound 3d all", &msg) &&
                          msg == "Usage: sound 3d <all|id|stem> <0|1|on|off>",
                      "sound 3d rejects missing arg");
                check(!rt.executeConsoleCommand("sound range all 1", &msg) &&
                          msg == "Usage: sound range <all|id|stem> <min> <max> [rolloff]",
                      "sound range rejects missing arg");
                check(!rt.executeConsoleCommand("sound seek all", &msg) &&
                          msg == "Usage: sound seek <all|id|stem> <sec>",
                      "sound seek rejects missing arg");
                check(!rt.executeConsoleCommand("sound info", &msg) &&
                          msg == "Usage: sound info <all|id|stem>",
                      "sound info rejects missing arg");
                check(!rt.executeConsoleCommand("sound mute on extra", &msg) &&
                          msg == "Usage: sound mute [on|off|toggle]",
                      "sound mute rejects excess arity");
                check(!rt.executeConsoleCommand("sound master 1.0 extra", &msg) &&
                          msg == "Usage: sound master [gain>=0.0]",
                      "sound master rejects excess arity");
                check(!rt.executeConsoleCommand("sound meter reset extra", &msg) &&
                          msg == "Usage: sound meter [reset]",
                      "sound meter rejects excess arity");
                check(!rt.executeConsoleCommand("sound limiter soft extra", &msg) &&
                          msg == "Usage: sound limiter [hard|soft|clip|tanh|toggle]",
                      "sound limiter rejects excess arity");
                check(!rt.executeConsoleCommand("sound balance 0 extra", &msg) &&
                          msg == "Usage: sound balance [center|-1.0..1.0]",
                      "sound balance rejects excess arity");
                check(!rt.executeConsoleCommand("sound mono on extra", &msg) &&
                          msg == "Usage: sound mono [on|off|toggle]",
                      "sound mono rejects excess arity");
                check(!rt.executeConsoleCommand("sound atten dino extra", &msg) &&
                          msg == "Usage: sound atten [inverse|dino|toggle]",
                      "sound atten rejects excess arity");
                check(!rt.executeConsoleCommand("sound cull3d on extra", &msg) &&
                          msg == "Usage: sound cull3d [on|off|toggle]",
                      "sound cull3d rejects excess arity");
                check(!rt.executeConsoleCommand("show extra", &msg) &&
                          msg == "Usage: show",
                      "show rejects excess arity");
                check(!rt.executeConsoleCommand("showemitter extra", &msg) &&
                          msg == "Usage: showemitter",
                      "showemitter rejects excess arity");
                check(!rt.executeConsoleCommand("stopsound 1 2", &msg) &&
                          msg == "Usage: stopsound [id]",
                      "stopsound rejects excess arity");
                check(!rt.executeConsoleCommand("mapsoundclear extra", &msg) &&
                          msg == "Usage: mapsoundclear",
                      "mapsoundclear rejects excess arity");
                check(!rt.executeConsoleCommand("mapsoundcheck extra", &msg) &&
                          msg == "Usage: mapsoundcheck",
                      "mapsoundcheck rejects excess arity");
                check(!rt.executeConsoleCommand("soundlist extra", &msg) &&
                          msg == "Usage: soundlist",
                      "soundlist rejects excess arity");
                check(!rt.executeConsoleCommand("soundbank extra", &msg) &&
                          msg == "Usage: soundbank",
                      "soundbank rejects excess arity");
                check(!rt.executeConsoleCommand("mapsound id cue 0 0 0 1 2 3 4 extra", &msg) &&
                          msg == "Usage: mapsound <id> <cue|stem> <x> <y> <z> [interval] [maxDist] [gain] [animal]",
                      "mapsound rejects excess arity");
                check(!rt.executeConsoleCommand("mapsoundloop id cue 0 0 0 1 2 3 4 extra", &msg) &&
                          msg == "Usage: mapsoundloop <id> <cue|stem> <x> <y> <z> [maxDist] [minDist] [gain] [animal]",
                      "mapsoundloop rejects excess arity");
                check(!rt.executeConsoleCommand("mapsound a cue 0 0 0\nmapsound b cue 1 1 1", &msg) &&
                          msg == "Usage: mapsound <id> <cue|stem> <x> <y> <z> [interval] [maxDist] [gain] [animal]",
                      "mapsound rejects multi-line console command");
                check(!rt.executeConsoleCommand("sound boguscmd extra", &msg) &&
                          msg == "Unknown sound subcommand: boguscmd (try: sound help)",
                      "sound rejects unknown multi-token subcommand with message");
                check(!rt.executeConsoleCommand("set", &msg) &&
                          msg.rfind("Usage: set ", 0) == 0,
                      "bare set command returns Usage message");
                check(!rt.executeConsoleCommand("set sound", &msg) &&
                          msg == "Usage: sound <0|1|on|off>",
                      "set sound missing value returns Usage message");
                check(!rt.executeConsoleCommand("set sound 1 extra", &msg) &&
                          msg == "Usage: sound <0|1|on|off>",
                      "set sound excess arity returns Usage message");
                check(!rt.executeConsoleCommand("sound3d", &msg) &&
                          msg == "Usage: sound3d <0|1|on|off>",
                      "sound3d missing value returns Usage message");
                check(!rt.executeConsoleCommand("set snd_3denabled 1 extra", &msg) &&
                          msg == "Usage: snd_3denabled <0|1|on|off>",
                      "set snd_3denabled excess arity returns Usage message");
                check(!rt.executeConsoleCommand("snd_3dsoftware", &msg) &&
                          msg == "Usage: snd_3dsoftware <0|1|on|off>",
                      "snd_3dsoftware missing value returns Usage message");
                check(!rt.executeConsoleCommand("set snd_3dsoftware 1 extra", &msg) &&
                          msg == "Usage: snd_3dsoftware <0|1|on|off>",
                      "set snd_3dsoftware excess arity returns Usage message");
                check(!rt.executeConsoleCommand("snd_3dresolution", &msg) &&
                          msg == "Usage: snd_3dresolution <int>",
                      "snd_3dresolution missing value returns Usage message");
                check(!rt.executeConsoleCommand("set snd_3dresolution 2 extra", &msg) &&
                          msg == "Usage: snd_3dresolution <int>",
                      "set snd_3dresolution excess arity returns Usage message");
                check(!rt.executeConsoleCommand("ambisounds", &msg) &&
                          msg == "Usage: ambisounds <0|1|on|off>",
                      "ambisounds missing value returns Usage message");
                check(!rt.executeConsoleCommand("set ambisounds 1 extra", &msg) &&
                          msg == "Usage: ambisounds <0|1|on|off>",
                      "set ambisounds excess arity returns Usage message");
                check(!rt.executeConsoleCommand("ambientanimals", &msg) &&
                          msg == "Usage: ambientanimals <0|1|on|off>",
                      "ambientanimals missing value returns Usage message");
                check(!rt.executeConsoleCommand("set ambientanimals 1 extra", &msg) &&
                          msg == "Usage: ambientanimals <0|1|on|off>",
                      "set ambientanimals excess arity returns Usage message");
            }

            // AudioBusController empty & multi-line command symmetry.
            {
                pp::audio::AudioBusController bus;
                std::string msg = "stale";
                check(!bus.executeCommand("   ", &msg) &&
                          msg == "Usage: [set] <interfacemusic|snd_music|bus|duck> <value>",
                      "AudioBusController empty command sets Usage message");
                check(!bus.executeCommand("bus sfx 0.5\nbus ui 0.2", &msg) &&
                          msg == "Single-line audio bus command required.",
                      "AudioBusController rejects multi-line command");
            }

            // SoundRuntime empty & multi-line command symmetry.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::SoundRuntime rt(nullBackend);
                std::string msg = "stale";
                check(!rt.executeConsoleCommand("   ", &msg) &&
                          msg == "Empty sound command (try: sound help)",
                      "SoundRuntime empty command sets message");
                check(!rt.executeConsoleCommand("show\nshow", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects LF multi-line show command");
                check(!rt.executeConsoleCommand("sound show\r\nsound stats", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects CRLF multi-line sound command");
                check(!rt.executeConsoleCommand("playsound click\rbar", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects CR multi-line playsound command");
                check(!rt.executeConsoleCommand("mapsound a cue 0 0 0\rmapsound b cue 1 1 1", &msg) &&
                          msg == "Usage: mapsound <id> <cue|stem> <x> <y> <z> [interval] [maxDist] [gain] [animal]",
                      "mapsound rejects CR multi-line command with Usage");
                check(!rt.executeConsoleCommand("mapsoundloop a cue 0 0 0\rmapsoundloop b cue 1 1 1", &msg) &&
                          msg == "Usage: mapsoundloop <id> <cue|stem> <x> <y> <z> [maxDist] [minDist] [gain] [animal]",
                      "mapsoundloop rejects CR multi-line command with Usage");
            }

            // AudioHudSession empty & multi-line command symmetry.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::AudioHudSession sess(nullBackend);
                std::string msg = "stale";
                check(!sess.executeConsoleCommand("", &msg) &&
                          msg == "Empty command (try: session help)",
                      "AudioHudSession empty string sets message");
                check(!sess.executeConsoleCommand("  \t ", &msg) &&
                          msg == "Empty command (try: session help)",
                      "AudioHudSession whitespace command sets message");
                check(!sess.executeConsoleCommand("session status\nsession stats", &msg) &&
                          msg == "Single-line session command required.",
                      "AudioHudSession rejects LF multi-line session command");
                check(!sess.executeConsoleCommand("hud status\r\nshow", &msg) &&
                          msg == "Single-line session command required.",
                      "AudioHudSession rejects CRLF multi-line delegated command");
                check(!sess.executeConsoleCommand("mapsound a cue 0 0 0\nmapsound b cue 1 1 1", &msg) &&
                          msg == "Usage: mapsound <id> <cue|stem> <x> <y> <z> [interval] [maxDist] [gain] [animal]",
                      "AudioHudSession preserves mapsound multi-line Usage error");
            }

            // HudRuntime, CallBoxState, OpticsState, and HudScreenState empty/multi-line symmetry.
            {
                pp::hud::HudRuntime hr;
                std::string msg = "stale";
                check(!hr.executeConsoleCommand("", &msg) &&
                          msg == "Empty HUD command (try: hud help)",
                      "HudRuntime empty command sets message");
                check(!hr.executeConsoleCommand("  \t ", &msg) &&
                          msg == "Empty HUD command (try: hud help)",
                      "HudRuntime whitespace command sets message");
                check(!hr.executeConsoleCommand("hud status\nhud stats", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects LF multi-line command");
                check(!hr.executeConsoleCommand("hud status\r\nset cl_hud 0", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects CRLF multi-line command");
                check(!hr.executeConsoleCommand("set cl_hud 1\rset cl_hud 0", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects CR multi-line command");

                pp::hud::CallBoxState cb;
                pp::hud::HudScreenState cbScreens;
                check(!cb.executeCommand("callbox on\ncallbox off", &cbScreens, &msg) &&
                          msg == "Single-line callbox command required.",
                      "CallBoxState rejects LF multi-line command");
                check(!cb.executeCommand("usecallbox 1\rusecallbox 0", &cbScreens, &msg) &&
                          msg == "Single-line callbox command required.",
                      "CallBoxState rejects CR multi-line command");

                pp::hud::OpticsState op;
                check(!op.executeConsoleCommand("setbinoc 1\nsetbinoc 0", &msg) &&
                          msg == "Single-line optics command required.",
                      "OpticsState rejects LF multi-line command");
                check(!op.executeConsoleCommand("setscope 1\r\nsetscope 0", &msg) &&
                          msg == "Single-line optics command required.",
                      "OpticsState rejects CRLF multi-line command");

                pp::hud::HudScreenState sc;
                check(!sc.executeCommand("layout h binocinfo\nlayout h hud", &msg) &&
                          msg == "Single-line layout command required.",
                      "HudScreenState rejects LF multi-line command");
                check(!sc.executeCommand("layout h binocinfo\rlayout h hud", &msg) &&
                          msg == "Single-line layout command required.",
                      "HudScreenState rejects CR multi-line command");

                // Trailing/leading CR/LF must not be stripped away before single-line validation.
                check(!hr.executeConsoleCommand("hud help\n", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects trailing LF command");
                check(!hr.executeConsoleCommand("\rhud status", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects leading CR command");
                check(!hr.executeConsoleCommand("   \r\n   ", &msg) &&
                          msg == "Single-line HUD command required.",
                      "HudRuntime rejects whitespace-only CRLF command");

                pp::hud::ScreenLayoutCommand parsed{};
                check(!pp::hud::parseLayoutCommand("layout s gameinfo\nscreens.scr:windialog", parsed),
                      "parseLayoutCommand rejects embedded LF");
                check(!pp::hud::parseLayoutCommand("layout h binocinfo\n", parsed),
                      "parseLayoutCommand rejects trailing LF");
                check(!pp::hud::parseLayoutCommand("layout h binocinfo\r\n", parsed),
                      "parseLayoutCommand rejects trailing CRLF");
            }

            // Whitespace-only CR/LF must report single-line error instead of empty command.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::SoundRuntime rt(nullBackend);
                std::string msg = "stale";
                check(!rt.executeConsoleCommand("   \r\n   ", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects whitespace-only CRLF command");
                check(!rt.executeConsoleCommand("\n", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects bare LF command");
                check(!rt.executeConsoleCommand("\r", &msg) &&
                          msg == "Single-line sound command required.",
                      "SoundRuntime rejects bare CR command");

                pp::audio::AudioHudSession sess(nullBackend);
                check(!sess.executeConsoleCommand("   \r\n   ", &msg) &&
                          msg == "Single-line session command required.",
                      "AudioHudSession rejects whitespace-only CRLF command");
                check(!sess.executeConsoleCommand("\n", &msg) &&
                          msg == "Single-line session command required.",
                      "AudioHudSession rejects bare LF command");
                check(!sess.executeConsoleCommand("\r", &msg) &&
                          msg == "Single-line session command required.",
                      "AudioHudSession rejects bare CR command");

                pp::audio::AudioBusController bus;
                check(!bus.executeCommand("   \r\n   ", &msg) &&
                          msg == "Single-line audio bus command required.",
                      "AudioBusController rejects whitespace-only CRLF command");

                pp::hud::CallBoxState cb;
                pp::hud::HudScreenState cbScreens;
                check(!cb.executeCommand("   \r\n   ", &cbScreens, &msg) &&
                          msg == "Single-line callbox command required.",
                      "CallBoxState rejects whitespace-only CRLF command");

                pp::hud::OpticsState op;
                check(!op.executeConsoleCommand("   \r\n   ", &msg) &&
                          msg == "Single-line optics command required.",
                      "OpticsState rejects whitespace-only CRLF command");

                pp::hud::HudScreenState sc;
                check(!sc.executeCommand("   \r\n   ", &msg) &&
                          msg == "Single-line layout command required.",
                      "HudScreenState rejects whitespace-only CRLF command");
            }

            // CR-only and mixed CR/CRLF/LF line endings in loadMapSoundEmitters and BitmapFontAtlas.
            {
                pp::audio::NullAudioBackend nullBackend;
                pp::audio::SoundRuntime rt(nullBackend);
                std::vector<std::string> logs;
                std::vector<std::string> errs;
                const std::string crCfg =
                    "mapsound cr_one wind 1 2 3\r"
                    "\r"
                    "mapsound cr_bad wind bad 2 3\r"
                    "mapsoundloop cr_two rain 4 5 6 80 5\r\n"
                    "mapsound cr_three bird 7 8 9\n";
                const std::size_t reg = rt.loadMapSoundEmitters(crCfg, &logs, &errs);
                check(reg == 3 && logs.size() == 3,
                      "loadMapSoundEmitters splits CR-only, CRLF, and LF lines cleanly");
                check(errs.size() == 1 && errs[0].find("line 3:") != std::string::npos,
                      "loadMapSoundEmitters tracks exact line numbers across CR-only blank lines");

                pp::hud::BitmapFontMetrics metrics{};
                metrics.glyphWidth = 8.0f;
                metrics.glyphHeight = 12.0f;
                metrics.advanceX = 10.0f;
                metrics.lineSpacing = 14.0f;
                pp::hud::BitmapFontAtlas atlas("test_font", metrics);
                check(near(atlas.measureTextWidth("AB\rCDE", 1.0f), 30.0f),
                      "BitmapFontAtlas::measureTextWidth breaks lines on bare CR");
                check(near(atlas.measureTextWidth("AB\r\nCDE", 1.0f), 30.0f),
                      "BitmapFontAtlas::measureTextWidth breaks lines on CRLF");
                check(near(atlas.measureTextWidth("AB\nCDE", 1.0f), 30.0f),
                      "BitmapFontAtlas::measureTextWidth breaks lines on LF");

                const auto crLines = atlas.wrapLines("alpha\rbeta\r\ngamma\ndelta", 100.0f, 1.0f, true);
                check(crLines.size() == 4 &&
                          crLines[0] == "alpha" &&
                          crLines[1] == "beta" &&
                          crLines[2] == "gamma" &&
                          crLines[3] == "delta",
                      "BitmapFontAtlas::wrapLines splits bare CR, CRLF, and LF identically");
                const auto crEmpty = atlas.wrapLines("a\r\rb", 100.0f, 1.0f, true);
                check(crEmpty.size() == 3 &&
                          crEmpty[0] == "a" &&
                          crEmpty[1].empty() &&
                          crEmpty[2] == "b",
                      "BitmapFontAtlas::wrapLines preserves blank bare-CR lines");
            }

            // Optics parseInt/parseBoolInt sign/whitespace symmetry & weather multi-level parent trim.
            {
                pp::hud::OpticsState op;
                std::string msg;
                check(op.executeConsoleCommand("cl_scopeindex +2", &msg) &&
                          op.scopeIndex() == 2,
                      "OpticsState cl_scopeindex accepts leading '+' sign");
                check(!op.executeConsoleCommand("cl_scopeindex +", &msg),
                      "OpticsState cl_scopeindex rejects bare '+' sign");
                check(!op.executeConsoleCommand("cl_scopeindex -", &msg),
                      "OpticsState cl_scopeindex rejects bare '-' sign");
                check(!op.executeConsoleCommand("cl_scopeindex 2147483648", &msg),
                      "OpticsState cl_scopeindex rejects INT32 overflow");
                check(op.executeConsoleCommand("setbinoc yes no", &msg) &&
                          op.isBinocActive() && !op.isNightVisionActive(),
                      "OpticsState setbinoc accepts yes/no");
                check(!op.executeConsoleCommand("setscope 1 +2147483648", &msg),
                      "OpticsState setscope rejects +INT32 overflow");

                const std::string weatherSss =
                    "object WeatherBase\n"
                    "{\n"
                    "    set LoopSound \"Ambient:rain01\"\n"
                    "    set LoopMinVolume -2000\n"
                    "    set MinElements 0\n"
                    "    set MaxElements 10\n"
                    "}\n"
                    "object WeatherMid:WeatherBase\n"
                    "{\n"
                    "    set IsWet 1\n"
                    "}\n"
                    "object WeatherElementRain:WeatherMid\n"
                    "{\n"
                    "    set MaxElements 20\n"
                    "}\n";
                const auto wdoc = pp::sss::parse(weatherSss);
                const auto wcfg = pp::audio::parseWeatherAudioConfig(wdoc);
                const auto* rain = wcfg.findElement("WeatherElementRain");
                check(rain != nullptr &&
                          rain->loopSoundStem == "rain01" &&
                          rain->loopMinVolumeMb == -2000 &&
                          rain->isWet &&
                          rain->maxElements == 20,
                      "parseWeatherAudioConfig trims multi-level parent names");
            }

            // Parser symmetry across AudioBusController, SoundRuntime, and HudRuntime:
            // float underflow (ERANGE), hex prefix rejection, leading '+' sign, and yes/no bools.
            {
                pp::audio::AudioBusController bus;
                std::string msg;
                check(!bus.executeCommand("bus sfx 1e-50", &msg),
                      "AudioBusController rejects float underflow ERANGE");
                check(!bus.executeCommand("bus sfx +0x1", &msg),
                      "AudioBusController rejects signed hex prefix");
                check(bus.executeCommand("bus sfx +0.5", &msg) &&
                          near(bus.busGain(pp::audio::AudioBus::Sfx), 0.5f, 1e-5f),
                      "AudioBusController accepts leading '+' float");

                pp::audio::SoftwareAudioMixer srMixer;
                pp::audio::SoundRuntime sr(srMixer);
                std::vector<std::string> errors;
                const std::size_t underflowLoaded = sr.loadMapSoundEmitters(
                    "mapsoundloop bad_uf stem 1e-50 0 0 50 1 1 0\n"
                    "mapsoundloop ok_yes stem +1 0 0 50 1 1 yes\n",
                    nullptr, &errors);
                check(underflowLoaded == 1 && errors.size() == 1,
                      "SoundRuntime rejects float underflow ERANGE and accepts '+' float and 'yes' bool");
                const auto* okEm = sr.findEmitter("ok_yes");
                check(okEm != nullptr && okEm->isAmbientAnimal &&
                          near(okEm->params.position.x, 1.0f, 1e-5f),
                      "SoundRuntime parses '+' coord and 'yes' ambient-animal flag");

                pp::hud::HudRuntime hr;
                check(!hr.executeConsoleCommand("cl_huddepth 1e-50", &msg),
                      "HudRuntime rejects float underflow ERANGE");
                check(!hr.executeConsoleCommand("cl_huddepth +0x1", &msg),
                      "HudRuntime rejects signed hex prefix");
                check(hr.executeConsoleCommand("cl_huddepth +1.5", &msg),
                      "HudRuntime accepts leading '+' float");
                check(hr.executeConsoleCommand("cl_hud no", &msg) && !hr.config().clHud,
                      "HudRuntime accepts 'no' bool");
                check(hr.executeConsoleCommand("cl_hud yes", &msg) && hr.config().clHud,
                      "HudRuntime accepts 'yes' bool");

                // Integer/unsigned parser hardening in SoundRuntime.
                check(sr.executeConsoleCommand("sound format 44100 2 16", &msg),
                      "SoundRuntime accepts valid unsigned format tokens");
                check(!sr.executeConsoleCommand("sound format +44100 2 16", &msg),
                      "SoundRuntime rejects leading '+' unsigned token");
                check(!sr.executeConsoleCommand("sound format -44100 2 16", &msg),
                      "SoundRuntime rejects negative unsigned token");
                check(!sr.executeConsoleCommand("sound format 0xAC44 2 16", &msg),
                      "SoundRuntime rejects hex unsigned token");
                check(!sr.executeConsoleCommand("sound format 44100 65536 16", &msg),
                      "SoundRuntime rejects uint16 overflow in sound format");
                check(sr.executeConsoleCommand("sound error -2005401480", &msg),
                      "SoundRuntime accepts negative 32-bit signed int error code");
                check(!sr.executeConsoleCommand("sound error 2147483648", &msg),
                      "SoundRuntime rejects INT_MAX+1 overflow");
                check(!sr.executeConsoleCommand("sound error 0x10", &msg),
                      "SoundRuntime rejects hex prefix in signed int parser");

                // parseLayoutCommand and CallBoxState whitespace symmetry (\v / \f).
                pp::hud::ScreenLayoutCommand layoutCmd{};
                check(pp::hud::parseLayoutCommand("layout\vs\fhud\tscreens.scr:hudtime", layoutCmd) &&
                          layoutCmd.op == pp::hud::ScreenCommandOp::Show &&
                          layoutCmd.layer == "hud" &&
                          layoutCmd.target == "screens.scr:hudtime",
                      "parseLayoutCommand accepts vertical-tab and form-feed whitespace");
                check(!pp::hud::parseLayoutCommand("layout s hud\rscreens.scr:hudtime", layoutCmd),
                      "parseLayoutCommand rejects CR in command");

                pp::hud::CallBoxState cb;
                cb.setTargets(pp::hud::makeDefaultCallBoxTargets());
                check(cb.executeCommand("usecallbox\vyes", nullptr, &msg) && cb.isEquipped(),
                      "CallBoxState accepts vertical-tab and 'yes' bool");
                check(cb.executeCommand("usecallbox\fno", nullptr, &msg) && !cb.isEquipped(),
                      "CallBoxState accepts form-feed and 'no' bool");
                check(!cb.executeCommand("usecallbox yes extra", nullptr, &msg),
                      "CallBoxState rejects extra trailing token");

                // Extreme finite scaling and NaN/Inf safety in computeSpatialGains, projectRadarBlip,
                // BitmapFontMetrics::measureTextWidth, and computeHudLayout.
                {
                    pp::audio::ListenerState bigListener{};
                    bigListener.position = {0.0f, 0.0f, 0.0f};
                    bigListener.right = {1e25f, 0.0f, 0.0f};
                    pp::audio::SpatialSoundParams bigParams{};
                    bigParams.positional = true;
                    bigParams.position = {1e25f, 0.0f, 0.0f};
                    bigParams.minDistance = 1e24f;
                    bigParams.maxDistance = 1e26f;
                    bigParams.rolloffFactor = 1.0f;
                    bigParams.baseGain = 1.0f;
                    const auto g = pp::audio::computeSpatialGains(bigListener, bigParams);
                    check(std::isfinite(g.distance) && g.distance > 0.0f &&
                              std::isfinite(g.pan) && g.pan > 0.99f &&
                              std::isfinite(g.rightGain) && g.rightGain > 0.0f &&
                              std::isfinite(g.leftGain),
                          "computeSpatialGains uses hypot without overflowing 1e25 coordinates or right vector");

                    pp::audio::SpatialSoundParams nanParams = bigParams;
                    nanParams.position = {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
                    const auto gNan = pp::audio::computeSpatialGains(bigListener, nanParams);
                    check(gNan.distance == 0.0f && gNan.attenuation == 0.0f &&
                              gNan.leftGain == 0.0f && gNan.rightGain == 0.0f,
                          "computeSpatialGains returns zeroed gains on NaN position");

                    pp::hud::RadarBlipInput bigBlip{};
                    bigBlip.id = "far";
                    bigBlip.worldX = 1e25f;
                    bigBlip.worldZ = 0.0f;
                    const auto pb = pp::hud::projectRadarBlip(0.0f, 0.0f, 0.0f, 1e24f, 120.0f, bigBlip);
                    check(std::isfinite(pb.distance) && pb.distance > 0.0f &&
                              pb.clampedToEdge && std::isfinite(pb.radarX) && std::isfinite(pb.radarY),
                          "projectRadarBlip stays finite and clamps edge at 1e25 coordinates");

                    pp::hud::BitmapFontMetrics fm{};
                    fm.glyphWidth = 8.0f;
                    fm.advanceX = 8.0f;
                    check(fm.measureTextWidth("overflow", 1e38f) == 0.0f,
                          "BitmapFontMetrics::measureTextWidth guards float overflow");

                    pp::hud::HudConfig badCfg{};
                    badCfg.viewportWidth = std::numeric_limits<float>::quiet_NaN();
                    badCfg.viewportHeight = std::numeric_limits<float>::infinity();
                    badCfg.font.lineSpacing = std::numeric_limits<float>::quiet_NaN();
                    badCfg.font.glyphHeight = std::numeric_limits<float>::infinity();
                    pp::hud::HudSnapshot badSnap{};
                    badSnap.crosshairBarValue = std::numeric_limits<float>::quiet_NaN();
                    badSnap.missionTimeSeconds = std::numeric_limits<float>::infinity();
                    badSnap.showHudTime = true;
                    const auto badLayout = pp::hud::computeHudLayout(badCfg, badSnap);
                    check(badLayout.crosshairBar.empty() &&
                              std::isfinite(badLayout.anchors.hudWeapon.x) &&
                              std::isfinite(badLayout.anchors.hudTime.y),
                          "computeHudLayout stays finite with NaN/Inf config and snapshot values");

                    // Extreme-float safety in computeDinoSoundMillibels and SoftwareAudioMixer::mixFloat.
                    const std::int32_t mbMidExtreme =
                        pp::audio::computeDinoSoundMillibels(0.0f, -1e38f, 1e38f);
                    check(mbMidExtreme == -2500,
                          "computeDinoSoundMillibels avoids overflow at extreme symmetric bounds");
                    const std::int32_t mbEndExtreme =
                        pp::audio::computeDinoSoundMillibels(1e38f, -1e38f, 1e38f);
                    check(mbEndExtreme == -5000,
                          "computeDinoSoundMillibels stays finite at extreme upper bound");

                    pp::audio::AudioClip extremeClip{};
                    extremeClip.stem = "extreme_test";
                    extremeClip.sampleRate = 44100;
                    extremeClip.channels = 1;
                    extremeClip.pcm.assign(64, 16000);
                    pp::audio::SoftwareAudioMixer extremeMixer(44100);
                    pp::audio::SpatialSoundParams extremeParams{};
                    extremeParams.positional = true;
                    extremeParams.position = {1e30f, 0.0f, 0.0f};
                    extremeParams.minDistance = 1e-3f;
                    extremeParams.maxDistance = 3e38f;
                    extremeParams.rolloffFactor = 1e38f;
                    extremeParams.baseGain = 1e30f;
                    const auto eh = extremeMixer.play(extremeClip, extremeParams);
                    check(eh != pp::audio::kInvalidVoice,
                          "SoftwareAudioMixer accepts extreme spatial params safely");
                    check(extremeMixer.fadeVoiceGain(eh, 1e30f, 1e-308, false),
                          "SoftwareAudioMixer accepts subnormal fade duration");
                    std::vector<float> extremeOut;
                    extremeMixer.mixFloat(16, extremeOut);
                    bool allFiniteClamped = (extremeOut.size() == 32);
                    for (float s : extremeOut) {
                        if (!std::isfinite(s) || s < -1.0f || s > 1.0f) {
                            allFiniteClamped = false;
                            break;
                        }
                    }
                    check(allFiniteClamped,
                          "SoftwareAudioMixer::mixFloat outputs finite clamped samples under extreme floats");

                    // Extreme-double dtSec safety in AudioBusController::updateDuck.
                    pp::audio::AudioBusController extremeBus;
                    extremeBus.setDuckLevel(0.25f);
                    extremeBus.setDuckRampTimes(1e-30f, 1e-30f);
                    extremeBus.setDuckActive(true);
                    extremeBus.updateDuck(1e308);
                    check(std::isfinite(extremeBus.currentDuckGain()) &&
                              near(extremeBus.currentDuckGain(), 0.25f, 1e-5f),
                          "AudioBusController::updateDuck snaps cleanly on 1e308 dtSec attack");
                    extremeBus.setDuckActive(false);
                    extremeBus.updateDuck(1e308);
                    check(std::isfinite(extremeBus.currentDuckGain()) &&
                              near(extremeBus.currentDuckGain(), 1.0f, 1e-5f),
                          "AudioBusController::updateDuck snaps cleanly on 1e308 dtSec release");
                    extremeBus.setDuckRampTimes(1.0f, 1.0f);
                    extremeBus.setDuckActive(true);
                    extremeBus.updateDuck(0.5);
                    check(std::isfinite(extremeBus.currentDuckGain()) &&
                              near(extremeBus.currentDuckGain(), 0.625f, 1e-4f),
                          "AudioBusController::updateDuck interpolates linearly at normal dtSec");

                    // Extreme-float safety in HUD layout / wind / radar / digit / font helpers.
                    const float maxF = std::numeric_limits<float>::max();
                    const float nanF = std::numeric_limits<float>::quiet_NaN();
                    check(std::isfinite(pp::hud::mpsToMph(maxF)) &&
                              pp::hud::mpsToMph(maxF) == maxF &&
                              pp::hud::mpsToMph(nanF) == 0.0f &&
                              std::isfinite(pp::hud::mphToMps(maxF)) &&
                              pp::hud::mphToMps(nanF) == 0.0f,
                          "mpsToMph/mphToMps clamp extreme float overflow and reject NaN");

                    const auto extremeReticle = pp::hud::computeReticleLayout(
                        1024.0f, 768.0f,
                        pp::hud::ReticleMode::Indicator,
                        pp::hud::ReticleColor::Neutral,
                        maxF);
                    bool reticleFinite = !extremeReticle.sprites.empty();
                    for (const auto& s : extremeReticle.sprites) {
                        reticleFinite = reticleFinite && std::isfinite(s.rect.x) &&
                                        std::isfinite(s.rect.y) && std::isfinite(s.rect.w) &&
                                        std::isfinite(s.rect.h);
                    }
                    check(reticleFinite,
                          "computeReticleLayout stays finite with FLT_MAX spread");

                    pp::hud::RadarBlipInput extremeBlip{"ext", pp::hud::CompassBlipKind::Dino, 3e38f, 0.0f};
                    const auto projExt = pp::hud::projectRadarBlip(-3e38f, 0.0f, 0.0f, 200.0f, 120.0f, extremeBlip);
                    check(std::isfinite(projExt.distance) &&
                              std::isfinite(projExt.worldBearingDeg) &&
                              near(projExt.worldBearingDeg, 90.0f, 0.5f) &&
                              projExt.clampedToEdge &&
                              std::isfinite(projExt.radarX) && std::isfinite(projExt.radarY),
                          "projectRadarBlip computes bearing in double for opposite extreme floats");

                    const auto extDigits = pp::hud::layoutNumericDigits(
                        123, maxF, 0.0f, maxF, 20.0f, maxF, "ext_d");
                    bool digitsFinite = extDigits.size() == 3u;
                    for (const auto& d : extDigits) {
                        digitsFinite = digitsFinite && std::isfinite(d.rect.x) && std::isfinite(d.rect.y);
                    }
                    check(digitsFinite,
                          "layoutNumericDigits clamps cursor X cleanly under FLT_MAX step");

                    pp::hud::HudSpriteCatalog extCatalog;
                    pp::hud::HudSpriteMeta dMeta;
                    dMeta.stem = "hud_icon_0";
                    dMeta.width = 64;
                    dMeta.height = 64;
                    extCatalog.addEntry(std::move(dMeta));
                    pp::hud::BitmapFontMetrics extMetrics{};
                    check(extCatalog.deriveDigitFontMetrics(extMetrics, maxF) &&
                              std::isfinite(extMetrics.glyphWidth) &&
                              std::isfinite(extMetrics.glyphHeight) &&
                              std::isfinite(extMetrics.advanceX) &&
                              std::isfinite(extMetrics.lineSpacing),
                          "deriveDigitFontMetrics clamps metrics cleanly under FLT_MAX scale");

                    // hud_font extreme-float overflow hardening
                    pp::hud::BitmapFontMetrics hugeFont{maxF, maxF, maxF, maxF};
                    pp::hud::BitmapFontAtlas hugeAtlas("huge", hugeFont);
                    check(std::isfinite(hugeAtlas.lineHeight(2.0f)) &&
                              std::isfinite(hugeAtlas.measureTextWidth("ABC", 2.0f)),
                          "BitmapFontAtlas lineHeight and measureTextWidth stay finite under FLT_MAX");
                    pp::hud::TextBoxStyle hugeStyle{};
                    hugeStyle.scale = 2.0f;
                    hugeStyle.alignH = pp::hud::TextAlignH::Center;
                    hugeStyle.alignV = pp::hud::TextAlignV::Middle;
                    hugeStyle.clipToRect = false;
                    const auto hugeBox = hugeAtlas.layoutTextBox("AB\nCD", {0.0f, 0.0f, maxF, maxF}, hugeStyle);
                    bool hugeBoxFinite = !hugeBox.lines.empty();
                    for (const auto& ln : hugeBox.lines) {
                        hugeBoxFinite = hugeBoxFinite && std::isfinite(ln.x) && std::isfinite(ln.y) &&
                                        std::isfinite(ln.width);
                    }
                    check(hugeBoxFinite,
                          "BitmapFontAtlas layoutTextBox stays finite under FLT_MAX bounds and font");
                    check(hugeAtlas.populateDigitsFromCatalog(extCatalog, maxF) == 1u &&
                              std::isfinite(hugeAtlas.fallbackMetrics().glyphWidth) &&
                              std::isfinite(hugeAtlas.fallbackMetrics().lineSpacing),
                          "BitmapFontAtlas populateDigitsFromCatalog clamps under FLT_MAX scale");

                    // hud_optics extreme-float overflow hardening
                    pp::hud::EquipTimerBank extTimers{};
                    extTimers.timers[0] = maxF;
                    extTimers.limits[0] = maxF;
                    pp::hud::tickEquipTimers(extTimers, true, maxF);
                    check(std::isfinite(extTimers.timers[0]) &&
                              extTimers.timers[0] == pp::hud::kEquipTimerSaturated,
                          "tickEquipTimers saturates cleanly instead of overflowing to inf");

                    pp::hud::OpticsState extOptics;
                    extOptics.setBinoc(true, false);
                    extOptics.setTargetTelemetry(true, "Raptor", 50.0f, 90.0f);
                    const auto extOptLayout = extOptics.buildOverlayLayout(1024.0f, 768.0f, hugeFont);
                    bool optFinite = !extOptLayout.texts.empty();
                    for (const auto& t : extOptLayout.texts) {
                        optFinite = optFinite && std::isfinite(t.x) && std::isfinite(t.y);
                    }
                    check(optFinite,
                          "OpticsState buildOverlayLayout stays finite under FLT_MAX lineSpacing");

                    // hud_callbox extreme-float overflow hardening
                    pp::hud::CallBoxState extCall;
                    extCall.setTargets({{"Raptor", "raptor_roar", 100.0f, false}});
                    extCall.setCallDurationSec(4.0);
                    extCall.equip();
                    extCall.triggerCall();
                    check(extCall.update(std::numeric_limits<double>::max()) &&
                              extCall.phase() == pp::hud::CallBoxPhase::Idle,
                          "CallBoxState update handles DBL_MAX dt without sticking in inf");
                    extCall.triggerCall();
                    pp::hud::HudConfig extCfg{};
                    extCfg.clHud = true;
                    extCfg.font = hugeFont;
                    pp::hud::HudScreenAnchors extAnchors{};
                    extAnchors.hudCallbox = {maxF, maxF, maxF, maxF};
                    const auto extCbLayout = extCall.buildLayout(extCfg, extAnchors);
                    bool cbFinite = !extCbLayout.texts.empty() && !extCbLayout.sprites.empty();
                    for (const auto& t : extCbLayout.texts) {
                        cbFinite = cbFinite && std::isfinite(t.x) && std::isfinite(t.y);
                    }
                    for (const auto& sp : extCbLayout.sprites) {
                        cbFinite = cbFinite && std::isfinite(sp.rect.x) && std::isfinite(sp.rect.y) &&
                                   std::isfinite(sp.rect.w) && std::isfinite(sp.rect.h);
                    }
                    check(cbFinite,
                          "CallBoxState buildLayout stays finite under FLT_MAX anchors and font");

                    // script_audio, weather_audio, and sound_scene extreme-float / trim hardening
                    const pp::sss::Document extDinoDoc = pp::sss::parse(
                        "Object BaseDino\n"
                        "{\n"
                        "  set FootSound00 \"base_step\"\n"
                        "}\n"
                        "Object ChildDino:BaseDino\n"
                        "{\n"
                        "  set DeathDropSoundDelay \"1e300\"\n"
                        "}\n");
                    const auto extDinos = pp::audio::parseDinoAudio(extDinoDoc);
                    check(extDinos.size() == 2 &&
                              extDinos[1].name == "ChildDino" &&
                              extDinos[1].parentName == "BaseDino" &&
                              extDinos[1].deathDropSoundDelaySec == 0.0f &&
                              !extDinos[1].footSoundStems.empty(),
                          "parseDinoAudio inherits parent and rejects out-of-range double delay");

                    pp::audio::WeatherElementAudio extWx{};
                    extWx.loopMinVolumeMb = -2000;
                    extWx.maxElements = std::numeric_limits<std::int32_t>::max();
                    check(pp::audio::computeWeatherLoopMillibels(extWx, maxF) == 0 &&
                              pp::audio::computeWeatherLoopMillibels(extWx, 0.0f) == -2000,
                          "computeWeatherLoopMillibels handles INT32_MAX maxElements and FLT_MAX count");

                    pp::audio::ScheduledSoundQueue extQueue;
                    pp::audio::SpatialSoundParams extSp{};
                    extSp.minDistance = maxF;
                    extSp.maxDistance = 0.0f;
                    extQueue.schedule("missing", 0.0, extSp);
                    pp::audio::NullAudioBackend extNull;
                    pp::audio::AudioBank extBank;
                    pp::audio::AudioCueTable extCues;
                    pp::audio::ListenerState extListener{};
                    bool spFinite = false;
                    extQueue.tick(0.016, extNull, extBank, extCues, extListener,
                                  [&](pp::audio::SpatialSoundParams sp) {
                                      spFinite = std::isfinite(sp.minDistance) &&
                                                 std::isfinite(sp.maxDistance);
                                      return sp;
                                  });
                    check(spFinite,
                          "ScheduledSoundQueue sanitizeSpatialParams stays finite under FLT_MAX minDistance");

                    const pp::audio::PlayerAttachmentPose extPose =
                        pp::audio::computePlayerAttachmentPose(
                            pp::audio::Vec3{maxF, maxF, -maxF},
                            pp::audio::Vec3{maxF, -maxF, 0.0f},
                            pp::audio::Vec3{maxF, maxF, -maxF},
                            pp::audio::Vec3{maxF, -maxF, maxF},
                            maxF,
                            maxF);
                    check(std::isfinite(extPose.worldPosition.x) &&
                              std::isfinite(extPose.worldPosition.y) &&
                              std::isfinite(extPose.worldPosition.z) &&
                              std::isfinite(extPose.rotationDeg.x) &&
                              std::isfinite(extPose.rotationDeg.y) &&
                              std::isfinite(extPose.rotationDeg.z),
                          "computePlayerAttachmentPose stays finite under FLT_MAX inputs");

                    pp::audio::SoftwareAudioMixer extMixer(44100);
                    pp::audio::AudioHudSession extSess(extMixer);
                    extSess.sound().bank().addClip(makeConstClip("ws-mine-beep", 22050, 256, 1200));
                    extSess.sound().populateDefaultCues();
                    extSess.applyPlayerProjectileHit(1.0f, false, 10.0f, 3, false, 0, 0);
                    extSess.deployStasisMine(0xBEEFu);
                    pp::hud::HudSnapshot extSnap{};
                    extSnap.vitals.health = 0.8f;
                    const auto extStep = extSess.step(extSnap, 1e300);
                    check(extStep.hurtFlashRemainingSec == 0.0f &&
                              extStep.stunTimerSec == 0.0f &&
                              extStep.itemUsedDialogMs == 0u &&
                              extSess.stasisMineBeepTimerSec() == 0.0f &&
                              extSess.stats().stasisMineBeeps == 0,
                          "AudioHudSession step clamps extreme double dt without overflow");

                    pp::hud::TsuKeyLegendConfig extLegendCfg{};
                    extLegendCfg.x = maxF;
                    extLegendCfg.y = maxF;
                    extLegendCfg.width = maxF;
                    extLegendCfg.rowHeight = maxF;
                    extLegendCfg.iconSize = maxF;
                    const auto extLegend = pp::hud::computeTsuKeyLegend(extLegendCfg);
                    bool legendFinite = std::isfinite(extLegend.bounds.x) &&
                                        std::isfinite(extLegend.bounds.y) &&
                                        std::isfinite(extLegend.bounds.w) &&
                                        std::isfinite(extLegend.bounds.h);
                    for (const auto& s : extLegend.sprites) {
                        legendFinite = legendFinite && std::isfinite(s.rect.x) &&
                                       std::isfinite(s.rect.y) &&
                                       std::isfinite(s.rect.w) &&
                                       std::isfinite(s.rect.h);
                    }
                    for (const auto& t : extLegend.texts) {
                        legendFinite = legendFinite && std::isfinite(t.x) && std::isfinite(t.y);
                    }
                    check(legendFinite,
                          "computeTsuKeyLegend stays finite under FLT_MAX inputs");

                    const auto extScreenAnchors = pp::hud::computeHudScreenAnchors(maxF, maxF, maxF);
                    const bool anchorsFinite =
                        std::isfinite(extScreenAnchors.hudWeapon.x) &&
                        std::isfinite(extScreenAnchors.hudWeapon.y) &&
                        std::isfinite(extScreenAnchors.hudWeapon.w) &&
                        std::isfinite(extScreenAnchors.hudWeapon.h) &&
                        std::isfinite(extScreenAnchors.hudCallbox.x) &&
                        std::isfinite(extScreenAnchors.hudCallbox.y) &&
                        std::isfinite(extScreenAnchors.hudCallbox.w) &&
                        std::isfinite(extScreenAnchors.hudCallbox.h) &&
                        std::isfinite(extScreenAnchors.hudTime.x) &&
                        std::isfinite(extScreenAnchors.hudTime.y) &&
                        std::isfinite(extScreenAnchors.hudTime.w) &&
                        std::isfinite(extScreenAnchors.hudTime.h) &&
                        std::isfinite(extScreenAnchors.binocInfo.x) &&
                        std::isfinite(extScreenAnchors.binocInfo.y) &&
                        std::isfinite(extScreenAnchors.binocInfo.w) &&
                        std::isfinite(extScreenAnchors.binocInfo.h);
                    check(anchorsFinite,
                          "computeHudScreenAnchors stays finite under FLT_MAX inputs");

                    pp::hud::RadarDiscConfig extDisc{};
                    extDisc.centerX = maxF;
                    extDisc.centerY = -maxF;
                    extDisc.diameter = maxF;
                    extDisc.blipSize = maxF;
                    pp::hud::ProjectedBlip extBlip{};
                    extBlip.id = "ext";
                    extBlip.kind = pp::hud::CompassBlipKind::Dino;
                    extBlip.radarX = 1.0f;
                    extBlip.radarY = -1.0f;
                    const auto extDiscSprites =
                        pp::hud::computeRadarDiscLayout(extDisc, 0.0f, {extBlip});
                    bool discFinite = !extDiscSprites.empty();
                    for (const auto& s : extDiscSprites) {
                        discFinite = discFinite && std::isfinite(s.rect.x) &&
                                     std::isfinite(s.rect.y) &&
                                     std::isfinite(s.rect.w) &&
                                     std::isfinite(s.rect.h);
                    }
                    check(discFinite,
                          "computeRadarDiscLayout stays finite under FLT_MAX inputs");

                    const pp::hud::HudRect extRect{maxF, -maxF, maxF, -maxF};
                    check(std::isfinite(extRect.centerX()) &&
                              std::isfinite(extRect.centerY()) &&
                              std::isfinite(extRect.right()) &&
                              std::isfinite(extRect.bottom()),
                          "HudRect accessors stay finite under FLT_MAX inputs");

                    pp::hud::HudConfig extHudCfg{};
                    extHudCfg.viewportWidth = maxF;
                    extHudCfg.viewportHeight = maxF;
                    extHudCfg.font.glyphWidth = maxF;
                    extHudCfg.font.glyphHeight = maxF;
                    extHudCfg.font.advanceX = maxF;
                    extHudCfg.font.lineSpacing = maxF;
                    pp::hud::HudSnapshot extHudSnap{};
                    extHudSnap.crosshairBarValue = 0.5f;
                    extHudSnap.callboxActive = true;
                    extHudSnap.callboxText = "TEST";
                    extHudSnap.showHudTime = true;
                    extHudSnap.missionTimeSeconds = maxF;
                    extHudSnap.binocTarget.active = true;
                    extHudSnap.binocTarget.targetName = "Raptor";
                    extHudSnap.binocTarget.distanceMeters = 50.0f;
                    extHudSnap.binocTarget.zoomFactor = 4.0f;
                    extHudSnap.areaLimitations.valid = true;
                    extHudSnap.areaLimitations.visionPct = 80.0f;
                    extHudSnap.areaLimitations.scentPct = 60.0f;
                    extHudSnap.areaLimitations.soundPct = 40.0f;
                    extHudSnap.equipment = {
                        {0, "Lure", true, true},
                        {1, "Bait", true, false},
                        {2, "Mine", true, false},
                    };
                    const auto extHudLayout =
                        pp::hud::computeHudLayout(extHudCfg, extHudSnap);
                    bool hudLayoutFinite = !extHudLayout.sprites.empty() &&
                                           !extHudLayout.texts.empty();
                    for (const auto& s : extHudLayout.sprites) {
                        hudLayoutFinite = hudLayoutFinite &&
                                          std::isfinite(s.rect.x) &&
                                          std::isfinite(s.rect.y) &&
                                          std::isfinite(s.rect.w) &&
                                          std::isfinite(s.rect.h);
                    }
                    for (const auto& t : extHudLayout.texts) {
                        hudLayoutFinite = hudLayoutFinite &&
                                          std::isfinite(t.x) &&
                                          std::isfinite(t.y);
                    }
                    check(hudLayoutFinite,
                          "computeHudLayout stays finite under FLT_MAX inputs");

                    // Angle normalization and extreme-float bearing difference hardening
                    const float tinyNegNorm = pp::hud::normalizeAngleDeg(-1e-8f);
                    check(tinyNegNorm == 0.0f &&
                              std::isfinite(pp::hud::computeRelativeBearingDegrees(maxF, -maxF)) &&
                              near(pp::hud::computeRelativeBearingDegrees(10.0f, 350.0f), 20.0f, 1e-4f) &&
                              near(pp::hud::computeRelativeBearingDegrees(350.0f, 10.0f), -20.0f, 1e-4f) &&
                              pp::hud::computeRelativeBearingDegrees(
                                  std::numeric_limits<float>::quiet_NaN(), 0.0f) == 0.0f,
                          "normalizeAngleDeg keeps [0, 360) and computeRelativeBearingDegrees avoids overflow");
                    const auto fovExtBlip =
                        pp::hud::projectRadarBlip(0.0f, 0.0f, 0.0f, 200.0f, maxF, extremeBlip);
                    check(std::isfinite(fovExtBlip.compassStripU) &&
                              fovExtBlip.compassStripU >= 0.0f &&
                              fovExtBlip.compassStripU <= 1.0f &&
                              fovExtBlip.visibleOnCompassStrip,
                          "projectRadarBlip stays finite under FLT_MAX compassFovDeg");

                    // BitmapFontMetrics::measureTextWidth and computeReticleLayout float-overflow hardening
                    pp::hud::BitmapFontMetrics extFont{};
                    extFont.glyphWidth = maxF;
                    extFont.advanceX = maxF;
                    check(pp::hud::BitmapFontMetrics{}.measureTextWidth("") == 0.0f &&
                              extFont.measureTextWidth("A", 2.0f) == 0.0f &&
                              extFont.measureTextWidth("AB", 2.0f) == 0.0f &&
                              extFont.measureTextWidth("A", std::numeric_limits<float>::quiet_NaN()) == maxF &&
                              extFont.measureTextWidth("AB", std::numeric_limits<float>::quiet_NaN()) == 0.0f,
                          "BitmapFontMetrics measureTextWidth guards overflow under FLT_MAX inputs");

                    const auto extReticle = pp::hud::computeReticleLayout(
                        maxF, maxF, pp::hud::ReticleMode::Indicator, pp::hud::ReticleColor::Green, maxF);
                    bool extReticleFinite = !extReticle.sprites.empty();
                    for (const auto& s : extReticle.sprites) {
                        extReticleFinite = extReticleFinite &&
                                           std::isfinite(s.rect.x) &&
                                           std::isfinite(s.rect.y) &&
                                           std::isfinite(s.rect.w) &&
                                           std::isfinite(s.rect.h);
                    }
                    check(extReticleFinite,
                          "computeReticleLayout stays finite under FLT_MAX viewport and spread");

                    pp::hud::HudConfig windCfg{};
                    windCfg.viewportWidth = 800.0f;
                    windCfg.viewportHeight = 600.0f;
                    windCfg.clHud = true;
                    windCfg.clShowWind = true;
                    pp::hud::HudSnapshot windSnap{};
                    windSnap.vitals.windDirDeg = 45.0f;
                    windSnap.vitals.windSpeedMps = maxF;
                    windSnap.binocTarget.active = true;
                    windSnap.binocTarget.targetName = "TRex";
                    windSnap.binocTarget.distanceMeters = maxF;
                    windSnap.binocTarget.bearingDeg = 90.0f;
                    windSnap.binocTarget.zoomFactor = maxF;
                    const auto extHud = pp::hud::computeHudLayout(windCfg, windSnap);
                    bool foundWind = false;
                    bool windUntruncated = false;
                    bool foundBinocRange = false;
                    bool binocRangeUntruncated = false;
                    for (const auto& t : extHud.texts) {
                        if (t.id == "hud_wind") {
                            foundWind = true;
                            windUntruncated =
                                t.text.find(" MPH (") != std::string::npos &&
                                t.text.find("inf") == std::string::npos &&
                                t.text.size() >= 5 &&
                                t.text.compare(t.text.size() - 5, 5, " MPS)") == 0;
                        } else if (t.id == "hud_binoc_range") {
                            foundBinocRange = true;
                            binocRangeUntruncated =
                                t.text.find(" DEG  ") != std::string::npos &&
                                t.text.find("inf") == std::string::npos &&
                                !t.text.empty() && t.text.back() == 'x';
                        }
                    }
                    check(foundWind && windUntruncated,
                          "hud_wind does not truncate or produce inf under FLT_MAX windSpeedMps");
                    check(foundBinocRange && binocRangeUntruncated,
                          "hud_binoc_range does not truncate or produce inf under FLT_MAX telemetry");

                    // Long weapon names must not truncate ammo count or reload percentage.
                    pp::hud::HudConfig ammoCfg;
                    ammoCfg.viewportWidth = 1024.0f;
                    ammoCfg.viewportHeight = 768.0f;
                    ammoCfg.clHud = true;
                    ammoCfg.clAmmoString = true;

                    const std::string longName(130, 'W');
                    pp::hud::HudSnapshot ammoSnap;
                    ammoSnap.weapon.name = longName;
                    ammoSnap.weapon.ammoInMag = 7;
                    ammoSnap.weapon.ammoReserve = 42;
                    ammoSnap.weapon.reloading = false;
                    const auto ammoLayout = pp::hud::computeHudLayout(ammoCfg, ammoSnap);
                    bool ammoOk = false;
                    for (const auto& t : ammoLayout.texts) {
                        if (t.id == "hud_ammo_text") {
                            ammoOk = (t.text == (longName + " 7/42"));
                        }
                    }
                    check(ammoOk, "hud_ammo_text does not truncate long weapon name with ammo");

                    ammoSnap.weapon.reloading = true;
                    ammoSnap.weapon.reloadProgress = 0.75f;
                    const auto reloadLayout = pp::hud::computeHudLayout(ammoCfg, ammoSnap);
                    bool reloadOk = false;
                    for (const auto& t : reloadLayout.texts) {
                        if (t.id == "hud_ammo_text") {
                            reloadOk = (t.text == (longName + " RELOAD 75%"));
                        }
                    }
                    check(reloadOk, "hud_ammo_text does not truncate long weapon name while reloading");

                    // Extreme viewport keeps compass strip and radar disc finite.
                    pp::hud::HudConfig extVpCfg;
                    extVpCfg.viewportWidth = std::numeric_limits<float>::max();
                    extVpCfg.viewportHeight = std::numeric_limits<float>::max();
                    extVpCfg.clHud = true;
                    extVpCfg.showRadarDisc = true;
                    pp::hud::HudSnapshot extVpSnap;
                    const auto extVpLayout = pp::hud::computeHudLayout(extVpCfg, extVpSnap);
                    bool compassRadarFinite = false;
                    for (const auto& s : extVpLayout.sprites) {
                        if (s.id == "hud_compass_strip" || s.id == "radar_disc_bg") {
                            compassRadarFinite = std::isfinite(s.rect.x) &&
                                                 std::isfinite(s.rect.y) &&
                                                 std::isfinite(s.rect.w) &&
                                                 std::isfinite(s.rect.h);
                            if (!compassRadarFinite) break;
                        }
                    }
                    check(compassRadarFinite,
                          "hud_compass_strip and radar_disc_bg stay finite under FLT_MAX viewport");

                    // buildGameInfoPanel stays finite under FLT_MAX viewport and lineSpacing.
                    pp::hud::HudDialogContent extPanelContent;
                    extPanelContent.title = "EXT";
                    extPanelContent.bodyLines = {"Line one", "Line two"};
                    extPanelContent.showStats = true;
                    extPanelContent.elapsedSeconds = maxF;
                    extPanelContent.missionScore = 100;
                    extPanelContent.trophyWeightKg = maxF;
                    extPanelContent.footerHint = "Press Enter";
                    extPanelContent.font.lineSpacing = maxF;
                    const auto extPanel = pp::hud::buildGameInfoPanel(
                        maxF, maxF, pp::hud::ScreenLayoutSlot::MissionCompleteDialog, extPanelContent);
                    bool extPanelFinite = std::isfinite(extPanel.bounds.x) &&
                                          std::isfinite(extPanel.bounds.y) &&
                                          std::isfinite(extPanel.bounds.w) &&
                                          std::isfinite(extPanel.bounds.h);
                    for (const auto& s : extPanel.sprites) {
                        extPanelFinite = extPanelFinite &&
                                         std::isfinite(s.rect.x) &&
                                         std::isfinite(s.rect.y) &&
                                         std::isfinite(s.rect.w) &&
                                         std::isfinite(s.rect.h);
                    }
                    for (const auto& t : extPanel.texts) {
                        extPanelFinite = extPanelFinite &&
                                         std::isfinite(t.x) &&
                                         std::isfinite(t.y);
                    }
                    check(extPanelFinite,
                          "buildGameInfoPanel stays finite under FLT_MAX viewport and lineSpacing");

                    // SoftwareAudioMixer::play resets reused voice slots cleanly.
                    pp::audio::SoftwareAudioMixer reuseMixer(44100);
                    pp::audio::AudioClip reuseClip;
                    reuseClip.stem = "reuse_test";
                    reuseClip.sampleRate = 44100;
                    reuseClip.pcm.assign(4410, 12000);
                    pp::audio::SpatialSoundParams reuseParams;
                    reuseParams.positional = false;
                    reuseParams.loop = true;
                    const auto v1 = reuseMixer.play(reuseClip, reuseParams);
                    check(v1 != pp::audio::kInvalidVoice, "first voice allocated for reuse test");
                    check(reuseMixer.fadeVoiceGain(v1, 0.0f, 1.0, true),
                          "fade armed on first voice before stop");
                    reuseMixer.stop(v1);
                    const auto v2 = reuseMixer.play(reuseClip, reuseParams);
                    check(v2 != pp::audio::kInvalidVoice &&
                              !reuseMixer.isVoiceFading(v2) &&
                              !reuseMixer.isVoicePaused(v2),
                          "reused voice slot resets fade and pause state cleanly");

                    // Zero masterGain outputs silence while still advancing cursors, fades, and one-shot retirement.
                    pp::audio::SoftwareAudioMixer zeroGainMixer(44100);
                    zeroGainMixer.setMasterGain(0.0f);
                    pp::audio::AudioClip shortClip;
                    shortClip.stem = "zero_gain_short";
                    shortClip.sampleRate = 44100;
                    shortClip.pcm.assign(100, 16000);
                    pp::audio::SpatialSoundParams oneShotParams;
                    oneShotParams.positional = false;
                    oneShotParams.loop = false;
                    const auto oneShot = zeroGainMixer.play(shortClip, oneShotParams);
                    pp::audio::SpatialSoundParams fadeParams;
                    fadeParams.positional = false;
                    fadeParams.loop = true;
                    fadeParams.baseGain = 1.0f;
                    const auto fading = zeroGainMixer.play(reuseClip, fadeParams);
                    check(zeroGainMixer.fadeVoiceGain(fading, 0.25f, 100.0 / 44100.0, false),
                          "fade armed under zero masterGain");
                    const auto fadingStop = zeroGainMixer.play(reuseClip, fadeParams);
                    check(zeroGainMixer.fadeVoiceGain(fadingStop, 0.0f, 100.0 / 44100.0, true),
                          "stop-fade armed under zero masterGain");
                    std::vector<float> zeroOut;
                    zeroGainMixer.mixFloat(200, zeroOut);
                    bool allSilent = true;
                    for (float s : zeroOut) {
                        if (s != 0.0f) {
                            allSilent = false;
                            break;
                        }
                    }
                    check(allSilent &&
                              zeroGainMixer.outputMeter().rmsLeft == 0.0f &&
                              zeroGainMixer.outputMeter().rmsRight == 0.0f,
                          "zero masterGain outputs silence and zero RMS");
                    check(!zeroGainMixer.isPlaying(oneShot),
                          "zero masterGain still retires finished one-shot voices");
                    check(!zeroGainMixer.isPlaying(fadingStop),
                          "zero masterGain still retires stop-at-end faded voices");
                    check(zeroGainMixer.isPlaying(fading) &&
                              !zeroGainMixer.isVoiceFading(fading) &&
                              std::fabs(zeroGainMixer.voiceGain(fading) - 0.25f) < 1e-4f,
                          "zero masterGain advances non-stopping fade to targetGain");

                    // updateVoiceParams cancels active fades so explicit baseGain sticks.
                    pp::audio::SoftwareAudioMixer updFadeMixer(44100);
                    pp::audio::SpatialSoundParams updParams;
                    updParams.positional = false;
                    updParams.loop = true;
                    updParams.baseGain = 1.0f;
                    const auto updVoice = updFadeMixer.play(reuseClip, updParams);
                    check(updFadeMixer.fadeVoiceGain(updVoice, 0.0f, 100.0 / 44100.0, true),
                          "stop-fade armed before updateVoiceParams");
                    updParams.baseGain = 0.6f;
                    check(updFadeMixer.updateVoiceParams(updVoice, updParams) &&
                              !updFadeMixer.isVoiceFading(updVoice),
                          "updateVoiceParams cancels active fade");
                    std::vector<float> updOut;
                    updFadeMixer.mixFloat(200, updOut);
                    check(updFadeMixer.isPlaying(updVoice) &&
                              std::fabs(updFadeMixer.voiceGain(updVoice) - 0.6f) < 1e-5f,
                          "voice stays alive at updated baseGain after updateVoiceParams");

                    // wrapHudText preserves explicit LF and CRLF newlines.
                    pp::hud::BitmapFontMetrics wrapFont{};
                    wrapFont.glyphWidth = 8.0f;
                    wrapFont.glyphHeight = 12.0f;
                    wrapFont.advanceX = 8.0f;
                    wrapFont.lineSpacing = 14.0f;
                    const auto mlWrapped =
                        pp::hud::wrapHudText("Line one\n\nLine two\r\nLine three", wrapFont, 400.0f, 1.0f);
                    check(mlWrapped.size() == 4 &&
                              mlWrapped[0] == "Line one" &&
                              mlWrapped[1].empty() &&
                              mlWrapped[2] == "Line two" &&
                              mlWrapped[3] == "Line three",
                          "wrapHudText preserves explicit LF/CRLF and blank lines");

                    // BitmapFontAtlas::wrapLines preserves whitespace-only lines as blank lines.
                    pp::hud::BitmapFontAtlas wsAtlas("ws", wrapFont);
                    const auto wsWrapped =
                        wsAtlas.wrapLines("Alpha\n   \nBeta", 400.0f, 1.0f, true);
                    check(wsWrapped.size() == 3 &&
                              wsWrapped[0] == "Alpha" &&
                              wsWrapped[1].empty() &&
                              wsWrapped[2] == "Beta",
                          "BitmapFontAtlas::wrapLines preserves whitespace-only line as blank");

                    // buildGameInfoPanel stops emitting body lines once maxBodyY is reached.
                    pp::hud::HudDialogContent tallContent{};
                    tallContent.font = wrapFont;
                    tallContent.showStats = false;
                    for (int i = 0; i < 40; ++i) {
                        tallContent.bodyLines.push_back("Paragraph " + std::to_string(i));
                    }
                    const auto tallPanel = pp::hud::buildGameInfoPanel(
                        640.0f, 480.0f, pp::hud::ScreenLayoutSlot::MissionDialog, tallContent);
                    int bodyCount = 0;
                    for (const auto& t : tallPanel.texts) {
                        if (t.id.rfind("panel_body_", 0) == 0) {
                            ++bodyCount;
                        }
                    }
                    check(bodyCount > 0 && bodyCount < 40,
                          "buildGameInfoPanel truncates body lines at panel bottom");

                    // CallBoxState::buildLayout clamps callbox_phase y inside short anchor rects.
                    pp::hud::CallBoxState shortCb;
                    shortCb.setTargets(pp::hud::makeDefaultCallBoxTargets());
                    shortCb.equip();
                    pp::hud::HudConfig cbCfg{};
                    cbCfg.clHud = true;
                    cbCfg.font = wrapFont;
                    pp::hud::HudScreenAnchors shortAnchors{};
                    shortAnchors.hudCallbox = {10.0f, 20.0f, 180.0f, 10.0f};
                    const auto shortCbLayout = shortCb.buildLayout(cbCfg, shortAnchors);
                    bool foundPhaseY = false;
                    for (const auto& t : shortCbLayout.texts) {
                        if (t.id == "callbox_phase") {
                            foundPhaseY = (t.y >= 26.0f);
                        }
                    }
                    check(foundPhaseY,
                          "CallBoxState::buildLayout clamps callbox_phase y to >= r.y + padY");
                }
            }
        }
    }

    // AudioBusController::updateDuck ramps smoothly instead of snapping when
    // duckLevel is raised to 1.0f while currentDuckGain is < 1.0f.
    {
        AudioBusController bus;
        bus.setDuckLevel(0.2f);
        bus.setDuckRampTimes(0.1f, 0.4f);
        bus.setDuckActive(true);
        bus.updateDuck(0.1);
        check(near(bus.currentDuckGain(), 0.2f, 1e-4f),
              "AudioBusController::updateDuck reaches duckLevel after attack time");
        bus.setDuckLevel(1.0f);
        bus.updateDuck(0.1);
        check(bus.currentDuckGain() > 0.2f && bus.currentDuckGain() < 1.0f,
              "AudioBusController::updateDuck ramps smoothly when duckLevel raised to 1.0");
        bus.updateDuck(0.4);
        check(near(bus.currentDuckGain(), 1.0f, 1e-4f),
              "AudioBusController::updateDuck completes ramp to 1.0");
    }

    // HudRuntime::reset restores default callbox targets (matching constructor).
    {
        pp::hud::HudRuntime rt;
        const std::size_t initialTargets = rt.callBox().targets().size();
        rt.reset();
        std::string cbMsg;
        check(initialTargets > 0 && rt.callBox().targets().size() == initialTargets &&
                  rt.executeConsoleCommand("callbox on", &cbMsg) &&
                  rt.executeConsoleCommand("callbox use", &cbMsg) &&
                  rt.callBox().isCalling(),
              "HudRuntime::reset restores default callbox targets and keeps callbox usable");
    }
}

void testLiveAudioHudIntegration() {
    auto makeToneClip = [](const char* stem,
                           float hz,
                           pp::audio::AudioCueCategory cat,
                           std::uint32_t frames = 2205u) {
        pp::audio::AudioClip clip{};
        clip.stem = stem;
        clip.sampleRate = 22050u;
        clip.category = cat;
        clip.decodedFrames = frames;
        clip.pcm.resize(frames);
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float t = static_cast<float>(i) / 22050.0f;
            const float s = std::sin(2.0f * 3.14159265f * hz * t) * 0.5f;
            clip.pcm[i] = static_cast<std::int16_t>(s * 32767.0f);
        }
        return clip;
    };

    pp::audio::SoftwareAudioMixer mixer(44100u);
    pp::audio::LiveAudioHudConfig cfg{};
    cfg.useWasapiIfAvailable = false;
    cfg.sampleRate = 44100u;
    cfg.viewportWidth = 1024.0f;
    cfg.viewportHeight = 768.0f;
    cfg.emitOverlayDrawList = true;

    pp::audio::LiveAudioHudIntegration bridge(mixer, cfg);
    auto& bank = bridge.session().sound().bank();
    auto& cues = bridge.session().sound().cues();
    bank.addClip(makeToneClip("ws-rifle-fire", 440.0f, pp::audio::AudioCueCategory::WeaponFire));
    bank.addClip(makeToneClip("ws-rifle-load", 330.0f, pp::audio::AudioCueCategory::WeaponReload));
    bank.addClip(makeToneClip("footstep01", 180.0f, pp::audio::AudioCueCategory::FootstepDirt));
    bank.addClip(makeToneClip("raptor_roar", 240.0f, pp::audio::AudioCueCategory::DinoVocal));
    bank.addClip(makeToneClip("player-pain01", 520.0f, pp::audio::AudioCueCategory::Unknown));
    cues.bind(std::string(pp::audio::kWeaponCueRifleFire), "ws-rifle-fire");
    cues.bind(std::string(pp::audio::kWeaponCueRifleLoad), "ws-rifle-load");
    cues.bind(std::string(pp::audio::kPlayerCueFootDirt), "footstep01");
    cues.bind("raptor_roar", "raptor_roar");
    cues.bind("ws-rifle-fire", "ws-rifle-fire");
    cues.bind(std::string(pp::audio::kPlayerCuePain), "player-pain01");

    // Populate representative FieldRuntime actors.
    std::vector<pp::FieldActorSyncState> actors(3);
    actors[0].actorId = 100u;
    actors[0].actorName = "Raptor_A";
    actors[0].position = {15.0f, 0.0f, 50.0f};
    actors[0].defeated = false;
    actors[0].asleep = false;
    actors[1].actorId = 101u;
    actors[1].actorName = "Trike_B";
    actors[1].position = {2.0f, 0.0f, 30.0f};
    actors[1].asleep = true;
    actors[2].actorId = 102u;
    actors[2].actorName = "Rex_C";
    actors[2].position = {-5.0f, 0.0f, 40.0f};
    actors[2].defeated = true;

    // Frame 1: baseline standing frame facing North (+Z).
    pp::FieldTickResult tick1{};
    tick1.walk.cameraPose.eye = {10.0f, 2.0f, 20.0f};
    tick1.walk.footPosition = {10.0f, 0.0f, 20.0f};
    tick1.walk.flyPose.yaw = 0.0f;
    tick1.walk.flyPose.pitch = 0.0f;
    tick1.ammoInMagazine = 8u;
    tick1.magazineCapacity = 8u;
    tick1.reserveAmmo = 24u;
    tick1.sim.playerHealth = 2000.0f;
    tick1.mission.elapsedSeconds = 12.5;

    pp::audio::LiveAudioHudFrameInputs in1{};
    in1.dtSec = 1.0 / 60.0;
    in1.weaponName = "rifle";
    in1.windDirDeg = 45.0f;
    in1.windSpeedMps = 4.0f;

    const auto r1 = bridge.updateFromFieldTick(tick1, actors, in1);
    check(near(r1.listener.position.x, 10.0f) && near(r1.listener.position.z, 20.0f),
          "live bridge updates 3D listener position from ZoneWalkFrame");
    check(near(r1.listener.forward.z, 1.0f) && near(r1.listener.right.x, 1.0f),
          "live bridge computes North/East listener basis at yaw=0");
    check(r1.snapshot.blips.size() == 3u, "live bridge forwards all FieldActorSyncState radar blips");
    check(r1.overlay.reticleVisible, "live bridge emits reticle overlay quad");
    check(r1.overlay.radarVisible, "live bridge emits radar/TSU overlay quads");
    check(r1.overlay.ammoQuadCount > 0u, "live bridge emits ammo counter overlay quads");
    check(!r1.overlay.quads.empty(), "live bridge emits non-empty NDC overlay draw list");
    bool layersSorted = true;
    for (std::size_t i = 1; i < r1.overlay.quads.size(); ++i) {
        if (r1.overlay.quads[i].layer < r1.overlay.quads[i - 1].layer) {
            layersSorted = false;
            break;
        }
    }
    check(layersSorted, "live bridge overlay draw list is sorted by layer");

    // Frame 2: weapon fire + spatial dino vocal + player footstep cues.
    pp::FieldTickResult tick2 = tick1;
    tick2.ammoInMagazine = 7u;
    tick2.sim.weapon.fired = true;
    tick2.sim.aiming = true;
    tick2.sim.shotHitAnimal = true;
    {
        pp::FieldAudioCueEvent fireCue{};
        fireCue.soundGroup = "WeaponSounds";
        fireCue.soundName = "ws-rifle-fire";
        fireCue.position = tick2.walk.cameraPose.eye;
        tick2.sim.audioCues.push_back(fireCue);

        pp::FieldAudioCueEvent dinoCue{};
        dinoCue.soundGroup = "DinoSounds";
        dinoCue.soundName = "raptor_roar";
        dinoCue.position = {15.0f, 1.0f, 50.0f};
        tick2.sim.audioCues.push_back(dinoCue);

        pp::FieldAudioCueEvent stepCue{};
        stepCue.soundGroup = "PlayerSounds";
        stepCue.soundSlot = 0u;
        stepCue.soundName = "footstep01";
        tick2.sim.audioCues.push_back(stepCue);
    }

    const auto r2 = bridge.updateFromFieldTick(tick2, actors, in1);
    check(r2.fieldSoundEvents.size() == 3u,
          "live bridge dispatches weapon, dino vocal, and player footstep cues");
    check(mixer.activeVoiceCount() >= 3u,
          "live bridge activates voices on backend mixer for dispatched cues");
    std::vector<float> pcm;
    mixer.mixFloat(512u, pcm);
    float peak = 0.0f;
    for (float s : pcm) {
        const float a = std::fabs(s);
        if (a > peak) peak = a;
    }
    check(peak > 1e-4f, "live bridge produces non-zero mixed stereo audio output");

    // Frame 3: optics (scope) + callbox + night vision + hurt flash.
    pp::FieldTickResult tick3 = tick2;
    tick3.sim.audioCues.clear();
    tick3.sim.playerDamageTaken = 200.0f;
    tick3.sim.playerHealth = 1800.0f;
    tick3.sim.hurtFlash.active = true;
    tick3.sim.hurtFlash.alpha = 0.8f;
    tick3.sim.nightVisionActive = true;

    pp::audio::LiveAudioHudFrameInputs in3 = in1;
    in3.scopeActive = true;
    in3.nightVisionActive = true;
    in3.callboxActive = true;
    in3.callboxText = "Raptor Call";

    const auto r3 = bridge.updateFromFieldTick(tick3, actors, in3);
    check(r3.nightVisionActive && r3.overlay.nightVisionActive,
          "live bridge activates night-vision overlay indicator");
    check(r3.hurtFlashActive && r3.overlay.hurtFlashActive,
          "live bridge activates hurt/blood flash overlay on player damage");
    check(r3.overlay.callBoxActive, "live bridge emits callbox overlay quads");
    check(bridge.stats().framesProcessed == 3u &&
              bridge.stats().listenerUpdates == 3u &&
              bridge.stats().fieldAudioCuesDispatched == 3u &&
              bridge.stats().hurtFlashFrames == 1u &&
              bridge.stats().nightVisionFrames == 1u,
          "live bridge tracks accurate per-frame stats");

    // Frame 4: ambient weather loop + deterministic thunder trigger.
    bank.addClip(makeToneClip("rain", 120.0f, pp::audio::AudioCueCategory::AmbientLoop));
    bank.addClip(makeToneClip("thunder01", 80.0f, pp::audio::AudioCueCategory::WeatherThunder));
    pp::audio::WeatherAudioConfig wcfg{};
    pp::audio::WeatherElementAudio rainElem{};
    rainElem.name = "WeatherElementRain";
    rainElem.loopSoundStem = "rain";
    rainElem.loopMinVolumeMb = -2000;
    rainElem.minElements = 0;
    rainElem.maxElements = 100;
    rainElem.hasThunder = true;
    rainElem.isWet = true;
    wcfg.elements.push_back(rainElem);
    pp::audio::WeatherThunderEntry th{};
    th.key = "Thunder00";
    th.minPrecip = 0.0f;
    th.maxPrecip = 1.0f;
    th.soundRef = "Weather:thunder01";
    th.soundStem = "thunder01";
    wcfg.thunder.push_back(th);
    bridge.session().sound().weather().setConfig(wcfg);

    pp::audio::LiveAudioHudFrameInputs in4 = in1;
    in4.weatherElement = "WeatherElementRain";
    in4.weatherIntensity = 0.8f;
    in4.thunderTrigger = true;
    const auto r4 = bridge.updateFromFieldTick(tick1, actors, in4);
    check(r4.weatherLoopActive && bridge.stats().weatherLoopActive,
          "live bridge starts weather loop from LiveAudioHudFrameInputs");
    check(r4.thunderPlayed && bridge.stats().thunderEventsDispatched == 1u,
          "live bridge dispatches weather thunder one-shot on trigger");

    // Frame 5: clearing weatherElement stops the weather loop cleanly.
    pp::audio::LiveAudioHudFrameInputs in5 = in1;
    in5.weatherElement.clear();
    in5.thunderTrigger = false;
    const auto r5 = bridge.updateFromFieldTick(tick1, actors, in5);
    check(!r5.weatherLoopActive && !bridge.stats().weatherLoopActive,
          "live bridge stops weather loop when weatherElement is cleared");

    // Dynamic viewport resize updates both config and emitted overlay dimensions.
    bridge.setViewportSize(1280.0f, 720.0f);
    bridge.setViewportSize(0.0f, -10.0f); // ignored
    const auto rResize = bridge.updateFromFieldTick(tick1, actors, in5);
    check(near(bridge.config().viewportWidth, 1280.0f) &&
              near(bridge.config().viewportHeight, 720.0f) &&
              near(rResize.overlay.viewportWidth, 1280.0f) &&
              near(rResize.overlay.viewportHeight, 720.0f),
          "live bridge setViewportSize updates overlay NDC dimensions and ignores invalid input");

    // Reset clears stats and session state cleanly.
    bridge.reset();
    check(bridge.stats().framesProcessed == 0u &&
              bridge.stats().fieldAudioCuesDispatched == 0u,
          "live bridge reset clears runtime stats");

    // Owning bridge requesting WASAPI gracefully falls back to SoftwareAudioMixer
    // when WASAPI is disabled/unavailable at runtime.
    pp::audio::LiveAudioHudConfig fbCfg{};
    fbCfg.useWasapiIfAvailable = true;
    fbCfg.viewportWidth = 800.0f;
    fbCfg.viewportHeight = 600.0f;
    pp::audio::LiveAudioHudIntegration fbBridge(fbCfg);
    const bool wasapiOk = fbBridge.initializeOutput();
    if (!wasapiOk) {
        check(fbBridge.isSoftwareFallbackActive() &&
                  fbBridge.stats().usingSoftwareFallback &&
                  !fbBridge.isWasapiActive(),
              "live bridge activates software fallback when WASAPI initializeOutput fails");
        fbBridge.session().sound().bank().addClip(
            makeToneClip("ws-rifle-fire", 440.0f, pp::audio::AudioCueCategory::WeaponFire));
        fbBridge.session().sound().cues().bind("ws-rifle-fire", "ws-rifle-fire");
        const auto rFb = fbBridge.updateFromFieldTick(tick2, actors, in1);
        check(!rFb.fieldSoundEvents.empty() &&
                  fbBridge.backend().activeVoiceCount() >= 1u &&
                  fbBridge.session().sound().backend().activeVoiceCount() ==
                      fbBridge.backend().activeVoiceCount(),
              "live bridge software fallback routes both field cues and session backend to active mixer");
        fbBridge.reset();
        check(fbBridge.isSoftwareFallbackActive() &&
                  fbBridge.stats().framesProcessed == 0u &&
                  fbBridge.session().sound().backend().activeVoiceCount() == 0u,
              "live bridge reset preserves software fallback state while clearing voices and frame stats");
    }

    // Non-lethal damage edge:
    //  1. Must not duplicate player_pain via HudAudioDispatcher::diff on the same tick.
    //  2. When post-damage playerHealth < playerDamageTaken (e.g. 15 -> 5 from 10 dmg),
    //     must stay alive and play pain + hurt flash instead of falsely triggering death.
    {
        pp::audio::SoftwareAudioMixer hurtMixer(44100u);
        pp::audio::LiveAudioHudConfig hurtCfg{};
        hurtCfg.useWasapiIfAvailable = false;
        hurtCfg.enableAmbientLoop = false;
        hurtCfg.enableWeatherAudio = false;
        pp::audio::LiveAudioHudIntegration hurtBridge(hurtMixer, hurtCfg);
        hurtBridge.session().sound().bank().addClip(
            makeToneClip("player-pain01", 260.0f, pp::audio::AudioCueCategory::Unknown));
        hurtBridge.session().sound().bank().addClip(
            makeToneClip("player-death", 110.0f, pp::audio::AudioCueCategory::Unknown));
        hurtBridge.session().sound().cues().bind(pp::audio::kPlayerCuePain, "player-pain01");
        hurtBridge.session().sound().cues().bind(pp::audio::kPlayerCueDeath, "player-death");

        pp::FieldTickResult tBase{};
        tBase.walk.cameraPose.eye = {0.0f, 1.8f, 0.0f};
        tBase.walk.footPosition = {0.0f, 0.0f, 0.0f};
        tBase.sim.playerHealth = 100.0f;
        pp::audio::LiveAudioHudFrameInputs hIn{};
        hIn.dtSec = 1.0 / 60.0;
        (void)hurtBridge.updateFromFieldTick(tBase, {}, hIn);
        hurtMixer.stopAll();

        pp::FieldTickResult tHit1 = tBase;
        tHit1.sim.playerHealth = 90.0f;
        tHit1.sim.playerDamageTaken = 10.0f;
        const auto rHit1 = hurtBridge.updateFromFieldTick(tHit1, {}, hIn);
        check(rHit1.sessionStep.playerAlive &&
                  rHit1.hurtFlashActive &&
                  hurtMixer.activeStemCount("player-pain01") == 1u &&
                  hurtMixer.activeStemCount("player-death") == 0u &&
                  rHit1.sessionStep.soundEvents.empty(),
              "non-lethal damage plays exactly one pain cue without HudAudioDispatcher duplication");

        hurtMixer.stopAll();
        pp::FieldTickResult tLow = tBase;
        tLow.sim.playerHealth = 15.0f;
        (void)hurtBridge.updateFromFieldTick(tLow, {}, hIn);
        hurtMixer.stopAll();

        pp::FieldTickResult tHit2 = tBase;
        tHit2.sim.playerHealth = 5.0f;
        tHit2.sim.playerDamageTaken = 10.0f;
        const auto rHit2 = hurtBridge.updateFromFieldTick(tHit2, {}, hIn);
        check(rHit2.sessionStep.playerAlive &&
                  !hurtBridge.session().isPlayerDead() &&
                  rHit2.hurtFlashActive &&
                  hurtMixer.activeStemCount("player-pain01") == 1u &&
                  hurtMixer.activeStemCount("player-death") == 0u,
              "non-lethal hit with post-damage health < damage stays alive with pain and hurt flash");
    }

    // Default ambient wildlife bed: starts when enableAmbientLoop=true and no emitters
    // are registered, honors Ambient bus gain and mute, and yields when emitters exist.
    {
        pp::audio::SoftwareAudioMixer ambMixer(44100u);
        pp::audio::LiveAudioHudConfig ambCfg{};
        ambCfg.useWasapiIfAvailable = false;
        ambCfg.enableAmbientLoop = true;
        ambCfg.enableWeatherAudio = false;
        pp::audio::LiveAudioHudIntegration ambBridge(ambMixer, ambCfg);
        ambBridge.session().sound().bank().addClip(
            makeToneClip("wildlifeloop", 180.0f, pp::audio::AudioCueCategory::AmbientLoop));
        ambBridge.session().sound().cues().bind(pp::audio::kAmbientCueWildlifeLoop, "wildlifeloop");

        pp::FieldTickResult tAmb{};
        tAmb.walk.cameraPose.eye = {0.0f, 1.8f, 0.0f};
        tAmb.walk.footPosition = {0.0f, 0.0f, 0.0f};
        tAmb.sim.playerHealth = 100.0f;
        pp::audio::LiveAudioHudFrameInputs ambIn{};
        ambIn.dtSec = 1.0 / 60.0;

        const auto rAmb1 = ambBridge.updateFromFieldTick(tAmb, {}, ambIn);
        check(rAmb1.ambientLoopActive &&
                  ambBridge.stats().ambientLoopActive &&
                  ambMixer.activeStemCount("wildlifeloop") == 1u,
              "live bridge starts default wildlifeloop ambient bed when no emitters exist");

        // Scale Ambient bus down and verify voice gain updates without duplicating voice.
        ambBridge.session().sound().buses().setBusGain(pp::audio::AudioBus::Ambient, 0.5f);
        const auto rAmb2 = ambBridge.updateFromFieldTick(tAmb, {}, ambIn);
        check(rAmb2.ambientLoopActive &&
                  ambMixer.activeStemCount("wildlifeloop") == 1u,
              "live bridge keeps single ambient bed voice when updating Ambient bus gain");

        // Mute sound -> ambient bed stops immediately.
        ambBridge.session().sound().setSoundEnabled(false);
        const auto rAmb3 = ambBridge.updateFromFieldTick(tAmb, {}, ambIn);
        check(!rAmb3.ambientLoopActive &&
                  !ambBridge.stats().ambientLoopActive &&
                  ambMixer.activeStemCount("wildlifeloop") == 0u,
              "live bridge stops default ambient bed when SoundRuntime sound is muted");

        // Unmute -> restarts; adding a zone emitter yields the fallback ambient bed.
        ambBridge.session().sound().setSoundEnabled(true);
        const auto rAmb4 = ambBridge.updateFromFieldTick(tAmb, {}, ambIn);
        check(rAmb4.ambientLoopActive &&
                  ambMixer.activeStemCount("wildlifeloop") == 1u,
              "live bridge restarts default ambient bed when unmuted");

        pp::audio::AmbientEmitter zoneEmitter{};
        zoneEmitter.id = "zone_water";
        zoneEmitter.cueOrStem = pp::audio::kAmbientCueWaterLoop;
        zoneEmitter.params.positional = true;
        zoneEmitter.params.loop = true;
        zoneEmitter.params.maxDistance = 100.0f;
        ambBridge.session().sound().addEmitter(zoneEmitter);
        const auto rAmb5 = ambBridge.updateFromFieldTick(tAmb, {}, ambIn);
        check(!rAmb5.ambientLoopActive &&
                  ambMixer.activeStemCount("wildlifeloop") == 0u,
              "live bridge stops fallback ambient bed once zone emitters are registered");
    }

    // Degenerate viewport fallback in buildHudOverlayDrawList.
    const auto safeList = pp::hud::buildHudOverlayDrawList(
        r1.sessionStep, 0.0f, -50.0f, true);
    check(safeList.viewportWidth > 0.0f && safeList.viewportHeight > 0.0f &&
              safeList.nightVisionActive,
          "buildHudOverlayDrawList falls back to positive viewport for degenerate input");
}

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
void testHudD3D11OverlayWarp() {
    pp::d3d11::ComRef<ID3D11Device> device;
    pp::d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_9_1;
    const HRESULT devHr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_WARP,
        nullptr,
        0u,
        nullptr,
        0u,
        D3D11_SDK_VERSION,
        device.put(),
        &featureLevel,
        context.put());
    check(SUCCEEDED(devHr) && device && context,
          "WARP D3D11 device creation succeeded for HUD overlay test");
    if (FAILED(devHr) || !device || !context) {
        return;
    }

    pp::d3d11::D3D11Renderer renderer;
    check(SUCCEEDED(renderer.initialize(device.get(), context.get())),
          "D3D11Renderer initialized on WARP device");

    pp::hud::HudD3D11Overlay overlay;
    check(SUCCEEDED(overlay.initialize(device.get())),
          "HudD3D11Overlay initialized with 1x1 white fallback SRV");
    check(overlay.isInitialized() && overlay.loadedTextureCount() == 0u,
          "HudD3D11Overlay starts with empty STX texture cache");

    // Upload a synthetic RGBA8 TextureUploadPlan for the reticle sprite.
    pp::TextureUploadPlan plan{};
    plan.width = 4u;
    plan.height = 4u;
    plan.sourceFormat = pp::StexFormat::Rgb888;
    plan.alphaSemantics = pp::StexAlphaSemantics::Opaque;
    plan.mipPolicy = pp::TextureMipPolicy::BaseOnly;
    pp::TextureUploadLevel lvl{};
    lvl.level = 0u;
    lvl.width = 4u;
    lvl.height = 4u;
    lvl.rowPitch = 4u * 4u;
    lvl.slicePitch = 4u * 4u * 4u;
    lvl.rgba.resize(lvl.slicePitch, 0u);
    for (std::size_t i = 0; i < 4u * 4u; ++i) {
        lvl.rgba[i * 4u + 0u] = 64u;
        lvl.rgba[i * 4u + 1u] = 255u;
        lvl.rgba[i * 4u + 2u] = 96u;
        lvl.rgba[i * 4u + 3u] = 255u;
    }
    plan.levels.push_back(std::move(lvl));
    check(SUCCEEDED(overlay.registerTexturePlan("0001-hud_reticle.stx", plan)),
          "HudD3D11Overlay registers normalized TextureUploadPlan SRV");
    check(overlay.loadedTextureCount() == 1u &&
              overlay.hasTexture("hud_reticle") &&
              overlay.hasTexture("0001-hud_reticle.stx"),
          "HudD3D11Overlay texture cache normalizes STX stems");

    // Build a live overlay draw list from FieldTickResult.
    pp::audio::LiveAudioHudConfig cfg{};
    cfg.useWasapiIfAvailable = false;
    cfg.viewportWidth = 128.0f;
    cfg.viewportHeight = 128.0f;
    pp::audio::LiveAudioHudIntegration bridge(cfg);
    pp::FieldTickResult tick{};
    tick.walk.cameraPose.eye = {0.0f, 1.8f, 0.0f};
    tick.walk.footPosition = {0.0f, 0.0f, 0.0f};
    tick.ammoInMagazine = 5u;
    tick.magazineCapacity = 6u;
    tick.reserveAmmo = 18u;
    tick.sim.playerHealth = 1800.0f;
    tick.sim.hurtFlash.active = true;
    tick.sim.hurtFlash.alpha = 0.65f;
    tick.sim.nightVisionActive = true;

    pp::audio::LiveAudioHudFrameInputs in{};
    in.callboxActive = true;
    in.callboxText = "Raptor";
    in.nightVisionActive = true;
    const auto frame = bridge.updateFromFieldTick(tick, {}, in);
    check(!frame.overlay.quads.empty(),
          "WARP HUD overlay test generated non-empty draw list");

    // Append a quad matching our cached STX stem to guarantee textured batch routing.
    pp::hud::HudOverlayDrawList drawList = frame.overlay;
    pp::hud::HudOverlayQuad texQuad{};
    texQuad.x = 48.0f;
    texQuad.y = 48.0f;
    texQuad.width = 32.0f;
    texQuad.height = 32.0f;
    texQuad.ndcMinX = -0.25f;
    texQuad.ndcMinY = -0.25f;
    texQuad.ndcMaxX = 0.25f;
    texQuad.ndcMaxY = 0.25f;
    texQuad.layer = 50;
    texQuad.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
    texQuad.category = pp::hud::HudOverlayCategory::Reticle;
    texQuad.stem = "hud_reticle";
    texQuad.color = {1.0f, 1.0f, 1.0f, 1.0f};
    drawList.quads.push_back(texQuad);

    D3D11_TEXTURE2D_DESC rtDesc{};
    rtDesc.Width = 128u;
    rtDesc.Height = 128u;
    rtDesc.MipLevels = 1u;
    rtDesc.ArraySize = 1u;
    rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rtDesc.SampleDesc.Count = 1u;
    rtDesc.Usage = D3D11_USAGE_DEFAULT;
    rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

    pp::d3d11::ComRef<ID3D11Texture2D> rtTex;
    pp::d3d11::ComRef<ID3D11RenderTargetView> rtv;
    check(SUCCEEDED(device->CreateTexture2D(&rtDesc, nullptr, rtTex.put())) &&
              SUCCEEDED(device->CreateRenderTargetView(rtTex.get(), nullptr, rtv.put())),
          "offscreen 128x128 RGBA8 RTV created");

    const float clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    context->ClearRenderTargetView(rtv.get(), clearColor);

    // Create and clear a D32_FLOAT depth buffer to 0.5f to confirm the overlay
    // pass does not disturb scene depth values.
    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = 128u;
    depthDesc.Height = 128u;
    depthDesc.MipLevels = 1u;
    depthDesc.ArraySize = 1u;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1u;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    pp::d3d11::ComRef<ID3D11Texture2D> depthTex;
    pp::d3d11::ComRef<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(device->CreateTexture2D(&depthDesc, nullptr, depthTex.put())) &&
              SUCCEEDED(device->CreateDepthStencilView(depthTex.get(), nullptr, dsv.put())),
          "offscreen 128x128 D32_FLOAT DSV created for depth-preservation check");
    if (dsv) {
        context->ClearDepthStencilView(dsv.get(), D3D11_CLEAR_DEPTH, 0.5f, 0u);
    }

    pp::d3d11::OffscreenPassTarget target{};
    target.colorTarget = rtv.get();
    target.depthTarget = dsv.get();
    target.viewport = {0.0f, 0.0f, 128.0f, 128.0f, 0.0f, 1.0f};

    const HRESULT drawHr = overlay.draw(renderer, target, drawList);
    check(SUCCEEDED(drawHr), "HudD3D11Overlay::draw succeeded on WARP device");
    check(overlay.lastSubmittedQuadCount() + overlay.lastSkippedQuadCount() == drawList.quads.size() &&
              overlay.lastSubmittedQuadCount() >= 1u,
          "HudD3D11Overlay submitted textured and wash quads while skipping uncached widgets");
    check(overlay.lastTexturedQuadCount() >= 1u,
          "HudD3D11Overlay routed cached STX stem through textured SRV");
    check(overlay.lastDrawCallCount() >= 2u,
          "HudD3D11Overlay flushed separate batches for SRV/blend transitions");

    // Verify scene depth buffer remains untouched at 0.5f after HUD overlay pass.
    if (depthTex) {
        D3D11_TEXTURE2D_DESC depthStageDesc = depthDesc;
        depthStageDesc.Usage = D3D11_USAGE_STAGING;
        depthStageDesc.BindFlags = 0u;
        depthStageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        pp::d3d11::ComRef<ID3D11Texture2D> depthStageTex;
        if (SUCCEEDED(device->CreateTexture2D(&depthStageDesc, nullptr, depthStageTex.put()))) {
            context->CopyResource(depthStageTex.get(), depthTex.get());
            D3D11_MAPPED_SUBRESOURCE dm{};
            if (SUCCEEDED(context->Map(depthStageTex.get(), 0u, D3D11_MAP_READ, 0u, &dm))) {
                std::size_t alteredDepth = 0u;
                const auto* base = static_cast<const std::uint8_t*>(dm.pData);
                for (std::uint32_t y = 0; y < 128u; ++y) {
                    const auto* row = reinterpret_cast<const float*>(base + y * dm.RowPitch);
                    for (std::uint32_t x = 0; x < 128u; ++x) {
                        if (std::fabs(row[x] - 0.5f) > 1e-6f) {
                            ++alteredDepth;
                        }
                    }
                }
                context->Unmap(depthStageTex.get(), 0u);
                check(alteredDepth == 0u,
                      "HudD3D11Overlay leaves D32_FLOAT scene depth buffer untouched");
            }
        }
    }

    // Read back center pixel to verify non-zero rendered output.
    D3D11_TEXTURE2D_DESC stageDesc = rtDesc;
    stageDesc.Usage = D3D11_USAGE_STAGING;
    stageDesc.BindFlags = 0u;
    stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    pp::d3d11::ComRef<ID3D11Texture2D> stageTex;
    check(SUCCEEDED(device->CreateTexture2D(&stageDesc, nullptr, stageTex.put())),
          "staging texture created for HUD readback");
    if (stageTex) {
        context->CopyResource(stageTex.get(), rtTex.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
            std::size_t litPixels = 0u;
            const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
            for (std::uint32_t y = 0; y < 128u; ++y) {
                const auto* row = base + y * mapped.RowPitch;
                for (std::uint32_t x = 0; x < 128u; ++x) {
                    if (row[x * 4u + 0u] > 0u || row[x * 4u + 1u] > 0u || row[x * 4u + 2u] > 0u) {
                        ++litPixels;
                    }
                }
            }
            context->Unmap(stageTex.get(), 0u);
            check(litPixels > 100u,
                  "WARP D3D11 HUD overlay rendered non-zero pixels to offscreen target");
        }
    }

    // Verify swapchain/backbuffer RTV convenience overload and ProductionD3D11Submitter path.
    check(overlay.draw(renderer, nullptr, 128.0f, 128.0f, drawList) == E_INVALIDARG,
          "HudD3D11Overlay::draw rejects null RTV");
    check(overlay.draw(renderer, rtv.get(), 0.0f, 128.0f, drawList) == E_INVALIDARG,
          "HudD3D11Overlay::draw rejects non-positive viewport width");

    const float clearBlack[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    std::size_t expectedDrawn = 0u;
    for (const auto& q : drawList.quads) {
        if (overlay.hasTexture(q.stem) ||
            q.category == pp::hud::HudOverlayCategory::HurtFlash ||
            q.category == pp::hud::HudOverlayCategory::NightVision) {
            ++expectedDrawn;
        }
    }
    context->ClearRenderTargetView(rtv.get(), clearBlack);
    check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, drawList)) &&
              overlay.lastSubmittedQuadCount() == expectedDrawn &&
              overlay.lastSkippedQuadCount() == (drawList.quads.size() - expectedDrawn),
          "HudD3D11Overlay skips untextured HUD widgets and draws only textured/wash quads");

    pp::d3d11::ProductionD3D11Submitter prodSubmitter;
    check(SUCCEEDED(prodSubmitter.initialize(device.get(), context.get())),
          "ProductionD3D11Submitter initialized on WARP device");
    if (prodSubmitter.isInitialized()) {
        pp::d3d11::OffscreenPassTarget dirtyTarget = target;
        dirtyTarget.farClipGuard.enabled = true;
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(prodSubmitter, dirtyTarget, drawList)) &&
                  overlay.lastSubmittedQuadCount() == expectedDrawn,
              "HudD3D11Overlay::draw ProductionD3D11Submitter sanitizes dirty scene target");
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(prodSubmitter, rtv.get(), 128.0f, 128.0f, drawList)) &&
                  overlay.lastSubmittedQuadCount() == expectedDrawn,
              "HudD3D11Overlay::draw ProductionD3D11Submitter RTV overload succeeded");
    }

    // Verify optional skipping of untextured text quads (including labelled
    // AmmoCounter/CallBox text such as hud_ammo_text / hud_callbox_text) so
    // live frames do not render solid placeholder rectangles over the 3D scene.
    check(!overlay.skipUntexturedTextQuads(),
          "HudD3D11Overlay skipUntexturedTextQuads defaults to false");
    overlay.setSkipUntexturedTextQuads(true);
    check(overlay.skipUntexturedTextQuads(),
          "HudD3D11Overlay setSkipUntexturedTextQuads(true) persists");
    context->ClearRenderTargetView(rtv.get(), clearBlack);
    check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, drawList)) &&
              overlay.lastSubmittedQuadCount() + overlay.lastSkippedQuadCount() == drawList.quads.size() &&
              overlay.lastSubmittedQuadCount() == expectedDrawn,
          "HudD3D11Overlay skips untextured text and uncached sprite quads cleanly");

    pp::hud::HudOverlayDrawList textOnly{};
    textOnly.viewportWidth = 128.0f;
    textOnly.viewportHeight = 128.0f;
    pp::hud::HudOverlayQuad txtQuad{};
    txtQuad.x = 8.0f;
    txtQuad.y = 8.0f;
    txtQuad.width = 40.0f;
    txtQuad.height = 14.0f;
    txtQuad.ndcMinX = -0.875f;
    txtQuad.ndcMaxX = -0.25f;
    txtQuad.ndcMinY = 0.65625f;
    txtQuad.ndcMaxY = 0.875f;
    txtQuad.category = pp::hud::HudOverlayCategory::HudText;
    txtQuad.stem = "hud_time";
    txtQuad.label = "02:05";
    textOnly.textQuadCount = 1u;
    textOnly.quads.push_back(txtQuad);
    pp::hud::HudOverlayDrawList skipAllLabels = textOnly;
    pp::hud::HudOverlayQuad ammoTxtQuad = txtQuad;
    ammoTxtQuad.category = pp::hud::HudOverlayCategory::AmmoCounter;
    ammoTxtQuad.stem = "hud_ammo_text";
    ammoTxtQuad.label = "rifle 5/20";
    skipAllLabels.ammoQuadCount = 1u;
    skipAllLabels.quads.push_back(ammoTxtQuad);
    pp::hud::HudOverlayQuad callboxTxtQuad = txtQuad;
    callboxTxtQuad.category = pp::hud::HudOverlayCategory::CallBox;
    callboxTxtQuad.stem = "hud_callbox_text";
    callboxTxtQuad.label = "Call";
    skipAllLabels.callBoxQuadCount = 1u;
    skipAllLabels.quads.push_back(callboxTxtQuad);
    check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, skipAllLabels)) &&
              overlay.lastSubmittedQuadCount() == 0u &&
              overlay.lastSkippedQuadCount() == 3u &&
              overlay.lastDrawCallCount() == 0u,
          "HudD3D11Overlay returns S_OK with zero draw calls when all text/ammo/callbox labels are skipped");

    // Authentic UI rule: no generated 5x7 font atlas and no default dark backing pill.
    check(!overlay.hasFontAtlas(),
          "HudD3D11Overlay has no generated font atlas before authentic TGA fonts are loaded");
    check(!overlay.renderTextGlyphs(),
          "HudD3D11Overlay renderTextGlyphs defaults to false");
    check(overlay.textDropShadow() && !overlay.textBackdrop(),
          "HudD3D11Overlay enables drop-shadow and disables dark backdrop pill by default");
    overlay.setRenderTextGlyphs(true);
    check(overlay.renderTextGlyphs(),
          "HudD3D11Overlay setRenderTextGlyphs(true) persists");

    // Load authentic Primal Prey Interface\fonts\*.tga & Clint's Topaz uprez PNGs
    // when available on the local test machine.
    const std::filesystem::path authenticHome("H:\\PP-playtest-unified\\Home");
    const std::filesystem::path uprezEmbedded("H:\\PP-lanes\\textures\\topaz-out-clint\\embedded");
    std::error_code fsEc;
    if (std::filesystem::is_directory(authenticHome / "2d art" / "Interface" / "fonts", fsEc)) {
        std::vector<std::string> hudErrors;
        const std::size_t authenticLoaded = overlay.loadAuthenticHudAssets(
            authenticHome,
            std::filesystem::is_directory(uprezEmbedded, fsEc) ? uprezEmbedded : std::filesystem::path{},
            {},
            &hudErrors);
        check(authenticLoaded > 0u,
              "HudD3D11Overlay loads authentic HUD sprites from Home/uprez");
        check(overlay.hasFontAtlas() && overlay.loadedFontName() == "f_info_14.tga",
              "HudD3D11Overlay loads authentic Interface/fonts/f_info_14.tga bitmap font");

        if (std::filesystem::is_directory(uprezEmbedded, fsEc)) {
            check(overlay.loadedTextureWidth("hud_compass") == 1024u &&
                      overlay.loadedTextureHeight("hud_compass") == 1024u,
                  "HudD3D11Overlay keeps Clint's Topaz hud_compass.png at full 1024x1024 resolution");
            check(overlay.loadedTextureWidth("hud_bar_full") == 1024u &&
                      overlay.loadedTextureHeight("hud_bar_full") == 256u,
                  "HudD3D11Overlay keeps Clint's Topaz hud_bar_full.png at full 1024x256 resolution");
            check(overlay.loadedTextureWidth("crosshair_green") == 512u &&
                      overlay.loadedTextureHeight("crosshair_green") == 512u,
                  "HudD3D11Overlay keeps Clint's Topaz crosshair_green.png at full 512x512 resolution");
            check(overlay.loadedTextureWidth("tsu") == 1024u &&
                      overlay.loadedTextureWidth("tsu_map") == 1024u &&
                      overlay.loadedTextureWidth("tsu_beam") == 1024u,
                  "HudD3D11Overlay keeps Clint's Topaz tsu/tsu_map/tsu_beam at full 1024x1024 resolution");
        }

        // Default authentic text mode: drop shadow + foreground glyphs, NO backdrop pill.
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, textOnly)) &&
                  overlay.lastTextGlyphQuadCount() == 5u &&
                  overlay.lastSubmittedQuadCount() == 10u &&
                  overlay.lastTexturedQuadCount() == 10u &&
                  overlay.lastSkippedQuadCount() == 0u &&
                  overlay.lastDrawCallCount() == 1u,
              "HudD3D11Overlay renders '02:05' with authentic f_info_14.tga shadow+fg glyphs in 1 draw call");

        // Raw glyph mode (drop-shadow disabled) emits strictly 5 foreground glyphs.
        overlay.setTextDropShadow(false);
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, textOnly)) &&
                  overlay.lastTextGlyphQuadCount() == 5u &&
                  overlay.lastSubmittedQuadCount() == 5u &&
                  overlay.lastTexturedQuadCount() == 5u &&
                  overlay.lastSkippedQuadCount() == 0u &&
                  overlay.lastDrawCallCount() == 1u,
              "HudD3D11Overlay renders '02:05' as 5 authentic batched glyph quads without shadow");

        pp::hud::HudOverlayDrawList spacedText = textOnly;
        spacedText.quads[0].label = "A B";
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, spacedText)) &&
                  overlay.lastTextGlyphQuadCount() == 2u &&
                  overlay.lastSubmittedQuadCount() == 2u &&
                  overlay.lastDrawCallCount() == 1u,
              "HudD3D11Overlay skips space when rendering authentic glyph quads for 'A B'");

        pp::hud::HudOverlayDrawList multiLineText = textOnly;
        multiLineText.quads[0].label = "AB\r\nCD";
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, multiLineText)) &&
                  overlay.lastTextGlyphQuadCount() == 4u &&
                  overlay.lastSubmittedQuadCount() == 4u &&
                  overlay.lastTexturedQuadCount() == 4u &&
                  overlay.lastDrawCallCount() == 1u,
              "HudD3D11Overlay wraps multi-line labels into 4 authentic glyph quads");

        overlay.setTextDropShadow(true);

        // Verify authentic scope & binoculars textures draw cleanly.
        pp::hud::HudFrameOutput opticsFrame{};
        const auto scopeLayout = pp::hud::computeReticleLayout(
            256.0f, 256.0f, pp::hud::ReticleMode::Scope, pp::hud::ReticleColor::Neutral);
        opticsFrame.mergedSprites = scopeLayout.sprites;
        const auto scopeDraw = pp::hud::buildHudOverlayDrawList(opticsFrame, 256.0f, 256.0f);
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 256.0f, 256.0f, scopeDraw)),
              "HudD3D11Overlay draws authentic scope overlay cleanly");

        const auto binocLayout = pp::hud::computeReticleLayout(
            256.0f, 256.0f, pp::hud::ReticleMode::Binoculars, pp::hud::ReticleColor::Neutral);
        opticsFrame.mergedSprites = binocLayout.sprites;
        const auto binocDraw = pp::hud::buildHudOverlayDrawList(opticsFrame, 256.0f, 256.0f);
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 256.0f, 256.0f, binocDraw)),
              "HudD3D11Overlay draws authentic binoculars overlay cleanly");

        // Regression test: submit authentic HUD sprites + TGA text through
        // ProductionD3D11Submitter onto a 640x480 WARP target cleared to a
        // known background color and verify by PIXELS (not counters alone).
        if (prodSubmitter.isInitialized()) {
            const UINT kW = 640u;
            const UINT kH = 480u;
            D3D11_TEXTURE2D_DESC rt640Desc{};
            rt640Desc.Width = kW;
            rt640Desc.Height = kH;
            rt640Desc.MipLevels = 1u;
            rt640Desc.ArraySize = 1u;
            rt640Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            rt640Desc.SampleDesc.Count = 1u;
            rt640Desc.Usage = D3D11_USAGE_DEFAULT;
            rt640Desc.BindFlags = D3D11_BIND_RENDER_TARGET;

            pp::d3d11::ComRef<ID3D11Texture2D> rt640;
            pp::d3d11::ComRef<ID3D11RenderTargetView> rtv640;
            check(SUCCEEDED(device->CreateTexture2D(&rt640Desc, nullptr, rt640.put())) &&
                      SUCCEEDED(device->CreateRenderTargetView(rt640.get(), nullptr, rtv640.put())),
                  "640x480 offscreen RGBA8 RTV created for authentic HUD pixel check");

            D3D11_TEXTURE2D_DESC stage640Desc = rt640Desc;
            stage640Desc.Usage = D3D11_USAGE_STAGING;
            stage640Desc.BindFlags = 0u;
            stage640Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            pp::d3d11::ComRef<ID3D11Texture2D> stage640;
            check(SUCCEEDED(device->CreateTexture2D(&stage640Desc, nullptr, stage640.put())),
                  "640x480 staging texture created for authentic HUD pixel check");

            auto countChangedPixels = [&](const std::uint8_t bg[3]) -> std::size_t {
                std::size_t changed = 0u;
                context->CopyResource(stage640.get(), rt640.get());
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(context->Map(stage640.get(), 0u, D3D11_MAP_READ, 0u, &m))) {
                    const auto* base = static_cast<const std::uint8_t*>(m.pData);
                    for (UINT y = 0u; y < kH; ++y) {
                        const auto* row = base + y * m.RowPitch;
                        for (UINT x = 0u; x < kW; ++x) {
                            const int dr = static_cast<int>(row[x * 4u + 0u]) - bg[0];
                            const int dg = static_cast<int>(row[x * 4u + 1u]) - bg[1];
                            const int db = static_cast<int>(row[x * 4u + 2u]) - bg[2];
                            if (std::abs(dr) > 2 || std::abs(dg) > 2 || std::abs(db) > 2) {
                                ++changed;
                            }
                        }
                    }
                    context->Unmap(stage640.get(), 0u);
                }
                return changed;
            };

            const float kBgFloat[4] = {32.0f / 255.0f, 64.0f / 255.0f, 96.0f / 255.0f, 1.0f};
            const std::uint8_t kBgU8[3] = {32u, 64u, 96u};

            // Full in-hunt HUD frame at 640x480 with authentic textures + TGA font.
            pp::audio::LiveAudioHudConfig cfg640{};
            cfg640.useWasapiIfAvailable = false;
            cfg640.viewportWidth = static_cast<float>(kW);
            cfg640.viewportHeight = static_cast<float>(kH);
            pp::audio::LiveAudioHudIntegration live640(cfg640);
            pp::FieldTickResult tick640{};
            tick640.walk.cameraPose.eye = {5.0f, 1.8f, 10.0f};
            tick640.walk.footPosition = {5.0f, 0.0f, 10.0f};
            tick640.walk.flyPose.yaw = 0.5f;
            tick640.ammoInMagazine = 5u;
            tick640.magazineCapacity = 6u;
            tick640.reserveAmmo = 18u;
            tick640.sim.playerHealth = 1800.0f;
            pp::FieldActorSyncState actor640{};
            actor640.actorId = 3u;
            actor640.actorName = "Raptor";
            actor640.position = {18.0f, 0.0f, 28.0f};
            pp::audio::LiveAudioHudFrameInputs in640{};
            in640.weaponName = "Rifle";
            in640.callboxActive = true;
            in640.callboxText = "Raptor";
            const auto frame640 = live640.updateFromFieldTick(tick640, {actor640}, in640);

            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            overlay.setSkipUntexturedTextQuads(true);
            overlay.setRenderTextGlyphs(true);
            const HRESULT hudHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), frame640.overlay);
            check(SUCCEEDED(hudHr) && prodSubmitter.lastError().empty(),
                  "ProductionD3D11Submitter accepted full authentic HUD overlay without rejection");
            const std::size_t hudChanged = countChangedPixels(kBgU8);
            check(hudChanged > 500u,
                  "Authentic HUD overlay actually changed pixels on 640x480 WARP background");

            // Authentic crosshair sprite quad submitted directly via ProductionD3D11Submitter.
            pp::hud::HudOverlayDrawList singleCrosshair{};
            singleCrosshair.viewportWidth = static_cast<float>(kW);
            singleCrosshair.viewportHeight = static_cast<float>(kH);
            pp::hud::HudOverlayQuad xq{};
            xq.x = 256.0f;
            xq.y = 176.0f;
            xq.width = 128.0f;
            xq.height = 128.0f;
            xq.ndcMinX = -0.2f;
            xq.ndcMaxX = 0.2f;
            xq.ndcMinY = -0.266667f;
            xq.ndcMaxY = 0.266667f;
            xq.layer = 10;
            xq.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
            xq.category = pp::hud::HudOverlayCategory::Reticle;
            xq.stem = "crosshair_green";
            xq.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
            xq.color = {1.0f, 1.0f, 1.0f, 1.0f};
            singleCrosshair.quads.push_back(xq);
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT xHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), singleCrosshair);
            check(SUCCEEDED(xHr) && prodSubmitter.lastError().empty() &&
                      overlay.lastTexturedQuadCount() == 1u,
                  "ProductionD3D11Submitter accepted authentic crosshair_green sprite quad");
            const std::size_t xChanged = countChangedPixels(kBgU8);
            check(xChanged > 50u,
                  "Authentic crosshair_green sprite changed pixels over 640x480 background");

            // Authentic f_info_14.tga text pixel check over known background.
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT tHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), textOnly);
            check(SUCCEEDED(tHr) && prodSubmitter.lastError().empty() &&
                      overlay.lastTextGlyphQuadCount() == 5u,
                  "ProductionD3D11Submitter accepted authentic f_info_14.tga text glyphs");
            const std::size_t tChanged = countChangedPixels(kBgU8);
            check(tChanged > 20u,
                  "Authentic f_info_14.tga text changed pixels over 640x480 background");

            // Authentic scope and binoculars pixel checks on 640x480 target.
            pp::hud::HudFrameOutput opt640{};
            opt640.mergedSprites = pp::hud::computeReticleLayout(
                static_cast<float>(kW), static_cast<float>(kH),
                pp::hud::ReticleMode::Scope, pp::hud::ReticleColor::Neutral).sprites;
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT sHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH),
                pp::hud::buildHudOverlayDrawList(opt640, static_cast<float>(kW), static_cast<float>(kH)));
            check(SUCCEEDED(sHr) && prodSubmitter.lastError().empty(),
                  "ProductionD3D11Submitter accepted authentic scope overlay");
            const std::size_t sChanged = countChangedPixels(kBgU8);

            opt640.mergedSprites = pp::hud::computeReticleLayout(
                static_cast<float>(kW), static_cast<float>(kH),
                pp::hud::ReticleMode::Binoculars, pp::hud::ReticleColor::Neutral).sprites;
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT bHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH),
                pp::hud::buildHudOverlayDrawList(opt640, static_cast<float>(kW), static_cast<float>(kH)));
            check(SUCCEEDED(bHr) && prodSubmitter.lastError().empty(),
                  "ProductionD3D11Submitter accepted authentic binoculars overlay");
            const std::size_t bChanged = countChangedPixels(kBgU8);

            check(sChanged > 1000u && bChanged > 1000u,
                  "Authentic scope and binoculars overlays changed pixels over 640x480 background");

            // Authentic TSU radar disc pixel check on 640x480 target.
            pp::hud::RadarDiscConfig discCfg{};
            discCfg.centerX = 96.0f;
            discCfg.centerY = 96.0f;
            discCfg.diameter = 148.0f;
            pp::hud::ProjectedBlip dinoBlip{};
            dinoBlip.id = "raptor_1";
            dinoBlip.kind = pp::hud::CompassBlipKind::Dino;
            dinoBlip.radarX = 0.25f;
            dinoBlip.radarY = -0.30f;
            pp::hud::HudFrameOutput radar640{};
            radar640.mergedSprites = pp::hud::computeRadarDiscLayout(discCfg, 0.0f, {dinoBlip});
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT rHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH),
                pp::hud::buildHudOverlayDrawList(radar640, static_cast<float>(kW), static_cast<float>(kH)));
            check(SUCCEEDED(rHr) && prodSubmitter.lastError().empty(),
                  "ProductionD3D11Submitter accepted authentic TSU radar disc");
            const std::size_t rChanged = countChangedPixels(kBgU8);
            check(rChanged > 500u,
                  "Authentic TSU radar disc changed pixels over 640x480 background");

            // Authentic circular hud_compass dial pixel check on 640x480 target.
            pp::hud::HudOverlayDrawList compassOnly{};
            compassOnly.viewportWidth = static_cast<float>(kW);
            compassOnly.viewportHeight = static_cast<float>(kH);
            pp::hud::HudOverlayQuad cq{};
            cq.x = 284.0f;
            cq.y = 16.0f;
            cq.width = 72.0f;
            cq.height = 72.0f;
            cq.ndcMinX = (cq.x / static_cast<float>(kW)) * 2.0f - 1.0f;
            cq.ndcMaxX = ((cq.x + cq.width) / static_cast<float>(kW)) * 2.0f - 1.0f;
            cq.ndcMinY = 1.0f - ((cq.y + cq.height) / static_cast<float>(kH)) * 2.0f;
            cq.ndcMaxY = 1.0f - (cq.y / static_cast<float>(kH)) * 2.0f;
            cq.rotationRad = -0.785398f;
            cq.layer = 2;
            cq.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
            cq.category = pp::hud::HudOverlayCategory::Compass;
            cq.stem = "hud_compass";
            cq.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
            cq.color = {1.0f, 1.0f, 1.0f, 1.0f};
            compassOnly.quads.push_back(cq);
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT cHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), compassOnly);
            check(SUCCEEDED(cHr) && prodSubmitter.lastError().empty() &&
                      overlay.lastTexturedQuadCount() == 1u,
                  "ProductionD3D11Submitter accepted authentic circular hud_compass dial quad");
            const std::size_t cChanged = countChangedPixels(kBgU8);
            check(cChanged > 100u,
                  "Authentic circular hud_compass dial changed pixels over 640x480 background");

            // Authentic Topaz bar sprite pixel check on 640x480 target.
            pp::hud::HudOverlayDrawList barOnly{};
            barOnly.viewportWidth = static_cast<float>(kW);
            barOnly.viewportHeight = static_cast<float>(kH);
            pp::hud::HudOverlayQuad bq{};
            bq.x = 24.0f;
            bq.y = 400.0f;
            bq.width = 160.0f;
            bq.height = 20.0f;
            bq.ndcMinX = -1.0f + (24.0f / static_cast<float>(kW)) * 2.0f;
            bq.ndcMaxX = -1.0f + (184.0f / static_cast<float>(kW)) * 2.0f;
            bq.ndcMinY = 1.0f - (420.0f / static_cast<float>(kH)) * 2.0f;
            bq.ndcMaxY = 1.0f - (400.0f / static_cast<float>(kH)) * 2.0f;
            bq.layer = 2;
            bq.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
            bq.category = pp::hud::HudOverlayCategory::Other;
            bq.stem = "hud_bar_solid_full";
            bq.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
            bq.color = {1.0f, 1.0f, 1.0f, 1.0f};
            barOnly.quads.push_back(bq);
            context->ClearRenderTargetView(rtv640.get(), kBgFloat);
            const HRESULT barHr = overlay.draw(
                prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), barOnly);
            check(SUCCEEDED(barHr) && prodSubmitter.lastError().empty() &&
                      overlay.lastTexturedQuadCount() == 1u,
                  "ProductionD3D11Submitter accepted authentic hud_bar_solid_full sprite quad");
            const std::size_t barChanged = countChangedPixels(kBgU8);
            check(barChanged > 100u,
                  "Authentic hud_bar_solid_full sprite changed pixels over 640x480 background");

            // Authentic hud_bar_solid_empty (callbox/vitals backing frame), crosshair_red,
            // and hud_icon_bullet pixel checks via ProductionD3D11Submitter.
            auto verifySpritePixels = [&](std::string_view stem,
                                          float x, float y, float w, float h,
                                          pp::hud::HudOverlayCategory cat,
                                          std::size_t minChanged) -> std::size_t {
                pp::hud::HudOverlayDrawList dl{};
                dl.viewportWidth = static_cast<float>(kW);
                dl.viewportHeight = static_cast<float>(kH);
                pp::hud::HudOverlayQuad q{};
                q.x = x;
                q.y = y;
                q.width = w;
                q.height = h;
                q.ndcMinX = -1.0f + (x / static_cast<float>(kW)) * 2.0f;
                q.ndcMaxX = -1.0f + ((x + w) / static_cast<float>(kW)) * 2.0f;
                q.ndcMinY = 1.0f - ((y + h) / static_cast<float>(kH)) * 2.0f;
                q.ndcMaxY = 1.0f - (y / static_cast<float>(kH)) * 2.0f;
                q.layer = 3;
                q.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
                q.category = cat;
                q.stem = std::string(stem);
                q.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
                q.color = {1.0f, 1.0f, 1.0f, 1.0f};
                dl.quads.push_back(q);
                context->ClearRenderTargetView(rtv640.get(), kBgFloat);
                const HRESULT hr = overlay.draw(
                    prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), dl);
                const std::string acceptMsg =
                    "ProductionD3D11Submitter accepted authentic " + std::string(stem) + " sprite quad";
                check(SUCCEEDED(hr) && prodSubmitter.lastError().empty() &&
                          overlay.lastTexturedQuadCount() == 1u,
                      acceptMsg.c_str());
                const std::size_t changed = countChangedPixels(kBgU8);
                const std::string pixelMsg =
                    "Authentic " + std::string(stem) + " sprite changed pixels over 640x480 background";
                check(changed > minChanged, pixelMsg.c_str());
                return changed;
            };
            const std::size_t barEmptyChanged = verifySpritePixels(
                "hud_bar_solid_empty", 0.0f, 400.0f, 200.0f, 20.0f, pp::hud::HudOverlayCategory::CallBox, 100u);
            const std::size_t crosshairRedChanged = verifySpritePixels(
                "crosshair_red", 256.0f, 176.0f, 128.0f, 128.0f, pp::hud::HudOverlayCategory::Reticle, 50u);
            const std::size_t ammoIconChanged = verifySpritePixels(
                "hud_icon_bullet", 590.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            const std::size_t tsuBeamChanged = verifySpritePixels(
                "tsu_beam", 460.0f, 20.0f, 160.0f, 160.0f, pp::hud::HudOverlayCategory::Radar, 100u);
            const std::size_t tsuBlipDinoChanged = verifySpritePixels(
                "tsu_blip_dino", 530.0f, 90.0f, 24.0f, 24.0f, pp::hud::HudOverlayCategory::Radar, 50u);
            const std::size_t barSolidUnavailChanged = verifySpritePixels(
                "hud_bar_solid_unavailable", 0.0f, 430.0f, 200.0f, 20.0f, pp::hud::HudOverlayCategory::AmmoCounter, 100u);
            const std::size_t nightVisionChanged = verifySpritePixels(
                "night_vision", 0.0f, 0.0f, 128.0f, 128.0f, pp::hud::HudOverlayCategory::NightVision, 100u);
            const std::size_t thermalOpticsChanged = verifySpritePixels(
                "thermal_optics", 140.0f, 0.0f, 128.0f, 128.0f, pp::hud::HudOverlayCategory::Optics, 100u);
            const std::size_t coverScentChanged = verifySpritePixels(
                "cover_scent", 280.0f, 0.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t callBoxIconChanged = verifySpritePixels(
                "call_box", 360.0f, 0.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::CallBox, 100u);
            const std::size_t tsuMapChanged = verifySpritePixels(
                "tsu_map", 460.0f, 20.0f, 160.0f, 160.0f, pp::hud::HudOverlayCategory::Radar, 100u);
            const std::size_t barFullChanged = verifySpritePixels(
                "hud_bar_full", 0.0f, 340.0f, 200.0f, 20.0f, pp::hud::HudOverlayCategory::AmmoCounter, 100u);
            const std::size_t barEmptyStxChanged = verifySpritePixels(
                "hud_bar_empty", 0.0f, 370.0f, 200.0f, 20.0f, pp::hud::HudOverlayCategory::AmmoCounter, 100u);
            const std::size_t barUnavailChanged = verifySpritePixels(
                "hud_bar_unavailable", 0.0f, 460.0f, 200.0f, 20.0f, pp::hud::HudOverlayCategory::AmmoCounter, 100u);
            const std::size_t tsuBlipPlayerChanged = verifySpritePixels(
                "tsu_blip_player", 530.0f, 90.0f, 24.0f, 24.0f, pp::hud::HudOverlayCategory::Radar, 50u);
            const std::size_t dinoBaitChanged = verifySpritePixels(
                "dino_bait", 280.0f, 80.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t stasisMineChanged = verifySpritePixels(
                "stasis_mine", 360.0f, 80.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t stasisEffectChanged = verifySpritePixels(
                "stasis_effect", 280.0f, 160.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t stasisRingChanged = verifySpritePixels(
                "stasis_effect_ring", 360.0f, 160.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t shellIconChanged = verifySpritePixels(
                "hud_icon_shell", 550.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            const std::size_t tranqIconChanged = verifySpritePixels(
                "hud_icon_tranq", 510.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            const std::size_t batteryIconChanged = verifySpritePixels(
                "hud_icon_battery", 470.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            const std::size_t healthIconChanged = verifySpritePixels(
                "hud_icon_health", 430.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::Other, 40u);
            const std::size_t digit0Changed = verifySpritePixels(
                "hud_icon_0", 390.0f, 430.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            std::size_t digit1to9MinChanged = std::numeric_limits<std::size_t>::max();
            for (int d = 1; d <= 9; ++d) {
                const std::string stem = "hud_icon_" + std::to_string(d);
                const std::size_t changed = verifySpritePixels(
                    stem, 32.0f * static_cast<float>(d), 430.0f, 32.0f, 32.0f,
                    pp::hud::HudOverlayCategory::AmmoCounter, 40u);
                digit1to9MinChanged = std::min(digit1to9MinChanged, changed);
            }
            const std::size_t tsuBlipGoalChanged = verifySpritePixels(
                "tsu_blip_goal", 530.0f, 90.0f, 24.0f, 24.0f, pp::hud::HudOverlayCategory::Radar, 50u);
            const std::size_t tsuBlipItemChanged = verifySpritePixels(
                "tsu_blip_item", 530.0f, 120.0f, 24.0f, 24.0f, pp::hud::HudOverlayCategory::Radar, 50u);
            const std::size_t tsuCompassEqChanged = verifySpritePixels(
                "tsu_compass", 460.0f, 20.0f, 160.0f, 160.0f, pp::hud::HudOverlayCategory::Compass, 100u);
            const std::size_t tsuKeyChanged = verifySpritePixels(
                "tsu_key", 360.0f, 240.0f, 64.0f, 64.0f, pp::hud::HudOverlayCategory::Other, 100u);
            const std::size_t hudIconBackChanged = verifySpritePixels(
                "hud_icon_back", 430.0f, 380.0f, 32.0f, 32.0f, pp::hud::HudOverlayCategory::AmmoCounter, 40u);
            const std::size_t crosshairBlackChanged = verifySpritePixels(
                "crosshair_black", 256.0f, 176.0f, 128.0f, 128.0f, pp::hud::HudOverlayCategory::Reticle, 50u);
            const std::size_t crosshairBlackSubChanged = verifySpritePixels(
                "crosshair_black_sub", 256.0f, 176.0f, 128.0f, 128.0f, pp::hud::HudOverlayCategory::Reticle, 50u);

            // Authentic Interface\fonts\*.tga directory loads all 5 preferred fonts.
            check(overlay.loadedFontCount() == 5u,
                  "All 5 preferred Interface/fonts TGA fonts loaded cleanly");

            // Full-screen screen tint washes (hurt flash alpha blend + night vision additive blend)
            // must be accepted by ProductionD3D11Submitter and visibly shift pixels.
            auto verifyScreenWashPixels = [&](std::string_view stem,
                                              pp::hud::HudOverlayCategory cat,
                                              pp::hud::CrosshairBlendMode blend,
                                              pp::hud::HudOverlayColor color,
                                              int expectChannelIncrease) -> std::size_t {
                pp::hud::HudOverlayDrawList dl{};
                dl.viewportWidth = static_cast<float>(kW);
                dl.viewportHeight = static_cast<float>(kH);
                pp::hud::HudOverlayQuad q{};
                q.x = 0.0f;
                q.y = 0.0f;
                q.width = static_cast<float>(kW);
                q.height = static_cast<float>(kH);
                q.ndcMinX = -1.0f;
                q.ndcMaxX = 1.0f;
                q.ndcMinY = -1.0f;
                q.ndcMaxY = 1.0f;
                q.layer = (cat == pp::hud::HudOverlayCategory::HurtFlash) ? 1000 : -100;
                q.blendMode = blend;
                q.category = cat;
                q.stem = std::string(stem);
                q.color = color;
                q.spriteTint = color;
                dl.quads.push_back(q);
                context->ClearRenderTargetView(rtv640.get(), kBgFloat);
                const HRESULT hr = overlay.draw(
                    prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), dl);
                const std::string acceptMsg =
                    "ProductionD3D11Submitter accepted " + std::string(stem) + " wash quad";
                check(SUCCEEDED(hr) && prodSubmitter.lastError().empty() &&
                          overlay.lastSubmittedQuadCount() == 1u,
                      acceptMsg.c_str());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                context->CopyResource(stage640.get(), rt640.get());
                std::size_t changed = 0u;
                std::uint32_t sampleR = 0u, sampleG = 0u, sampleB = 0u;
                if (SUCCEEDED(context->Map(stage640.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                    const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
                    for (UINT y = 0; y < kH; ++y) {
                        const std::uint8_t* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
                        for (UINT x = 0; x < kW; ++x) {
                            const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
                            if (p[0] != kBgU8[0] || p[1] != kBgU8[1] || p[2] != kBgU8[2]) {
                                ++changed;
                            }
                        }
                    }
                    const std::uint8_t* center =
                        base + static_cast<std::size_t>(kH / 2u) * mapped.RowPitch +
                        static_cast<std::size_t>(kW / 2u) * 4u;
                    sampleR = center[0];
                    sampleG = center[1];
                    sampleB = center[2];
                    context->Unmap(stage640.get(), 0u);
                }
                const std::string pixelMsg =
                    std::string(stem) + " wash visibly shifted pixels over 640x480 background";
                check(changed == static_cast<std::size_t>(kW) * static_cast<std::size_t>(kH),
                      pixelMsg.c_str());
                if (expectChannelIncrease == 0) {
                    check(sampleR > kBgU8[0], "hud_hurt_flash increased red channel");
                } else if (expectChannelIncrease == 1) {
                    check(sampleG > kBgU8[1], "night_vision_overlay increased green channel");
                }
                return changed;
            };
            const std::size_t hurtFlashChanged = verifyScreenWashPixels(
                "hud_hurt_flash", pp::hud::HudOverlayCategory::HurtFlash,
                pp::hud::CrosshairBlendMode::AlphaBlend, {1.0f, 0.05f, 0.05f, 0.35f}, 0);
            const std::size_t nvgWashChanged = verifyScreenWashPixels(
                "night_vision_overlay", pp::hud::HudOverlayCategory::NightVision,
                pp::hud::CrosshairBlendMode::Additive, {0.15f, 0.90f, 0.25f, 0.28f}, 1);

            // Merge 7 root-cause guard: ProductionD3D11Submitter must reject unbound DrawBatches
            // (validateDrawBatch requireBoundTexture=true), even when a valid SRV is supplied,
            // and accept the exact same batch once batch.texture.bound = true.
            {
                D3D11_TEXTURE2D_DESC wDesc{};
                wDesc.Width = 1u;
                wDesc.Height = 1u;
                wDesc.MipLevels = 1u;
                wDesc.ArraySize = 1u;
                wDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                wDesc.SampleDesc.Count = 1u;
                wDesc.Usage = D3D11_USAGE_IMMUTABLE;
                wDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                const std::uint32_t kWhite = 0xFFFFFFFFu;
                D3D11_SUBRESOURCE_DATA wData{};
                wData.pSysMem = &kWhite;
                wData.SysMemPitch = 4u;
                pp::d3d11::ComRef<ID3D11Texture2D> wTex;
                pp::d3d11::ComRef<ID3D11ShaderResourceView> wSrv;
                const HRESULT wTexHr = device->CreateTexture2D(&wDesc, &wData, wTex.put());
                const HRESULT wSrvHr = SUCCEEDED(wTexHr)
                                           ? device->CreateShaderResourceView(wTex.get(), nullptr, wSrv.put())
                                           : wTexHr;
                check(SUCCEEDED(wSrvHr) && wSrv.get() != nullptr,
                      "Create 1x1 SRV for unbound DrawBatch regression check");

                pp::DrawBatch testBatch{};
                testBatch.source = pp::BatchSourceKind::Custom;
                testBatch.texture.bound = false;
                testBatch.world = pp::identityMatrix();
                testBatch.viewProjection = pp::identityMatrix();
                testBatch.fog.enabled = false;
                testBatch.state.depth = pp::DepthMode::Disabled;
                testBatch.state.cull = pp::CullMode::None;
                testBatch.state.alpha = pp::AlphaMode::AlphaBlend;
                testBatch.state.vertexColor = pp::VertexColorMode::ModulateRgba;
                pp::SceneVertex v0{}, v1{}, v2{};
                v0.position = {-0.2f, -0.2f, 0.0f};
                v1.position = {0.2f, -0.2f, 0.0f};
                v2.position = {0.0f, 0.2f, 0.0f};
                testBatch.vertices = {v0, v1, v2};
                testBatch.indices = {0u, 1u, 2u};
                pp::d3d11::OffscreenPassTarget testTarget{};
                testTarget.colorTarget = rtv640.get();
                testTarget.viewport.width = static_cast<float>(kW);
                testTarget.viewport.height = static_cast<float>(kH);
                testTarget.viewport.minDepth = 0.0f;
                testTarget.viewport.maxDepth = 1.0f;

                const HRESULT unboundHr = prodSubmitter.submitBatch(
                    testTarget, testBatch, wSrv.get(), pp::d3d11::BlendMode::Standard);
                check(unboundHr == E_INVALIDARG,
                      "ProductionD3D11Submitter rejects DrawBatch with texture.bound=false");

                testBatch.texture.bound = true;
                const HRESULT boundHr = prodSubmitter.submitBatch(
                    testTarget, testBatch, wSrv.get(), pp::d3d11::BlendMode::Standard);
                check(SUCCEEDED(boundHr),
                      "ProductionD3D11Submitter accepts identical DrawBatch once texture.bound=true");
            }

            // Verify authentic f_info_14.tga text renders WITHOUT an opaque dark pill backdrop
            // (both ink pixels changed and untouched (32,64,96) background pixels remain inside box).
            std::size_t textBoxUnchangedBg = 0u;
            std::size_t textBoxInkChanged = 0u;
            {
                pp::hud::HudOverlayDrawList tdl{};
                tdl.viewportWidth = static_cast<float>(kW);
                tdl.viewportHeight = static_cast<float>(kH);
                pp::hud::HudOverlayQuad tq{};
                tq.x = 20.0f;
                tq.y = 430.0f;
                tq.width = 60.0f;
                tq.height = 18.0f;
                tq.ndcMinX = tq.x * (2.0f / static_cast<float>(kW)) - 1.0f;
                tq.ndcMaxX = (tq.x + tq.width) * (2.0f / static_cast<float>(kW)) - 1.0f;
                tq.ndcMaxY = 1.0f - tq.y * (2.0f / static_cast<float>(kH));
                tq.ndcMinY = 1.0f - (tq.y + tq.height) * (2.0f / static_cast<float>(kH));
                tq.layer = 10;
                tq.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
                tq.category = pp::hud::HudOverlayCategory::HudText;
                tq.color = {0.95f, 0.98f, 0.90f, 1.0f};
                tq.spriteTint = tq.color;
                tq.stem = "hud_time";
                tq.label = "04:20";
                tdl.quads.push_back(tq);
                context->ClearRenderTargetView(rtv640.get(), kBgFloat);
                const HRESULT tHr = overlay.draw(
                    prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), tdl);
                check(SUCCEEDED(tHr) && overlay.lastTextGlyphQuadCount() > 0u,
                      "f_info_14.tga hud_time renders glyph quads without dark pill");
                D3D11_MAPPED_SUBRESOURCE mapped{};
                context->CopyResource(stage640.get(), rt640.get());
                if (SUCCEEDED(context->Map(stage640.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                    const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
                    for (UINT y = 430u; y < 448u; ++y) {
                        const std::uint8_t* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
                        for (UINT x = 20u; x < 80u; ++x) {
                            const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
                            if (p[0] == kBgU8[0] && p[1] == kBgU8[1] && p[2] == kBgU8[2]) {
                                ++textBoxUnchangedBg;
                            } else {
                                ++textBoxInkChanged;
                            }
                        }
                    }
                    context->Unmap(stage640.get(), 0u);
                }
                check(textBoxInkChanged > 20u && textBoxUnchangedBg > 100u,
                      "hud_time TGA text leaves background transparent (no dark pill box)");
            }

            // Verify screens.scr anchor regions (hudcallbox: 0,yb-80,200,yb-60 and
            // hudtime: 0,yb-50,200,yb-25) visibly render authentic sprites & TGA text on 640x480.
            std::size_t callboxAnchorChanged = 0u;
            std::size_t hudtimeAnchorChanged = 0u;
            {
                pp::hud::HudConfig scCfg{};
                scCfg.viewportWidth = static_cast<float>(kW);
                scCfg.viewportHeight = static_cast<float>(kH);
                pp::hud::HudSnapshot scSnap{};
                scSnap.callboxActive = true;
                scSnap.callboxText = "RADIO CHECK";
                scSnap.showHudTime = true;
                scSnap.missionTimeSeconds = 125.0f;
                const pp::hud::HudLayout scLayout = pp::hud::computeHudLayout(scCfg, scSnap);
                pp::hud::HudFrameOutput scFrame{};
                scFrame.baseLayout = scLayout;
                scFrame.mergedSprites = scLayout.sprites;
                scFrame.mergedTexts = scLayout.texts;
                const pp::hud::HudOverlayDrawList scDl = pp::hud::buildHudOverlayDrawList(
                    scFrame, static_cast<float>(kW), static_cast<float>(kH));
                context->ClearRenderTargetView(rtv640.get(), kBgFloat);
                const HRESULT scHr = overlay.draw(
                    prodSubmitter, rtv640.get(), static_cast<float>(kW), static_cast<float>(kH), scDl);
                check(SUCCEEDED(scHr) && overlay.lastSubmittedQuadCount() > 0u,
                      "screens.scr anchor layout accepted by ProductionD3D11Submitter");
                D3D11_MAPPED_SUBRESOURCE mapped{};
                context->CopyResource(stage640.get(), rt640.get());
                if (SUCCEEDED(context->Map(stage640.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                    const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
                    for (UINT y = 400u; y < 420u; ++y) { // yb-80..yb-60
                        const std::uint8_t* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
                        for (UINT x = 0u; x < 200u; ++x) {
                            const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
                            if (p[0] != kBgU8[0] || p[1] != kBgU8[1] || p[2] != kBgU8[2]) {
                                ++callboxAnchorChanged;
                            }
                        }
                    }
                    for (UINT y = 430u; y < 455u; ++y) { // yb-50..yb-25
                        const std::uint8_t* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
                        for (UINT x = 0u; x < 200u; ++x) {
                            const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
                            if (p[0] != kBgU8[0] || p[1] != kBgU8[1] || p[2] != kBgU8[2]) {
                                ++hudtimeAnchorChanged;
                            }
                        }
                    }
                    context->Unmap(stage640.get(), 0u);
                }
                check(callboxAnchorChanged > 100u,
                      "screens.scr hudcallbox anchor (0,yb-80,200,yb-60) visibly changed pixels");
                check(hudtimeAnchorChanged > 20u,
                      "screens.scr hudtime anchor (0,yb-50,200,yb-25) visibly changed pixels");
            }

            // Authentic Topaz uprez HUD textures (all 12) must remain loaded at full resolution (>256px).
            check(overlay.loadedTextureWidth("tsu") > 256u &&
                      overlay.loadedTextureHeight("tsu") > 256u &&
                      overlay.loadedTextureWidth("tsu_beam") > 256u &&
                      overlay.loadedTextureHeight("tsu_beam") > 256u &&
                      overlay.loadedTextureWidth("tsu_map") > 256u &&
                      overlay.loadedTextureHeight("tsu_map") > 256u &&
                      overlay.loadedTextureWidth("hud_compass") > 256u &&
                      overlay.loadedTextureWidth("crosshair_green") > 256u &&
                      overlay.loadedTextureWidth("crosshair_red") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_empty") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_full") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_unavailable") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_solid_full") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_solid_empty") > 256u &&
                      overlay.loadedTextureWidth("hud_bar_solid_unavailable") > 256u,
                  "All 12 authentic Topaz HUD/TSU/compass/crosshair/bar PNGs loaded at full resolution");

            check(overlay.loadedTextureWidth("scope") > 4u &&
                      overlay.loadedTextureHeight("scope") > 4u &&
                      overlay.loadedTextureWidth("binoculars") > 4u &&
                      overlay.loadedTextureHeight("binoculars") > 4u &&
                      overlay.loadedTextureWidth("night_vision") > 4u &&
                      overlay.loadedTextureHeight("night_vision") > 4u &&
                      overlay.loadedTextureWidth("thermal_optics") > 4u &&
                      overlay.loadedTextureHeight("thermal_optics") > 4u &&
                      overlay.loadedTextureWidth("cover_scent") > 4u &&
                      overlay.loadedTextureHeight("cover_scent") > 4u &&
                      overlay.loadedTextureWidth("call_box") > 4u &&
                      overlay.loadedTextureHeight("call_box") > 4u &&
                      overlay.loadedTextureWidth("dino_bait") > 4u &&
                      overlay.loadedTextureHeight("dino_bait") > 4u &&
                      overlay.loadedTextureWidth("stasis_mine") > 4u &&
                      overlay.loadedTextureHeight("stasis_mine") > 4u &&
                      overlay.loadedTextureWidth("stasis_effect") > 4u &&
                      overlay.loadedTextureHeight("stasis_effect") > 4u &&
                      overlay.loadedTextureWidth("stasis_effect_ring") > 4u &&
                      overlay.loadedTextureHeight("stasis_effect_ring") > 4u,
                  "Authentic equipment JPEGs replace 4x4 placeholder STX stubs");

            std::cout << "HUD_PIXEL_CHECK font=" << overlay.loadedFontName()
                      << " hudChanged=" << hudChanged
                      << " crosshairChanged=" << xChanged
                      << " textChanged=" << tChanged
                      << " radarChanged=" << rChanged
                      << " compassChanged=" << cChanged
                      << " barChanged=" << barChanged
                      << " barEmptyChanged=" << barEmptyChanged
                      << " crosshairRedChanged=" << crosshairRedChanged
                      << " ammoIconChanged=" << ammoIconChanged
                      << " tsuBeamChanged=" << tsuBeamChanged
                      << " tsuBlipDinoChanged=" << tsuBlipDinoChanged
                      << " barSolidUnavailChanged=" << barSolidUnavailChanged
                      << " nightVisionChanged=" << nightVisionChanged
                      << " thermalOpticsChanged=" << thermalOpticsChanged
                      << " coverScentChanged=" << coverScentChanged
                      << " callBoxIconChanged=" << callBoxIconChanged
                      << " tsuMapChanged=" << tsuMapChanged
                      << " barFullChanged=" << barFullChanged
                      << " barEmptyStxChanged=" << barEmptyStxChanged
                      << " barUnavailChanged=" << barUnavailChanged
                      << " tsuBlipPlayerChanged=" << tsuBlipPlayerChanged
                      << " dinoBaitChanged=" << dinoBaitChanged
                      << " stasisMineChanged=" << stasisMineChanged
                      << " stasisEffectChanged=" << stasisEffectChanged
                      << " stasisRingChanged=" << stasisRingChanged
                      << " shellIconChanged=" << shellIconChanged
                      << " tranqIconChanged=" << tranqIconChanged
                      << " batteryIconChanged=" << batteryIconChanged
                      << " healthIconChanged=" << healthIconChanged
                      << " digit0Changed=" << digit0Changed
                      << " digit1to9MinChanged=" << digit1to9MinChanged
                      << " tsuBlipGoalChanged=" << tsuBlipGoalChanged
                      << " tsuBlipItemChanged=" << tsuBlipItemChanged
                      << " tsuCompassEqChanged=" << tsuCompassEqChanged
                      << " tsuKeyChanged=" << tsuKeyChanged
                      << " hudIconBackChanged=" << hudIconBackChanged
                      << " crosshairBlackChanged=" << crosshairBlackChanged
                      << " crosshairBlackSubChanged=" << crosshairBlackSubChanged
                      << " fontsLoaded=" << overlay.loadedFontCount()
                      << " hurtFlashChanged=" << hurtFlashChanged
                      << " nvgWashChanged=" << nvgWashChanged
                      << " textBoxInkChanged=" << textBoxInkChanged
                      << " textBoxUnchangedBg=" << textBoxUnchangedBg
                      << " callboxAnchorChanged=" << callboxAnchorChanged
                      << " hudtimeAnchorChanged=" << hudtimeAnchorChanged
                      << " tsuDim=" << overlay.loadedTextureWidth("tsu")
                      << "x" << overlay.loadedTextureHeight("tsu")
                      << " tsuMapDim=" << overlay.loadedTextureWidth("tsu_map")
                      << "x" << overlay.loadedTextureHeight("tsu_map")
                      << " compassDim=" << overlay.loadedTextureWidth("hud_compass")
                      << "x" << overlay.loadedTextureHeight("hud_compass")
                      << " crosshairGreenDim=" << overlay.loadedTextureWidth("crosshair_green")
                      << "x" << overlay.loadedTextureHeight("crosshair_green")
                      << " barEmptyDim=" << overlay.loadedTextureWidth("hud_bar_empty")
                      << "x" << overlay.loadedTextureHeight("hud_bar_empty")
                      << " barFullDim=" << overlay.loadedTextureWidth("hud_bar_full")
                      << "x" << overlay.loadedTextureHeight("hud_bar_full")
                      << " barUnavailDim=" << overlay.loadedTextureWidth("hud_bar_unavailable")
                      << "x" << overlay.loadedTextureHeight("hud_bar_unavailable")
                      << " barSolidFullDim=" << overlay.loadedTextureWidth("hud_bar_solid_full")
                      << "x" << overlay.loadedTextureHeight("hud_bar_solid_full")
                      << " barSolidUnavailDim=" << overlay.loadedTextureWidth("hud_bar_solid_unavailable")
                      << "x" << overlay.loadedTextureHeight("hud_bar_solid_unavailable")
                      << " scopeDim=" << overlay.loadedTextureWidth("scope")
                      << "x" << overlay.loadedTextureHeight("scope")
                      << " scopeChanged=" << sChanged
                      << " binocDim=" << overlay.loadedTextureWidth("binoculars")
                      << "x" << overlay.loadedTextureHeight("binoculars")
                      << " binocChanged=" << bChanged
                      << " nightVisionDim=" << overlay.loadedTextureWidth("night_vision")
                      << "x" << overlay.loadedTextureHeight("night_vision")
                      << " thermalOpticsDim=" << overlay.loadedTextureWidth("thermal_optics")
                      << "x" << overlay.loadedTextureHeight("thermal_optics")
                      << " coverScentDim=" << overlay.loadedTextureWidth("cover_scent")
                      << "x" << overlay.loadedTextureHeight("cover_scent")
                      << " callBoxDim=" << overlay.loadedTextureWidth("call_box")
                      << "x" << overlay.loadedTextureHeight("call_box")
                      << " stasisEffectDim=" << overlay.loadedTextureWidth("stasis_effect")
                      << "x" << overlay.loadedTextureHeight("stasis_effect")
                      << " stasisRingDim=" << overlay.loadedTextureWidth("stasis_effect_ring")
                      << "x" << overlay.loadedTextureHeight("stasis_effect_ring") << "\n";
        }
    } else {
        // Without authentic fonts on disk, labelled quads skip cleanly (no invented font).
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, textOnly)) &&
                  overlay.lastTextGlyphQuadCount() == 0u &&
                  overlay.lastSubmittedQuadCount() == 0u &&
                  overlay.lastSkippedQuadCount() == 1u,
              "HudD3D11Overlay skips uncached text cleanly when no authentic TGA font is loaded");
    }

    // Verify buildHudOverlayDrawList normalizes uint8_t sprite/text RGBA colors
    // and forwards UV sub-rectangle fields (uvOffsetU / uvWidth).
    {
        pp::hud::HudFrameOutput tintFrame{};
        pp::hud::HudSpriteCommand sp{};
        sp.textureStem = "hud_compass";
        sp.rect = {10.0f, 12.0f, 100.0f, 20.0f};
        sp.tint = {255, 128, 0, 128};
        sp.uvOffsetU = 0.25f;
        sp.uvWidth = 0.5f;
        sp.layer = 1;
        tintFrame.mergedSprites.push_back(sp);

        pp::hud::HudTextCommand tx{};
        tx.id = "hud_time";
        tx.text = "01:23";
        tx.x = 20.0f;
        tx.y = 40.0f;
        tx.color = {255, 128, 64, 128};
        tx.layer = 2;
        tintFrame.mergedTexts.push_back(tx);

        const auto tintedList = pp::hud::buildHudOverlayDrawList(tintFrame, 1024.0f, 768.0f);
        check(tintedList.quads.size() == 2u,
              "buildHudOverlayDrawList emits sprite and text quads");
        const auto& spq = tintedList.quads[0];
        const auto& txq = tintedList.quads[1];
        check(std::fabs(spq.uvMinX - 0.25f) < 1e-5f &&
                  std::fabs(spq.uvMaxX - 0.75f) < 1e-5f,
              "buildHudOverlayDrawList forwards sprite uvOffsetU and uvWidth");
        check(spq.color.b < 0.01f && spq.color.a < 0.5f && spq.color.a > 0.35f,
              "buildHudOverlayDrawList normalizes sprite uint8_t tint RGBA");
        check(std::fabs(spq.spriteTint.r - 1.0f) < 1e-3f &&
                  std::fabs(spq.spriteTint.g - (128.0f / 255.0f)) < 1e-3f &&
                  std::fabs(spq.spriteTint.b) < 1e-3f &&
                  std::fabs(spq.spriteTint.a - (128.0f / 255.0f)) < 1e-3f,
              "buildHudOverlayDrawList preserves un-darkened spriteTint RGBA for textured SRVs");
        check(std::fabs(txq.color.r - 1.0f) < 1e-3f &&
                  std::fabs(txq.color.g - (128.0f / 255.0f)) < 1e-3f &&
                  std::fabs(txq.color.b - (64.0f / 255.0f)) < 1e-3f &&
                  std::fabs(txq.color.a - (128.0f / 255.0f)) < 1e-3f,
              "buildHudOverlayDrawList normalizes text uint8_t color RGBA");

        // Multi-line text quads must size width to max line length and height to line count.
        pp::hud::HudFrameOutput multiFrame{};
        pp::hud::HudTextCommand mtx{};
        mtx.id = "hud_callbox_text";
        mtx.text = "Line 1\r\nLongerLine";
        mtx.x = 12.0f;
        mtx.y = 24.0f;
        mtx.layer = 3;
        multiFrame.mergedTexts.push_back(mtx);
        pp::hud::HudOverlayBuildOptions bopts{};
        bopts.fallbackTextCharWidth = 8.0f;
        bopts.fallbackTextHeight = 14.0f;
        const auto multiList = pp::hud::buildHudOverlayDrawList(multiFrame, 1024.0f, 768.0f, false, 0.0f, nullptr, bopts);
        check(multiList.quads.size() == 1u &&
                  std::fabs(multiList.quads[0].width - 80.0f) < 1e-3f &&
                  std::fabs(multiList.quads[0].height - 28.0f) < 1e-3f,
              "buildHudOverlayDrawList sizes multi-line text quads by maxCols x lineCount");
    }

    // Verify scrolling quads with UVs outside [0, 1] (e.g. compass strip wrapping
    // across North 0/360 deg) switch to AddressMode::Wrap in their own draw batch.
    {
        pp::hud::HudOverlayDrawList wrapList{};
        wrapList.viewportWidth = 128.0f;
        wrapList.viewportHeight = 128.0f;
        pp::hud::HudOverlayQuad clampedQ{};
        clampedQ.ndcMinX = -0.5f;
        clampedQ.ndcMaxX = 0.0f;
        clampedQ.ndcMinY = -0.2f;
        clampedQ.ndcMaxY = 0.2f;
        clampedQ.uvMinX = 0.0f;
        clampedQ.uvMaxX = 1.0f;
        clampedQ.stem = "unregistered_clamp";
        clampedQ.category = pp::hud::HudOverlayCategory::Other;
        pp::TextureUploadPlan wrapPlan{};
        wrapPlan.width = 1u;
        wrapPlan.height = 1u;
        wrapPlan.levels.push_back({0u, 1u, 1u, 4u, 4u, {255u, 255u, 255u, 255u}});
        (void)overlay.registerTexturePlan("wrap_test_tex", wrapPlan);
        pp::hud::HudOverlayQuad wrapQ = clampedQ;
        wrapQ.ndcMinX = 0.0f;
        wrapQ.ndcMaxX = 0.5f;
        wrapQ.uvMinX = 0.75f;
        wrapQ.uvMaxX = 1.25f;
        wrapQ.stem = "wrap_test_tex";
        wrapQ.category = pp::hud::HudOverlayCategory::Compass;
        clampedQ.stem = "wrap_test_tex";
        wrapList.quads.push_back(clampedQ);
        wrapList.quads.push_back(wrapQ);
        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, wrapList)) &&
                  overlay.lastSubmittedQuadCount() == 2u &&
                  overlay.lastDrawCallCount() == 2u,
              "HudD3D11Overlay splits wrapping horizontal UVs into a separate Wrap-sampler batch");
    }

    context->ClearRenderTargetView(rtv.get(), clearBlack);
    check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, drawList)) &&
              overlay.lastSubmittedQuadCount() >= overlay.lastTextGlyphQuadCount(),
          "HudD3D11Overlay renders full drawList with bitmap text glyphs enabled");

    // Verify textured SRVs use spriteTint instead of dark untextured fallback color.
    if (stageTex) {
        pp::TextureUploadPlan whitePlan{};
        whitePlan.width = 1u;
        whitePlan.height = 1u;
        whitePlan.levels.push_back({0u, 1u, 1u, 4u, 4u, {255u, 255u, 255u, 255u}});
        check(SUCCEEDED(overlay.registerTexturePlan("scope_tint_test", whitePlan)),
              "HudD3D11Overlay registered white SRV for scope_tint_test");

        pp::hud::HudFrameOutput scopeFrame{};
        pp::hud::HudSpriteCommand scopeSp{};
        scopeSp.textureStem = "scope_tint_test";
        scopeSp.rect = {0.0f, 0.0f, 128.0f, 128.0f};
        scopeSp.tint = {255u, 255u, 255u, 255u};
        scopeFrame.mergedSprites.push_back(scopeSp);
        const auto scopeList = pp::hud::buildHudOverlayDrawList(scopeFrame, 128.0f, 128.0f);

        context->ClearRenderTargetView(rtv.get(), clearBlack);
        check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, scopeList)) &&
                  overlay.lastTexturedQuadCount() == 1u,
              "HudD3D11Overlay draws cached scope_tint_test SRV");
        context->CopyResource(stageTex.get(), rtTex.get());
        D3D11_MAPPED_SUBRESOURCE sm{};
        if (SUCCEEDED(context->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &sm))) {
            const auto* px = static_cast<const std::uint8_t*>(sm.pData) + 64u * sm.RowPitch + 64u * 4u;
            const bool brightWhite = (px[0] > 240u && px[1] > 240u && px[2] > 240u);
            context->Unmap(stageTex.get(), 0u);
            check(brightWhite,
                  "textured Optics/scope SRV renders at full brightness using spriteTint");
        }
    }

    overlay.setRenderTextGlyphs(false);
    overlay.setSkipUntexturedTextQuads(false);

    overlay.clearTextureCache();
    check(overlay.loadedTextureCount() == 0u,
          "HudD3D11Overlay clearTextureCache empties cached SRVs");

    // Authentic UI rule: when real textures are absent from textureCache_,
    // HudD3D11Overlay skips crosshair, radar, and icon sprites instead of
    // synthesizing fake programmer fallback shapes.
    if (stageTex) {
        // 1. Reticle without texture is skipped (stays black).
        {
            pp::hud::HudFrameOutput retFrame{};
            pp::hud::HudSpriteCommand retSp{};
            retSp.textureStem = "crosshair_reticle_cross";
            retSp.rect = {0.0f, 0.0f, 64.0f, 64.0f};
            retSp.tint = {255u, 255u, 255u, 255u};
            retFrame.mergedSprites.push_back(retSp);
            const auto retList = pp::hud::buildHudOverlayDrawList(retFrame, 128.0f, 128.0f);

            context->ClearRenderTargetView(rtv.get(), clearBlack);
            check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, retList)) &&
                      overlay.lastSubmittedQuadCount() == 0u &&
                      overlay.lastSkippedQuadCount() == 1u,
                  "HudD3D11Overlay skips uncached crosshair instead of drawing fake fallback");
        }

        // 2. Radar stack without textures is skipped.
        {
            pp::hud::HudFrameOutput radFrame{};
            for (const char* stem : {"tsu", "tsu_map", "tsu_compass", "tsu_beam"}) {
                pp::hud::HudSpriteCommand sp{};
                sp.textureStem = stem;
                sp.rect = {0.0f, 0.0f, 128.0f, 128.0f};
                sp.tint = {255u, 255u, 255u, 255u};
                if (std::string(stem) == "tsu_beam") {
                    sp.blend = pp::hud::CrosshairBlendMode::Additive;
                }
                radFrame.mergedSprites.push_back(sp);
            }
            const auto radList = pp::hud::buildHudOverlayDrawList(radFrame, 128.0f, 128.0f);

            context->ClearRenderTargetView(rtv.get(), clearBlack);
            check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, radList)) &&
                      overlay.lastSubmittedQuadCount() == 0u &&
                      overlay.lastSkippedQuadCount() == 4u,
                  "HudD3D11Overlay skips uncached radar disc stack instead of drawing fake fallback");
        }

        // 3. Health & ammo icons without textures are skipped.
        {
            pp::hud::HudFrameOutput icoFrame{};
            pp::hud::HudSpriteCommand hp{};
            hp.textureStem = "hud_icon_health";
            hp.rect = {0.0f, 0.0f, 32.0f, 32.0f};
            hp.tint = {255u, 255u, 255u, 255u};
            pp::hud::HudSpriteCommand ammo{};
            ammo.textureStem = "hud_icon_bullet";
            ammo.rect = {40.0f, 0.0f, 32.0f, 32.0f};
            ammo.tint = {255u, 255u, 255u, 255u};
            icoFrame.mergedSprites.push_back(hp);
            icoFrame.mergedSprites.push_back(ammo);
            const auto icoList = pp::hud::buildHudOverlayDrawList(icoFrame, 128.0f, 128.0f);

            context->ClearRenderTargetView(rtv.get(), clearBlack);
            check(SUCCEEDED(overlay.draw(renderer, rtv.get(), 128.0f, 128.0f, icoList)) &&
                      overlay.lastSubmittedQuadCount() == 0u &&
                      overlay.lastSkippedQuadCount() == 2u,
                  "HudD3D11Overlay skips uncached health and ammo icons instead of drawing fake fallbacks");
        }
    }
}
#endif

void testAudioHudGameLoopHook() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100u);
    AudioHudHookConfig cfg{};
    cfg.live.viewportWidth = 800.0f;
    cfg.live.viewportHeight = 600.0f;
    cfg.live.useWasapiIfAvailable = false;
    cfg.live.enableAmbientLoop = true;
    cfg.live.enableWeatherAudio = true;
    cfg.autoLoadCorpus = false;
    cfg.autoStartOutput = false;
    cfg.enableHudOverlayD3D11 = true;
    cfg.renderTextGlyphs = true;
    cfg.skipUntexturedTextQuads = true;
    cfg.defaultWeatherElement = "WeatherElementRain";
    cfg.defaultWeatherIntensity = 0.6f;

    AudioHudGameLoopHook hook(mixer, cfg);

    // Load minimal synthetic clips for weapon, footsteps, dino vocal, weather loop & thunder.
    auto& sr = hook.integration().session().sound();
    sr.bank().addClip(makeConstClip("ws-rifle-fire", 22050, 256, 12000));
    sr.bank().addClip(makeConstClip("ws-rifle-load", 22050, 256, 8000));
    sr.bank().addClip(makeConstClip("ws-railgun-loop", 22050, 256, 6000));
    sr.bank().addClip(makeConstClip("footstep_dirt_01", 22050, 256, 9000));
    sr.bank().addClip(makeConstClip("footstep-water01", 22050, 256, 9500));
    sr.bank().addClip(makeConstClip("player-pain01", 22050, 256, 10000));
    sr.bank().addClip(makeConstClip("As-TRex-roar", 22050, 256, 11000));
    sr.bank().addClip(makeConstClip("rain_loop", 22050, 256, 7000));
    sr.bank().addClip(makeConstClip("thunder_01", 22050, 256, 14000));
    sr.populateDefaultCues();
    bindWeaponSoundCues(sr.cues(), sr.bank());
    bindPlayerSoundCues(sr.cues(), sr.bank());

    WeatherAudioConfig wcfg{};
    WeatherElementAudio rain{};
    rain.name = "WeatherElementRain";
    rain.loopSoundRef = "Ambient:rain_loop";
    rain.loopSoundStem = "rain_loop";
    rain.loopMinVolumeMb = -1200;
    rain.minElements = 0;
    rain.maxElements = 100;
    rain.hasThunder = true;
    wcfg.elements.push_back(rain);
    WeatherThunderEntry thunderEntry{};
    thunderEntry.key = "thunder01";
    thunderEntry.minPrecip = 0.0f;
    thunderEntry.maxPrecip = 1.0f;
    thunderEntry.soundRef = "Weather:thunder_01";
    thunderEntry.soundStem = "thunder_01";
    wcfg.thunder.push_back(thunderEntry);
    sr.weather().setConfig(wcfg);

    // Exercise IGameLoopHooks registration directly via GameLoopHookRegistry.
    pp::GameLoopHookRegistry registry{};
    registry.audioHud = &hook;

    pp::GameLoopFrameContext initCtx{};
    initCtx.viewportWidth = 1024u;
    initCtx.viewportHeight = 768u;
    initCtx.phase = pp::GameLoopPhase::Playing;

    check(!hook.isInitialized() && hook.framesStepped() == 0u,
          "AudioHudGameLoopHook starts uninitialized with zero frames stepped");
    hook.setUseWasapiIfAvailable(false);
    hook.setSkipUntexturedTextQuads(true);
    hook.setRenderTextGlyphs(true);
    check(!hook.integration().config().useWasapiIfAvailable &&
              hook.hookConfig().skipUntexturedTextQuads &&
              hook.hookConfig().renderTextGlyphs,
          "AudioHudGameLoopHook drop-in compatibility setters update hook and live config");

    hook.setSuppressOverlay(true);
    check(hook.isOverlaySuppressed(),
          "AudioHudGameLoopHook::setSuppressOverlay toggles suppression");
    hook.setSuppressOverlay(false);
    check(!hook.isOverlaySuppressed(),
          "AudioHudGameLoopHook::setSuppressOverlay clears suppression");

    hook.setBinocularsActive(true);
    hook.setNightVisionActive(true);
    hook.setScopeActive(true);
    check(hook.binocularsActive() && hook.nightVisionActive() && hook.scopeActive(),
          "AudioHudGameLoopHook optics setters update frame inputs");
    hook.clearOpticsState();
    check(!hook.binocularsActive() && !hook.nightVisionActive() && !hook.scopeActive(),
          "AudioHudGameLoopHook::clearOpticsState clears all optics flags");

    hook.setActiveWeaponDisplay("SHOTGUN", pp::hud::HudAmmoIcon::Shell);
    check(hook.activeWeaponLabel() == "SHOTGUN" &&
              hook.activeAmmoIcon() == pp::hud::HudAmmoIcon::Shell,
          "AudioHudGameLoopHook::setActiveWeaponDisplay updates label and icon");

    check(hook.overlayDrawsSubmitted() == hook.overlayDrawSuccesses() &&
              hook.overlayQuadsEmitted() == 0u &&
              hook.audioCuesDispatched() == 0u &&
              hook.loadedHudTextures() == 0u &&
              &hook.lastResult() == &hook.lastFrameResult(),
          "AudioHudGameLoopHook telemetry and result aliases match");

    check(registry.forEachWhileTrue([&](pp::IGameLoopHooks& h) { return h.onInit(initCtx); }),
          "AudioHudGameLoopHook::onInit succeeds through GameLoopHookRegistry");
    check(hook.isInitialized(),
          "AudioHudGameLoopHook::isInitialized is true after onInit");
    check(near(hook.integration().config().viewportWidth, 1024.0f) &&
              near(hook.integration().config().viewportHeight, 768.0f),
          "AudioHudGameLoopHook::onInit syncs viewport dimensions");

    registry.forEach([](pp::IGameLoopHooks& h) { h.onResize(1280u, 720u); });
    check(near(hook.integration().config().viewportWidth, 1280.0f) &&
              near(hook.integration().config().viewportHeight, 720.0f),
          "AudioHudGameLoopHook::onResize updates viewport dimensions");

    // Set rich HUD inputs (callbox + optics + thunder trigger).
    LiveAudioHudFrameInputs inputs{};
    inputs.callboxActive = true;
    inputs.callboxText = "TREX CALL";
    inputs.weaponName = "rifle";
    inputs.scopeActive = true;
    inputs.thunderTrigger = true;
    hook.setFrameInputs(inputs);

    // Build a realistic FieldTickResult with weapon fire, reload, footstep, and dino vocal cues.
    pp::FieldTickResult tick{};
    tick.walk.cameraPose.eye = {10.0f, 1.7f, 20.0f};
    tick.walk.footPosition = {10.0f, 0.0f, 20.0f};
    tick.ammoInMagazine = 4u;
    tick.magazineCapacity = 5u;
    tick.reserveAmmo = 20u;
    tick.sim.playerHealth = 85.0f;
    tick.sim.hurtFlash.active = true;
    tick.sim.hurtFlash.alpha = 0.55f;

    pp::FieldAudioCueEvent fireCue{};
    fireCue.soundGroup = "WeaponSounds";
    fireCue.soundName = "ws-rifle-fire";
    tick.sim.audioCues.push_back(fireCue);

    pp::FieldAudioCueEvent reloadCue{};
    reloadCue.soundGroup = "WeaponSounds";
    reloadCue.soundName = "ws-rifle-load";
    tick.sim.audioCues.push_back(reloadCue);

    pp::FieldAudioCueEvent stepCue{};
    stepCue.soundGroup = "PlayerSounds";
    stepCue.soundSlot = 0u;
    stepCue.soundName = "footstep_dirt_01";
    tick.sim.audioCues.push_back(stepCue);

    pp::FieldAudioCueEvent dinoCue{};
    dinoCue.soundGroup = "DinoSounds";
    dinoCue.soundName = "As-TRex-roar";
    dinoCue.position = {12.0f, 1.7f, 25.0f};
    tick.sim.audioCues.push_back(dinoCue);

    // Real FieldSession::step() emits wildlife calls with null soundGroup/soundName.
    pp::FieldAudioCueEvent unnamedDinoCall{};
    unnamedDinoCall.actorId = 42u;
    unnamedDinoCall.animalIndex = 1u;
    unnamedDinoCall.position = {-8.0f, 1.5f, 18.0f};
    unnamedDinoCall.pitchScale = 1.05f;
    tick.sim.audioCues.push_back(unnamedDinoCall);

    // Real FieldSession::step() emits raw WAV stem names for weapon loops.
    pp::FieldAudioCueEvent railLoopStart{};
    railLoopStart.soundGroup = "WeaponSounds";
    railLoopStart.soundName = "ws-railgun-loop";
    railLoopStart.looping = true;
    tick.sim.audioCues.push_back(railLoopStart);

    // Unnamed dinosaur splash footstep should route to water, not dirt.
    pp::FieldAudioCueEvent dinoSplash{};
    dinoSplash.soundGroup = "DinoSplashSounds";
    dinoSplash.position = {6.0f, 0.0f, 14.0f};
    tick.sim.audioCues.push_back(dinoSplash);

    // Player hurt cue emitted on the same tick as hurtFlash/playerDamageTaken
    // must not double-play pain audio (applyPlayerProjectileHit already played it).
    pp::FieldAudioCueEvent playerHurt{};
    playerHurt.soundGroup = "PlayerSounds";
    playerHurt.soundSlot = 11u; // PlayerSoundSlot::Pain1
    tick.sim.playerDamageTaken = 100.0f;
    tick.sim.audioCues.push_back(playerHurt);

    pp::GameLoopFrameContext stepCtx = initCtx;
    stepCtx.viewportWidth = 1280u;
    stepCtx.viewportHeight = 720u;
    stepCtx.simDtSeconds = 1.0 / 60.0;
    stepCtx.lastTick = &tick;

    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(stepCtx); });
    check(hook.hasLastFrameResult() && hook.framesStepped() == 1u,
          "AudioHudGameLoopHook::onAfterStep produces a frame result and increments framesStepped");
    const auto& frame = hook.lastFrameResult();
    check(frame.fieldSoundEvents.size() == 7u,
          "AudioHudGameLoopHook dispatches weapon fire/reload, footstep, named dino vocal, unnamed FieldSession dino call, raw weapon loop stem, and dino splash cues");
    check(mixer.activeStemCount("player-pain01") == 1u,
          "Player hurt cue emitted with hurtFlash/playerDamageTaken is not double-dispatched");
    check(frame.fieldSoundEvents[5].stem == "ws-railgun-loop" &&
              mixer.activeStemCount("ws-railgun-loop") == 1u,
          "Raw weapon loop WAV stem plays directly instead of falling back to WeaponFire");
    check(frame.fieldSoundEvents[6].stem == "footstep-water01",
          "Unnamed DinoSplashSounds cue routes to water footstep stem instead of dirt");
    check(frame.weatherLoopActive,
          "AudioHudGameLoopHook starts default weather loop when frame weatherElement is empty");
    check(near(sr.weather().effectiveLoopGain(), computeWeatherLoopGain(rain, 60.0f), 1e-3f),
          "Normalized weatherIntensity (0.6) scales against maxElements (100) for audible weather loop gain");
    check(frame.thunderPlayed,
          "AudioHudGameLoopHook triggers thunder audio event");

    // Mix audio frames and confirm real non-silent output through the backend.
    std::vector<float> stereo(512u * 2u, 0.0f);
    mixer.mixFloat(512u, stereo);
    float peak = 0.0f;
    for (float s : stereo) {
        const float a = std::fabs(s);
        if (a > peak) peak = a;
    }
    check(peak > 0.01f,
          "AudioHudGameLoopHook produces audible non-silent mixed PCM output");

    // Verify HUD overlay draw list includes reticle/optics, ammo, compass, callbox, hurt flash, and text.
    check(frame.overlay.reticleVisible || frame.overlay.opticsActive,
          "AudioHudGameLoopHook overlay includes reticle or optics quads");
    check(frame.overlay.ammoQuadCount > 0u,
          "AudioHudGameLoopHook overlay includes ammo counter quads");
    check(frame.overlay.compassQuadCount > 0u,
          "AudioHudGameLoopHook overlay includes compass quads");
    check(frame.overlay.callBoxActive,
          "AudioHudGameLoopHook overlay includes callbox");
    check(frame.overlay.hurtFlashActive,
          "AudioHudGameLoopHook overlay includes hurt flash");
    check(frame.overlay.textQuadCount > 0u,
          "AudioHudGameLoopHook overlay includes HUD text quads");

    // Verify matching stopLoop terminates the exact raw WAV stem voice,
    // a consecutive hit while hurtFlash is still active triggers pain audio
    // (still deduplicating the same-tick PlayerSounds slot 11 cue), and
    // ambient bus volume scales live weather loop gain.
    pp::FieldTickResult stopTick = tick;
    stopTick.sim.audioCues.clear();
    pp::FieldAudioCueEvent railLoopStop{};
    railLoopStop.soundGroup = "WeaponSounds";
    railLoopStop.soundName = "ws-railgun-loop";
    railLoopStop.stopLoop = true;
    stopTick.sim.audioCues.push_back(railLoopStop);
    pp::FieldAudioCueEvent hurtCue2{};
    hurtCue2.soundGroup = "PlayerSounds";
    hurtCue2.soundSlot = 11u;
    stopTick.sim.audioCues.push_back(hurtCue2);
    stopTick.sim.hurtFlash.active = true;
    stopTick.sim.playerDamageTaken = 20.0f;
    stopTick.sim.playerHealth = 80.0f;
    sr.buses().setBusGain(AudioBus::Ambient, 0.5f);
    pp::GameLoopFrameContext stopCtx = stepCtx;
    stopCtx.lastTick = &stopTick;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(stopCtx); });
    check(hook.lastFrameResult().stoppedLoopCount == 1u &&
              mixer.activeStemCount("ws-railgun-loop") == 0u,
          "Raw weapon loop stopLoop stops the matching active stem voice");
    check(mixer.activeStemCount("player-pain01") == 2u,
          "Consecutive hit while hurtFlash is active triggers pain audio without duplicating same-tick PlayerSounds cue");
    check(near(sr.weather().effectiveLoopGain(), computeWeatherLoopGain(rain, 60.0f) * 0.5f, 1e-3f),
          "Live weather loop respects SoundRuntime ambient bus volume scale");

    // Live FieldRuntime cues must respect AudioBus::Sfx scaling and soundEnabled=false.
    sr.buses().setBusGain(AudioBus::Sfx, 0.5f);
    pp::FieldTickResult sfxTick = tick;
    sfxTick.sim.audioCues.clear();
    pp::FieldAudioCueEvent scaledShot{};
    scaledShot.soundGroup = "WeaponSounds";
    scaledShot.soundName = "ws-rifle";
    sfxTick.sim.audioCues.push_back(scaledShot);
    pp::GameLoopFrameContext sfxCtx = stepCtx;
    sfxCtx.lastTick = &sfxTick;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(sfxCtx); });
    check(!hook.lastFrameResult().fieldSoundEvents.empty() &&
              near(mixer.voiceGain(hook.lastFrameResult().fieldSoundEvents[0].handle), 0.5f, 1e-3f),
          "Live FieldRuntime weapon cue respects SoundRuntime SFX bus gain scale");

    sr.setSoundEnabled(false);
    const std::size_t voicesBeforeMute = hook.lastFrameResult().fieldSoundEvents.size();
    const bool weatherActiveBeforeMute = hook.lastFrameResult().weatherLoopActive;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(sfxCtx); });
    check(voicesBeforeMute == 1u && hook.lastFrameResult().fieldSoundEvents.empty(),
          "Live FieldRuntime cues are suppressed when SoundRuntime soundEnabled is false");
    check(weatherActiveBeforeMute && !hook.lastFrameResult().weatherLoopActive,
          "Live weather loop stops when SoundRuntime soundEnabled becomes false");
    sr.setSoundEnabled(true);
    sr.buses().setBusGain(AudioBus::Sfx, 1.0f);

    // Step one active Playing frame after unmuting so looping weather + SFX voices
    // are active before testing zero-step, pause, and resume behavior.
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(sfxCtx); });

    // Sub-step (0 sim steps at >60 FPS) and paused frames must NOT replay the
    // previous tick's one-shot weapon/footstep/hurt/thunder cues.
    const std::uint64_t cuesBeforeIdle = hook.integration().stats().fieldAudioCuesDispatched;
    const std::uint64_t framesBeforeIdle = hook.integration().stats().framesProcessed;
    pp::GameLoopFrameContext substepIdleCtx = sfxCtx;
    substepIdleCtx.simStepsThisFrame = 0u;
    substepIdleCtx.simDtSeconds = 0.0;
    substepIdleCtx.rawDtSeconds = 1.0 / 120.0;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(substepIdleCtx); });
    check(hook.integration().stats().fieldAudioCuesDispatched == cuesBeforeIdle &&
              hook.integration().stats().framesProcessed == framesBeforeIdle,
          "Sub-step frame with zero sim steps does not replay stale FieldTick audio cues");

    pp::GameLoopFrameContext pausedCtx = substepIdleCtx;
    pausedCtx.phase = pp::GameLoopPhase::Paused;
    pausedCtx.paused = true;
    const std::size_t activeVoicesBeforePause = mixer.activeVoiceCount();
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(pausedCtx); });
    const auto pausedSnaps = mixer.activeVoiceSnapshots();
    bool allPaused = !pausedSnaps.empty();
    for (const auto& vs : pausedSnaps) {
        if (!vs.paused) {
            allPaused = false;
        }
    }
    std::vector<float> pausedMix(256u * 2u, 0.0f);
    mixer.mixFloat(256u, pausedMix);
    float pausedPeak = 0.0f;
    for (float s : pausedMix) {
        const float a = std::fabs(s);
        if (a > pausedPeak) pausedPeak = a;
    }
    check(hook.integration().stats().fieldAudioCuesDispatched == cuesBeforeIdle &&
              hook.integration().stats().framesProcessed == framesBeforeIdle &&
              hook.hasLastFrameResult(),
          "Paused frame does not replay stale FieldTick audio cues while keeping HUD frame state");
    check(activeVoicesBeforePause > 0u && allPaused && pausedPeak == 0.0f,
          "Paused frame pauses active audio voices and outputs silence");

    pp::GameLoopFrameContext resumeCtx = sfxCtx;
    resumeCtx.phase = pp::GameLoopPhase::Playing;
    resumeCtx.paused = false;
    resumeCtx.simStepsThisFrame = 1u;
    resumeCtx.simDtSeconds = 1.0 / 60.0;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(resumeCtx); });
    const auto resumedSnaps = mixer.activeVoiceSnapshots();
    bool anyPausedAfterResume = false;
    for (const auto& vs : resumedSnaps) {
        if (vs.paused) {
            anyPausedAfterResume = true;
        }
    }
    check(!resumedSnaps.empty() && !anyPausedAfterResume,
          "Resuming from pause unpauses active audio voices");

    pp::GameLoopFrameContext summaryCtx = resumeCtx;
    summaryCtx.phase = pp::GameLoopPhase::Summary;
    summaryCtx.paused = false;
    summaryCtx.simStepsThisFrame = 0u;
    summaryCtx.simDtSeconds = 0.0;
    const std::uint64_t framesBeforeSummary = hook.integration().stats().framesProcessed;
    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(summaryCtx); });
    const auto summarySnaps = mixer.activeVoiceSnapshots();
    bool summaryAllPaused = !summarySnaps.empty();
    for (const auto& vs : summarySnaps) {
        if (!vs.paused) {
            summaryAllPaused = false;
        }
    }
    std::vector<float> summaryMix(128u * 2u, 0.0f);
    mixer.mixFloat(128u, summaryMix);
    float summaryPeak = 0.0f;
    for (float s : summaryMix) {
        const float a = std::fabs(s);
        if (a > summaryPeak) summaryPeak = a;
    }
    check(summaryAllPaused && summaryPeak == 0.0f &&
              hook.integration().stats().framesProcessed == framesBeforeSummary,
          "Summary phase pauses active audio voices and outputs silence without replaying cues");

    registry.forEach([&](pp::IGameLoopHooks& h) { h.onAfterStep(resumeCtx); });
    const auto postSummarySnaps = mixer.activeVoiceSnapshots();
    bool anyPausedAfterSummaryResume = false;
    for (const auto& vs : postSummarySnaps) {
        if (vs.paused) {
            anyPausedAfterSummaryResume = true;
        }
    }
    check(!postSummarySnaps.empty() && !anyPausedAfterSummaryResume,
          "Returning to Playing from Summary unpauses active audio voices");

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::d3d11::ProductionD3D11Submitter submitter;
    pp::d3d11::ComRef<ID3D11Device> warpDevice;
    pp::d3d11::ComRef<ID3D11DeviceContext> warpContext;
    D3D_FEATURE_LEVEL warpLevel = D3D_FEATURE_LEVEL_9_1;
    const HRESULT warpHr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0u, nullptr, 0u,
        D3D11_SDK_VERSION, warpDevice.put(), &warpLevel, warpContext.put());
    if (SUCCEEDED(warpHr) && warpDevice && warpContext &&
        SUCCEEDED(submitter.initialize(warpDevice.get(), warpContext.get()))) {
        ID3D11Device* device = warpDevice.get();
        D3D11_TEXTURE2D_DESC rtDesc{};
        rtDesc.Width = 256u;
        rtDesc.Height = 256u;
        rtDesc.MipLevels = 1u;
        rtDesc.ArraySize = 1u;
        rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtDesc.SampleDesc.Count = 1u;
        rtDesc.Usage = D3D11_USAGE_DEFAULT;
        rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

        pp::d3d11::ComRef<ID3D11Texture2D> rtTex;
        pp::d3d11::ComRef<ID3D11RenderTargetView> rtv;
        if (device &&
            SUCCEEDED(device->CreateTexture2D(&rtDesc, nullptr, rtTex.put())) &&
            SUCCEEDED(device->CreateRenderTargetView(rtTex.get(), nullptr, rtv.put()))) {
            const float clearBg[4] = {32.0f / 255.0f, 64.0f / 255.0f, 96.0f / 255.0f, 1.0f};
            warpContext->ClearRenderTargetView(rtv.get(), clearBg);

            pp::GameLoopFrameContext renderCtx = stepCtx;
            renderCtx.viewportWidth = 256u;
            renderCtx.viewportHeight = 256u;
            renderCtx.d3dDevice = device;
            renderCtx.d3dContext = warpContext.get();
            renderCtx.backBufferRtv = rtv.get();
            renderCtx.rendererSubmitter = &submitter;

            std::error_code hookFsEc;
            const std::filesystem::path hookHome("H:\\PP-playtest-unified\\Home");
            const std::filesystem::path hookUprez("H:\\PP-lanes\\textures\\topaz-out-clint\\embedded");
            const bool hasHookHome = std::filesystem::is_directory(hookHome / "2d art" / "Interface" / "fonts", hookFsEc);
            const bool hasHookUprez = std::filesystem::is_directory(hookUprez, hookFsEc);
            if (hasHookHome) {
                hook.setAuthenticAssetRoots(
                    hookHome,
                    hasHookUprez ? hookUprez : std::filesystem::path{});
            }

            registry.forEach([&](pp::IGameLoopHooks& h) { h.onRenderOverlay(renderCtx); });
            check(hook.isOverlayInitialized(),
                  "AudioHudGameLoopHook lazily initializes HudD3D11Overlay");
            check(hook.overlay().renderTextGlyphs(),
                  "AudioHudGameLoopHook enables text glyph rendering by default");
            check(!hook.overlay().textBackdrop(),
                  "AudioHudGameLoopHook disables dark text backdrop pills by default");
            if (hasHookHome) {
                check(hook.overlay().hasFontAtlas(),
                      "AudioHudGameLoopHook loads authentic Interface/fonts TGA bitmap font");
                check(hook.overlay().loadedFontName() == "f_info_14.tga",
                      "AudioHudGameLoopHook selects f_info_14.tga as active HUD font");
                check(hook.overlayDrawSuccesses() == 1u && hook.lastOverlaySubmittedQuads() > 0u,
                      "AudioHudGameLoopHook::onRenderOverlay draws authentic HUD onto live back-buffer RTV");
                check(hook.lastOverlayGlyphQuads() > 0u,
                      "AudioHudGameLoopHook::onRenderOverlay submits authentic TGA font glyph quads");
                if (hasHookUprez) {
                    check(hook.overlay().loadedTextureWidth("tsu") > 256u &&
                              hook.overlay().loadedTextureHeight("tsu") > 256u,
                          "AudioHudGameLoopHook loads full-res Topaz TSU radar PNG");
                }
            } else {
                check(!hook.overlay().hasFontAtlas(),
                      "AudioHudGameLoopHook has no fake generated font when authentic TGA fonts are absent");
            }

            // Read back the RTV to confirm HUD quads and glyphs actually change
            // pixels over a non-black (32, 64, 96) background.
            D3D11_TEXTURE2D_DESC stageDesc = rtDesc;
            stageDesc.Usage = D3D11_USAGE_STAGING;
            stageDesc.BindFlags = 0u;
            stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            pp::d3d11::ComRef<ID3D11Texture2D> stageTex;
            if (SUCCEEDED(device->CreateTexture2D(&stageDesc, nullptr, stageTex.put()))) {
                warpContext->CopyResource(stageTex.get(), rtTex.get());
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (SUCCEEDED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                    std::size_t changedPixels = 0u;
                    const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
                    for (std::uint32_t y = 0u; y < 256u; ++y) {
                        const auto* row = base + y * mapped.RowPitch;
                        for (std::uint32_t x = 0u; x < 256u; ++x) {
                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                            if (dr > 1 || dg > 1 || db > 1) {
                                ++changedPixels;
                            }
                        }
                    }
                    warpContext->Unmap(stageTex.get(), 0u);
                    if (hook.overlay().hasFontAtlas()) {
                        std::cout << "HOOK_OVERLAY_PIXEL_CHECK font=" << hook.overlay().loadedFontName()
                                  << " tsuDim=" << hook.overlay().loadedTextureWidth("tsu")
                                  << "x" << hook.overlay().loadedTextureHeight("tsu")
                                  << " changedPixels=" << changedPixels
                                  << " glyphQuads=" << hook.lastOverlayGlyphQuads()
                                  << " submittedQuads=" << hook.lastOverlaySubmittedQuads()
                                  << "\n";
                        check(changedPixels > 1000u,
                              "AudioHudGameLoopHook::onRenderOverlay changes visible pixels over known background");
                    }
                }

                // Second pass: fresh AudioHudGameLoopHook with no hurtFlash or
                // nightVision wash so we prove authentic HUD sprites
                // (radar/compass/crosshair/bars) and TGA text glyphs paint
                // visibly while leaving the scene background untouched elsewhere.
                SoftwareAudioMixer cleanMixer(44100u);
                AudioHudGameLoopHook cleanHook(cleanMixer, cfg);
                if (hasHookHome) {
                    cleanHook.setAuthenticAssetRoots(
                        hookHome,
                        hasHookUprez ? hookUprez : std::filesystem::path{});
                }
                pp::FieldTickResult cleanTick = tick;
                cleanTick.sim.hurtFlash.active = false;
                cleanTick.sim.hurtFlash.alpha = 0.0f;
                cleanTick.sim.playerDamageTaken = 0.0f;
                cleanTick.sim.audioCues.clear();
                pp::GameLoopFrameContext cleanInitCtx = initCtx;
                cleanInitCtx.d3dDevice = nullptr;
                cleanHook.onInit(cleanInitCtx);
                pp::GameLoopFrameContext cleanStepCtx = stepCtx;
                cleanStepCtx.lastTick = &cleanTick;
                cleanStepCtx.simDtSeconds = 1.0 / 60.0;
                cleanStepCtx.simStepsThisFrame = 1u;
                cleanHook.onAfterStep(cleanStepCtx);
                check(!cleanHook.lastFrameResult().overlay.hurtFlashActive &&
                          !cleanHook.lastFrameResult().overlay.nightVisionActive,
                      "Clean AudioHudGameLoopHook pass has no hurtFlash or nightVision wash");
                warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                cleanHook.onRenderOverlay(renderCtx);
                warpContext->CopyResource(stageTex.get(), rtTex.get());
                D3D11_MAPPED_SUBRESOURCE cleanMapped{};
                if (SUCCEEDED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &cleanMapped))) {
                    std::size_t cleanChangedPixels = 0u;
                    std::size_t cleanUnchangedBg = 0u;
                    const auto* base = static_cast<const std::uint8_t*>(cleanMapped.pData);
                    for (std::uint32_t y = 0u; y < 256u; ++y) {
                        const auto* row = base + y * cleanMapped.RowPitch;
                        for (std::uint32_t x = 0u; x < 256u; ++x) {
                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                            if (dr > 1 || dg > 1 || db > 1) {
                                ++cleanChangedPixels;
                            } else {
                                ++cleanUnchangedBg;
                            }
                        }
                    }
                    warpContext->Unmap(stageTex.get(), 0u);
                    if (cleanHook.overlay().hasFontAtlas()) {
                        std::cout << "HOOK_OVERLAY_CLEAN_PIXEL_CHECK font=" << cleanHook.overlay().loadedFontName()
                                  << " changedPixels=" << cleanChangedPixels
                                  << " unchangedBg=" << cleanUnchangedBg
                                  << " glyphQuads=" << cleanHook.lastOverlayGlyphQuads()
                                  << " submittedQuads=" << cleanHook.lastOverlaySubmittedQuads()
                                  << "\n";
                        check(cleanChangedPixels > 2000u,
                              "Clean AudioHudGameLoopHook::onRenderOverlay draws visible HUD sprites/text without washes");
                        check(cleanUnchangedBg > 10000u,
                              "Clean AudioHudGameLoopHook::onRenderOverlay leaves background untouched outside HUD");
                    }
                }
                // Regression: CallBoxState::buildLayout must emit authentic
                // hud_bar_solid_empty / hud_bar_solid_full stems (not missing
                // hud_bar_back / hud_bar_fill) so HudD3D11Overlay renders them
                // instead of silently skipping them.
                {
                    pp::hud::CallBoxState cb;
                    cb.setTargets({{"raptor", "As-Raptor-roar", pp::hud::kCallBoxDefaultRangeMeters, false}});
                    cb.equip();
                    cb.triggerCall();
                    cb.update(0.25);
                    pp::hud::HudConfig cbCfg{};
                    cbCfg.viewportWidth = 256.0f;
                    cbCfg.viewportHeight = 256.0f;
                    cbCfg.clHud = true;
                    const pp::hud::HudScreenAnchors cbAnchors =
                        pp::hud::computeHudScreenAnchors(256.0f, 256.0f);
                    const pp::hud::CallBoxLayout cbLayout = cb.buildLayout(cbCfg, cbAnchors);
                    bool sawSolidEmpty = false;
                    bool sawSolidFull = false;
                    for (const auto& sp : cbLayout.sprites) {
                        if (sp.id == "callbox_panel_bg" &&
                            sp.textureStem == "hud_bar_solid_empty") {
                            sawSolidEmpty = true;
                        }
                        if (sp.id == "callbox_progress" &&
                            sp.textureStem == "hud_bar_solid_full") {
                            sawSolidFull = true;
                        }
                    }
                    check(sawSolidEmpty && sawSolidFull,
                          "CallBoxState::buildLayout uses authentic hud_bar_solid_empty/full stems");

                    if (cleanHook.overlay().hasTexture("hud_bar_solid_empty") &&
                        cleanHook.overlay().hasTexture("hud_bar_solid_full")) {
                        pp::hud::HudFrameOutput cbFrame{};
                        cbFrame.mergedSprites = cbLayout.sprites;
                        cbFrame.mergedTexts = cbLayout.texts;
                        const pp::hud::HudOverlayDrawList cbDrawList =
                            pp::hud::buildHudOverlayDrawList(cbFrame, 256.0f, 256.0f);
                        warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                        const HRESULT cbHr =
                            cleanHook.overlay().draw(submitter, rtv.get(), 256.0f, 256.0f, cbDrawList);
                        check(SUCCEEDED(cbHr) && cleanHook.overlay().lastTexturedQuadCount() >= 2u,
                              "Callbox authentic bar sprites render without being skipped");
                        check(cleanHook.overlay().lastSkippedQuadCount() == 0u,
                              "Callbox overlay skips zero quads when authentic assets are loaded");

                        warpContext->CopyResource(stageTex.get(), rtTex.get());
                        D3D11_MAPPED_SUBRESOURCE cbMapped{};
                        if (SUCCEEDED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &cbMapped))) {
                            std::size_t cbChangedPixels = 0u;
                            const auto* base = static_cast<const std::uint8_t*>(cbMapped.pData);
                            for (std::uint32_t y = 176u; y < 196u; ++y) {
                                const auto* row = base + y * cbMapped.RowPitch;
                                for (std::uint32_t x = 0u; x < 200u; ++x) {
                                    const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                    const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                    const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                    if (dr > 1 || dg > 1 || db > 1) {
                                        ++cbChangedPixels;
                                    }
                                }
                            }
                            warpContext->Unmap(stageTex.get(), 0u);
                            std::cout << "CALLBOX_BAR_PIXEL_CHECK changedPixels=" << cbChangedPixels
                                      << " texturedQuads=" << cleanHook.overlay().lastTexturedQuadCount()
                                      << " skippedQuads=" << cleanHook.overlay().lastSkippedQuadCount()
                                      << "\n";
                            check(cbChangedPixels > 500u,
                                  "Callbox authentic bars change visible pixels in screens.scr:hudcallbox region");
                        }
                    }
                }
                {
                    // Verify authentic optics overlays (Scope, Binoculars, Thermal) render
                    // through HudD3D11Overlay + ProductionD3D11Submitter with zero skipped quads
                    // and visibly change pixels over the cleared (32, 64, 96, 255) background.
                    struct OpticsCase {
                        const char* name;
                        const char* stem;
                        pp::hud::OpticsMode mode;
                    };
                    const OpticsCase kOpticsCases[] = {
                        {"scope", pp::hud::kScopeOverlayStem, pp::hud::OpticsMode::Scope},
                        {"binoculars", pp::hud::kBinocularsOverlayStem, pp::hud::OpticsMode::Binoculars},
                        {"thermal_optics", pp::hud::kThermalOverlayStem, pp::hud::OpticsMode::ThermalOptics},
                    };
                    for (const OpticsCase& oc : kOpticsCases) {
                        pp::hud::OpticsState optics;
                        if (oc.mode == pp::hud::OpticsMode::Scope) {
                            optics.setScope(true);
                        } else if (oc.mode == pp::hud::OpticsMode::Binoculars) {
                            optics.setBinoc(true, false);
                        } else {
                            optics.setThermal(true);
                        }
                        const pp::hud::OpticsOverlayLayout oLayout =
                            optics.buildOverlayLayout(256.0f, 256.0f);
                        if (!cleanHook.overlay().hasTexture(oc.stem)) {
                            continue;
                        }
                        pp::hud::HudFrameOutput oFrame{};
                        oFrame.mergedSprites = oLayout.sprites;
                        oFrame.mergedTexts = oLayout.texts;
                        const pp::hud::HudOverlayDrawList oDrawList =
                            pp::hud::buildHudOverlayDrawList(oFrame, 256.0f, 256.0f);
                        warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                        const HRESULT oHr =
                            cleanHook.overlay().draw(submitter, rtv.get(), 256.0f, 256.0f, oDrawList);
                        check(SUCCEEDED(oHr) && cleanHook.overlay().lastTexturedQuadCount() >= 1u,
                              (std::string("Optics overlay renders authentic texture: ") + oc.name).c_str());
                        check(cleanHook.overlay().lastSkippedQuadCount() == 0u,
                              (std::string("Optics overlay skips zero quads: ") + oc.name).c_str());

                        warpContext->CopyResource(stageTex.get(), rtTex.get());
                        D3D11_MAPPED_SUBRESOURCE oMapped{};
                        if (SUCCEEDED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &oMapped))) {
                            std::size_t oChangedPixels = 0u;
                            const auto* base = static_cast<const std::uint8_t*>(oMapped.pData);
                            for (std::uint32_t y = 0u; y < 256u; ++y) {
                                const auto* row = base + y * oMapped.RowPitch;
                                for (std::uint32_t x = 0u; x < 256u; ++x) {
                                    const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                    const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                    const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                    if (dr > 1 || dg > 1 || db > 1) {
                                        ++oChangedPixels;
                                    }
                                }
                            }
                            warpContext->Unmap(stageTex.get(), 0u);
                            std::cout << "OPTICS_PIXEL_CHECK mode=" << oc.name
                                      << " changedPixels=" << oChangedPixels
                                      << " unchangedBg=" << (65536u - oChangedPixels)
                                      << " texturedQuads=" << cleanHook.overlay().lastTexturedQuadCount()
                                      << " skippedQuads=" << cleanHook.overlay().lastSkippedQuadCount()
                                      << "\n";
                            check(oChangedPixels > 500u && oChangedPixels < 50000u,
                                  (std::string("Optics overlay draws visible reticle without blinding viewport: ") + oc.name).c_str());
                        }
                    }

                    // Cover scent regression: cover_scent.jpg is a 3D spray-can UV atlas,
                    // not a 2D HUD icon. Verify buildHudOverlayDrawList converts
                    // hud_cover_scent into a readable authentic-font "SCENT" text quad
                    // and that WARP pixels change cleanly over the known background.
                    {
                        pp::hud::HudFrameOutput scentFrame{};
                        pp::hud::HudSpriteCommand scentCmd{};
                        scentCmd.id = "hud_cover_scent";
                        scentCmd.textureStem = "cover_scent";
                        scentCmd.rect = {24.0f, 120.0f, 24.0f, 24.0f};
                        scentCmd.layer = 3;
                        scentFrame.mergedSprites.push_back(scentCmd);
                        const pp::hud::HudOverlayDrawList scentDraw =
                            pp::hud::buildHudOverlayDrawList(scentFrame, 256.0f, 256.0f);
                        bool sawScentText = false;
                        bool sawRawCoverScent = false;
                        for (const pp::hud::HudOverlayQuad& q : scentDraw.quads) {
                            if (q.stem == "hud_cover_scent_text" && q.label == "SCENT" &&
                                q.category == pp::hud::HudOverlayCategory::HudText) {
                                sawScentText = true;
                            }
                            if (q.stem == "cover_scent") {
                                sawRawCoverScent = true;
                            }
                        }
                        check(sawScentText && !sawRawCoverScent,
                              "hud_cover_scent maps to readable SCENT text badge, not 3D cover_scent UV atlas");

                        warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                        const HRESULT sHr = cleanHook.overlay().draw(
                            submitter, rtv.get(), 256.0f, 256.0f, scentDraw);
                        check(SUCCEEDED(sHr), "Cover scent overlay WARP draw succeeds");
                        warpContext->CopyResource(stageTex.get(), rtTex.get());
                        D3D11_MAPPED_SUBRESOURCE mapped{};
                        if (SUCCEEDED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                            std::size_t sChangedPixels = 0u;
                            for (std::uint32_t y = 0u; y < 256u; ++y) {
                                const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
                                                  static_cast<std::size_t>(y) * mapped.RowPitch;
                                for (std::uint32_t x = 0u; x < 256u; ++x) {
                                    const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                    const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                    const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                    if (dr > 1 || dg > 1 || db > 1) {
                                        ++sChangedPixels;
                                    }
                                }
                            }
                            warpContext->Unmap(stageTex.get(), 0u);
                            std::cout << "COVER_SCENT_PIXEL_CHECK changedPixels=" << sChangedPixels
                                      << " glyphQuads=" << cleanHook.overlay().lastTextGlyphQuadCount()
                                      << " skippedQuads=" << cleanHook.overlay().lastSkippedQuadCount()
                                      << "\n";
                            check(sChangedPixels > 50u && cleanHook.overlay().lastTextGlyphQuadCount() >= 4u,
                                  "Cover scent SCENT text badge renders visible authentic font glyphs");
                        }
                    }

                    // Radar disc rotation regression: circular tsu_compass / tsu_beam
                    // must rotate via rotationRad around the disc center rather than
                    // slicing the circle with horizontal UV scrolling (uvOffsetU).
                    {
                        pp::hud::RadarDiscConfig rCfg{};
                        rCfg.centerX = 128.0f;
                        rCfg.centerY = 128.0f;
                        rCfg.diameter = 160.0f;
                        rCfg.beamAngleDeg = 90.0f;
                        rCfg.showBeamLayer = true;
                        const auto rSprites = pp::hud::computeRadarDiscLayout(rCfg, 45.0f, {});
                        bool sawCompassRot = false;
                        bool sawBeamRot = false;
                        for (const auto& sp : rSprites) {
                            if (sp.id == "radar_disc_compass") {
                                sawCompassRot = (sp.uvOffsetU == 0.0f && sp.uvWidth == 1.0f &&
                                                 std::fabs(sp.rotationRad) > 0.5f);
                            }
                            if (sp.id == "radar_disc_beam") {
                                sawBeamRot = (sp.uvOffsetU == 0.0f && sp.uvWidth == 1.0f &&
                                              std::fabs(sp.rotationRad) > 1.0f);
                            }
                        }
                        check(sawCompassRot && sawBeamRot,
                              "computeRadarDiscLayout rotates circular tsu_compass/tsu_beam via rotationRad without UV slicing");

                        // Verify computeHudLayout animates radar_disc_beam from missionTimeSeconds.
                        pp::hud::HudConfig beamCfg{};
                        beamCfg.viewportWidth = 1024.0f;
                        beamCfg.viewportHeight = 768.0f;
                        beamCfg.showRadarDisc = true;
                        pp::hud::HudSnapshot beamSnap0{};
                        beamSnap0.missionTimeSeconds = 0.0f;
                        pp::hud::HudSnapshot beamSnap1{};
                        beamSnap1.missionTimeSeconds = 1.0f;
                        float beamRot0 = -999.0f;
                        float beamRot1 = -999.0f;
                        for (const auto& sp : pp::hud::computeHudLayout(beamCfg, beamSnap0).sprites) {
                            if (sp.id == "radar_disc_beam") beamRot0 = sp.rotationRad;
                        }
                        for (const auto& sp : pp::hud::computeHudLayout(beamCfg, beamSnap1).sprites) {
                            if (sp.id == "radar_disc_beam") beamRot1 = sp.rotationRad;
                        }
                        check(std::fabs(beamRot0) < 1e-4f && std::fabs(beamRot1 - 1.5707963f) < 1e-3f,
                              "computeHudLayout animates radar_disc_beam rotationRad from missionTimeSeconds");

                        if (cleanHook.overlay().hasTexture("tsu_beam")) {
                            auto renderBeam = [&](float angleDeg, std::vector<std::uint8_t>& outRgba) -> bool {
                                pp::hud::HudFrameOutput bFrame{};
                                pp::hud::HudSpriteCommand bSp{};
                                bSp.id = "radar_disc_beam";
                                bSp.textureStem = "tsu_beam";
                                bSp.rect = {48.0f, 48.0f, 160.0f, 160.0f};
                                bSp.blend = pp::hud::CrosshairBlendMode::Additive;
                                bSp.rotationRad = angleDeg * 0.01745329251994329577f;
                                bFrame.mergedSprites.push_back(bSp);
                                const pp::hud::HudOverlayDrawList bDraw =
                                    pp::hud::buildHudOverlayDrawList(bFrame, 256.0f, 256.0f);
                                warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                                if (FAILED(cleanHook.overlay().draw(submitter, rtv.get(), 256.0f, 256.0f, bDraw))) {
                                    return false;
                                }
                                warpContext->CopyResource(stageTex.get(), rtTex.get());
                                D3D11_MAPPED_SUBRESOURCE mapped{};
                                if (FAILED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                                    return false;
                                }
                                outRgba.resize(256u * 256u * 4u);
                                for (std::uint32_t y = 0u; y < 256u; ++y) {
                                    const auto* srcRow = static_cast<const std::uint8_t*>(mapped.pData) +
                                                         static_cast<std::size_t>(y) * mapped.RowPitch;
                                    std::memcpy(&outRgba[static_cast<std::size_t>(y) * 256u * 4u], srcRow, 256u * 4u);
                                }
                                warpContext->Unmap(stageTex.get(), 0u);
                                return true;
                            };
                            std::vector<std::uint8_t> img0, img90;
                            if (renderBeam(0.0f, img0) && renderBeam(90.0f, img90)) {
                                std::size_t rotDiffPixels = 0u;
                                for (std::size_t i = 0u; i < img0.size(); i += 4u) {
                                    if (std::abs(static_cast<int>(img0[i + 0u]) - static_cast<int>(img90[i + 0u])) > 2 ||
                                        std::abs(static_cast<int>(img0[i + 1u]) - static_cast<int>(img90[i + 1u])) > 2 ||
                                        std::abs(static_cast<int>(img0[i + 2u]) - static_cast<int>(img90[i + 2u])) > 2) {
                                        ++rotDiffPixels;
                                    }
                                }
                                std::cout << "RADAR_ROTATION_PIXEL_CHECK diffPixels=" << rotDiffPixels << "\n";
                                check(rotDiffPixels > 500u,
                                      "tsu_beam rotates cleanly in WARP pixels between 0 deg and 90 deg");
                            }
                        }

                        // Verify UV-cropped health/stamina bar fills in actual WARP pixels:
                        // left half stays lit at 50% fill, right half clears to background.
                        if (cleanHook.overlay().hasTexture("hud_bar_solid_full") &&
                            cleanHook.overlay().hasTexture("hud_bar_full")) {
                            auto renderHealthBar = [&](float fillFrac, std::vector<std::uint8_t>& outRgba) -> bool {
                                pp::hud::HudFrameOutput hf{};
                                pp::hud::HudSpriteCommand bg{};
                                bg.id = "hud_health_bar_bg";
                                bg.textureStem = "hud_bar_solid_empty";
                                bg.rect = {28.0f, 100.0f, 200.0f, 32.0f};
                                bg.layer = 2;
                                hf.mergedSprites.push_back(bg);

                                pp::hud::HudSpriteCommand fill{};
                                fill.id = "hud_health_bar_fill";
                                fill.textureStem = "hud_bar_solid_full";
                                fill.rect = {28.0f, 100.0f, 200.0f * fillFrac, 32.0f};
                                fill.uvOffsetU = 0.0f;
                                fill.uvWidth = fillFrac;
                                fill.fillFraction = fillFrac;
                                fill.tint = {220, 64, 64, 255};
                                fill.layer = 3;
                                hf.mergedSprites.push_back(fill);

                                const pp::hud::HudOverlayDrawList barDl =
                                    pp::hud::buildHudOverlayDrawList(hf, 256.0f, 256.0f, false, 0.0f);
                                warpContext->ClearRenderTargetView(rtv.get(), clearBg);
                                if (FAILED(cleanHook.overlay().draw(submitter, rtv.get(), 256.0f, 256.0f, barDl))) {
                                    return false;
                                }
                                warpContext->CopyResource(stageTex.get(), rtTex.get());
                                D3D11_MAPPED_SUBRESOURCE mapped{};
                                if (FAILED(warpContext->Map(stageTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
                                    return false;
                                }
                                outRgba.resize(256u * 256u * 4u);
                                for (UINT y = 0u; y < 256u; ++y) {
                                    const auto* srcRow = static_cast<const std::uint8_t*>(mapped.pData) +
                                                         static_cast<std::size_t>(y) * mapped.RowPitch;
                                    std::memcpy(&outRgba[static_cast<std::size_t>(y) * 256u * 4u], srcRow, 256u * 4u);
                                }
                                warpContext->Unmap(stageTex.get(), 0u);
                                return true;
                            };
                            std::vector<std::uint8_t> barFull, barHalf;
                            if (renderHealthBar(1.0f, barFull) && renderHealthBar(0.5f, barHalf)) {
                                std::size_t rightHalfDiff = 0u;
                                std::size_t leftHalfDiff = 0u;
                                for (UINT y = 100u; y < 132u; ++y) {
                                    for (UINT x = 28u; x < 228u; ++x) {
                                        const std::size_t idx = (static_cast<std::size_t>(y) * 256u + x) * 4u;
                                        const bool changed =
                                            std::abs(static_cast<int>(barFull[idx + 0u]) - static_cast<int>(barHalf[idx + 0u])) > 4 ||
                                            std::abs(static_cast<int>(barFull[idx + 1u]) - static_cast<int>(barHalf[idx + 1u])) > 4 ||
                                            std::abs(static_cast<int>(barFull[idx + 2u]) - static_cast<int>(barHalf[idx + 2u])) > 4;
                                        if (changed) {
                                            if (x >= 130u) {
                                                ++rightHalfDiff;
                                            } else if (x < 126u) {
                                                ++leftHalfDiff;
                                            }
                                        }
                                    }
                                }
                                std::cout << "BAR_UV_CROP_PIXEL_CHECK leftHalfDiff=" << leftHalfDiff
                                          << " rightHalfDiff=" << rightHalfDiff << "\n";
                                check(rightHalfDiff > 200u,
                                      "UV-cropped health bar changes right-half pixels between 100% and 50% fill");
                                check(leftHalfDiff < 50u,
                                      "UV-cropped health bar preserves left-half pixels (no horizontal squash)");
                            }
                        }

                        // Verify full 640x480 authentic HUD composition in WARP pixels:
                        // radar disc, top-center compass, two-line hud_wind beneath radar,
                        // binoculars/scope info box beneath compass, callbox, and hud_time.
                        {
                            D3D11_TEXTURE2D_DESC td640{};
                            td640.Width = 640u;
                            td640.Height = 480u;
                            td640.MipLevels = 1u;
                            td640.ArraySize = 1u;
                            td640.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                            td640.SampleDesc.Count = 1u;
                            td640.Usage = D3D11_USAGE_DEFAULT;
                            td640.BindFlags = D3D11_BIND_RENDER_TARGET;

                            D3D11_TEXTURE2D_DESC sd640 = td640;
                            sd640.Usage = D3D11_USAGE_STAGING;
                            sd640.BindFlags = 0u;
                            sd640.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                            pp::d3d11::ComRef<ID3D11Texture2D> rt640;
                            pp::d3d11::ComRef<ID3D11Texture2D> stage640;
                            pp::d3d11::ComRef<ID3D11RenderTargetView> rtv640;
                            if (SUCCEEDED(device->CreateTexture2D(&td640, nullptr, rt640.put())) &&
                                SUCCEEDED(device->CreateTexture2D(&sd640, nullptr, stage640.put())) &&
                                SUCCEEDED(device->CreateRenderTargetView(rt640.get(), nullptr, rtv640.put()))) {
                                pp::hud::HudConfig cfg640{};
                                cfg640.viewportWidth = 640.0f;
                                cfg640.viewportHeight = 480.0f;
                                cfg640.clHud = true;
                                cfg640.clShowWind = true;
                                cfg640.clAmmoString = true;
                                cfg640.showRadarDisc = true;

                                pp::hud::HudSnapshot snap640{};
                                snap640.viewerYawDeg = 35.0f;
                                snap640.reticleMode = pp::hud::ReticleMode::Default;
                                snap640.reticleColor = pp::hud::ReticleColor::Green;
                                snap640.weapon.name = "RIFLE";
                                snap640.weapon.ammoInMag = 12;
                                snap640.weapon.ammoReserve = 48;
                                snap640.vitals.health = 80.0f;
                                snap640.vitals.maxHealth = 100.0f;
                                snap640.vitals.stamina = 65.0f;
                                snap640.vitals.maxStamina = 100.0f;
                                snap640.vitals.windDirDeg = 225.0f;
                                snap640.vitals.windSpeedMps = 4.5f;
                                snap640.callboxActive = true;
                                snap640.callboxText = "RAPTOR CALL";
                                snap640.showHudTime = true;
                                snap640.missionTimeSeconds = 125.0f;
                                snap640.binocTarget.active = true;
                                snap640.binocTarget.targetName = "T-REX";
                                snap640.binocTarget.distanceMeters = 92.0f;
                                snap640.binocTarget.bearingDeg = 35.0f;
                                snap640.binocTarget.zoomFactor = 4.0f;

                                const pp::hud::HudLayout lay640 = pp::hud::computeHudLayout(cfg640, snap640);
                                pp::hud::HudFrameOutput frame640{};
                                frame640.baseLayout = lay640;
                                frame640.mergedSprites = lay640.sprites;
                                frame640.mergedTexts = lay640.texts;
                                const pp::hud::HudOverlayDrawList dl640 =
                                    pp::hud::buildHudOverlayDrawList(frame640, 640.0f, 480.0f);

                                const float bg640[4] = {32.0f / 255.0f, 64.0f / 255.0f, 96.0f / 255.0f, 1.0f};
                                warpContext->ClearRenderTargetView(rtv640.get(), bg640);
                                const HRESULT hr640 =
                                    cleanHook.overlay().draw(submitter, rtv640.get(), 640.0f, 480.0f, dl640);
                                check(SUCCEEDED(hr640) && cleanHook.overlay().lastTexturedQuadCount() > 0u,
                                      "Full 640x480 authentic HUD draws via ProductionD3D11Submitter");
                                check(cleanHook.overlay().lastSkippedQuadCount() == 0u,
                                      "Full 640x480 authentic HUD skips zero quads");

                                warpContext->CopyResource(stage640.get(), rt640.get());
                                D3D11_MAPPED_SUBRESOURCE map640{};
                                if (SUCCEEDED(warpContext->Map(stage640.get(), 0u, D3D11_MAP_READ, 0u, &map640))) {
                                    const auto* base = static_cast<const std::uint8_t*>(map640.pData);
                                    auto countChangedInRect = [&](float rx, float ry, float rw, float rh) -> std::size_t {
                                        const UINT x0 = static_cast<UINT>(std::max(0.0f, std::floor(rx)));
                                        const UINT y0 = static_cast<UINT>(std::max(0.0f, std::floor(ry)));
                                        const UINT x1 = std::min(640u, static_cast<UINT>(std::ceil(rx + rw)));
                                        const UINT y1 = std::min(480u, static_cast<UINT>(std::ceil(ry + rh)));
                                        std::size_t changed = 0u;
                                        for (UINT y = y0; y < y1; ++y) {
                                            const auto* row = base + static_cast<std::size_t>(y) * map640.RowPitch;
                                            for (UINT x = x0; x < x1; ++x) {
                                                const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                                const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                                const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                                if (dr > 1 || dg > 1 || db > 1) {
                                                    ++changed;
                                                }
                                            }
                                        }
                                        return changed;
                                    };

                                    std::size_t windLine0Changed = 0u;
                                    std::size_t windLine1Changed = 0u;
                                    for (const auto& tx : lay640.texts) {
                                        if (tx.id == "hud_wind") {
                                            windLine0Changed = countChangedInRect(tx.x, tx.y, 160.0f, 14.0f);
                                            windLine1Changed = countChangedInRect(tx.x, tx.y + 14.0f, 160.0f, 14.0f);
                                        }
                                    }
                                    const std::size_t binocChanged = countChangedInRect(
                                        lay640.anchors.binocInfo.x,
                                        lay640.anchors.binocInfo.y,
                                        lay640.anchors.binocInfo.w,
                                        lay640.anchors.binocInfo.h);
                                    const std::size_t timeChanged = countChangedInRect(
                                        lay640.anchors.hudTime.x,
                                        lay640.anchors.hudTime.y,
                                        lay640.anchors.hudTime.w,
                                        lay640.anchors.hudTime.h);
                                    const std::size_t radarChanged =
                                        countChangedInRect(16.0f, 16.0f, 106.0f, 106.0f);
                                    const std::size_t compassChanged =
                                        countChangedInRect(286.0f, 16.0f, 68.0f, 68.0f);
                                    const std::size_t reticleChanged =
                                        countChangedInRect(304.0f, 224.0f, 32.0f, 32.0f);
                                    const std::size_t vitalsChanged =
                                        countChangedInRect(16.0f, 360.0f, 160.0f, 32.0f);
                                    const std::size_t callboxChanged = countChangedInRect(
                                        lay640.anchors.hudCallbox.x,
                                        lay640.anchors.hudCallbox.y,
                                        lay640.anchors.hudCallbox.w,
                                        lay640.anchors.hudCallbox.h);
                                    const std::size_t ammoChanged =
                                        countChangedInRect(560.0f, 440.0f, 64.0f, 24.0f);
                                    warpContext->Unmap(stage640.get(), 0u);

                                    std::cout << "HUD_640X480_PIXEL_CHECK windLine0=" << windLine0Changed
                                              << " windLine1=" << windLine1Changed
                                              << " binoc=" << binocChanged
                                              << " time=" << timeChanged
                                              << " radar=" << radarChanged
                                              << " compass=" << compassChanged
                                              << " reticle=" << reticleChanged
                                              << " vitals=" << vitalsChanged
                                              << " callbox=" << callboxChanged
                                              << " ammo=" << ammoChanged
                                              << " skipped=" << cleanHook.overlay().lastSkippedQuadCount()
                                              << "\n";
                                    check(windLine0Changed > 20u && windLine1Changed > 20u,
                                          "Two-line hud_wind renders readable pixels on both lines beneath radar at 640x480");
                                    check(binocChanged > 200u,
                                          "Binoculars/scope info box renders visible pixels beneath compass at 640x480");
                                    check(timeChanged > 20u,
                                          "Mission timer renders visible pixels in screens.scr:hudtime slot at 640x480");
                                    check(radarChanged > 500u,
                                          "TSU radar disc renders visible pixels at top-left on 640x480");
                                    check(compassChanged > 200u,
                                          "Top-center circular hud_compass dial renders visible pixels on 640x480");
                                    check(reticleChanged > 50u,
                                          "Center crosshair reticle renders visible pixels on 640x480");
                                    check(vitalsChanged > 500u,
                                          "Bottom-left health/stamina bars render visible pixels on 640x480");
                                    check(callboxChanged > 200u,
                                          "Callbox renders visible pixels in screens.scr:hudcallbox slot on 640x480");
                                    check(ammoChanged > 100u,
                                          "Right-aligned ammo digits and icon render visible pixels on 640x480");
                                }
                            }
                        }
                        {
                            // Full authentic HUD pixel verification at 1024x768
                            // (screens.scr:hiresbinoc path, binocHighRes == true).
                            D3D11_TEXTURE2D_DESC td1024{};
                            td1024.Width = 1024u;
                            td1024.Height = 768u;
                            td1024.MipLevels = 1u;
                            td1024.ArraySize = 1u;
                            td1024.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                            td1024.SampleDesc.Count = 1u;
                            td1024.Usage = D3D11_USAGE_DEFAULT;
                            td1024.BindFlags = D3D11_BIND_RENDER_TARGET;

                            D3D11_TEXTURE2D_DESC sd1024 = td1024;
                            sd1024.Usage = D3D11_USAGE_STAGING;
                            sd1024.BindFlags = 0u;
                            sd1024.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                            pp::d3d11::ComRef<ID3D11Texture2D> rt1024;
                            pp::d3d11::ComRef<ID3D11Texture2D> stage1024;
                            pp::d3d11::ComRef<ID3D11RenderTargetView> rtv1024;
                            if (SUCCEEDED(device->CreateTexture2D(&td1024, nullptr, rt1024.put())) &&
                                SUCCEEDED(device->CreateTexture2D(&sd1024, nullptr, stage1024.put())) &&
                                SUCCEEDED(device->CreateRenderTargetView(rt1024.get(), nullptr, rtv1024.put()))) {
                                pp::hud::HudConfig cfg1024{};
                                cfg1024.viewportWidth = 1024.0f;
                                cfg1024.viewportHeight = 768.0f;
                                cfg1024.clHud = true;
                                cfg1024.clShowWind = true;
                                cfg1024.clAmmoString = true;
                                cfg1024.showRadarDisc = true;

                                pp::hud::HudSnapshot snap1024{};
                                snap1024.viewerYawDeg = 120.0f;
                                snap1024.reticleMode = pp::hud::ReticleMode::Default;
                                snap1024.reticleColor = pp::hud::ReticleColor::Green;
                                snap1024.weapon.name = "RIFLE";
                                snap1024.weapon.ammoInMag = 12;
                                snap1024.weapon.ammoReserve = 48;
                                snap1024.vitals.health = 80.0f;
                                snap1024.vitals.maxHealth = 100.0f;
                                snap1024.vitals.stamina = 65.0f;
                                snap1024.vitals.maxStamina = 100.0f;
                                snap1024.vitals.windDirDeg = 225.0f;
                                snap1024.vitals.windSpeedMps = 4.5f;
                                snap1024.callboxActive = true;
                                snap1024.callboxText = "RAPTOR CALL";
                                snap1024.showHudTime = true;
                                snap1024.missionTimeSeconds = 125.0f;
                                snap1024.binocTarget.active = true;
                                snap1024.binocTarget.targetName = "T-REX";
                                snap1024.binocTarget.distanceMeters = 92.0f;
                                snap1024.binocTarget.bearingDeg = 35.0f;
                                snap1024.binocTarget.zoomFactor = 4.0f;

                                const pp::hud::HudLayout lay1024 = pp::hud::computeHudLayout(cfg1024, snap1024);
                                check(lay1024.anchors.binocHighRes,
                                      "1024x768 HUD selects screens.scr:hiresbinoc layout");
                                pp::hud::HudFrameOutput frame1024{};
                                frame1024.baseLayout = lay1024;
                                frame1024.mergedSprites = lay1024.sprites;
                                frame1024.mergedTexts = lay1024.texts;
                                const pp::hud::HudOverlayDrawList dl1024 =
                                    pp::hud::buildHudOverlayDrawList(frame1024, 1024.0f, 768.0f);

                                const float bg1024[4] = {32.0f / 255.0f, 64.0f / 255.0f, 96.0f / 255.0f, 1.0f};
                                warpContext->ClearRenderTargetView(rtv1024.get(), bg1024);
                                const HRESULT hr1024 =
                                    cleanHook.overlay().draw(submitter, rtv1024.get(), 1024.0f, 768.0f, dl1024);
                                check(SUCCEEDED(hr1024) && cleanHook.overlay().lastTexturedQuadCount() > 0u,
                                      "Full 1024x768 authentic HUD draws via ProductionD3D11Submitter");
                                check(cleanHook.overlay().lastSkippedQuadCount() == 0u,
                                      "Full 1024x768 authentic HUD skips zero quads");

                                warpContext->CopyResource(stage1024.get(), rt1024.get());
                                D3D11_MAPPED_SUBRESOURCE map1024{};
                                if (SUCCEEDED(warpContext->Map(stage1024.get(), 0u, D3D11_MAP_READ, 0u, &map1024))) {
                                    const auto* base = static_cast<const std::uint8_t*>(map1024.pData);
                                    auto countChangedInRect = [&](float rx, float ry, float rw, float rh) -> std::size_t {
                                        const UINT x0 = static_cast<UINT>(std::max(0.0f, std::floor(rx)));
                                        const UINT y0 = static_cast<UINT>(std::max(0.0f, std::floor(ry)));
                                        const UINT x1 = std::min(1024u, static_cast<UINT>(std::ceil(rx + rw)));
                                        const UINT y1 = std::min(768u, static_cast<UINT>(std::ceil(ry + rh)));
                                        std::size_t changed = 0u;
                                        for (UINT y = y0; y < y1; ++y) {
                                            const auto* row = base + static_cast<std::size_t>(y) * map1024.RowPitch;
                                            for (UINT x = x0; x < x1; ++x) {
                                                const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                                const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                                const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                                if (dr > 1 || dg > 1 || db > 1) {
                                                    ++changed;
                                                }
                                            }
                                        }
                                        return changed;
                                    };

                                    std::size_t windLine0Changed = 0u;
                                    std::size_t windLine1Changed = 0u;
                                    std::size_t ammoTextChanged = 0u;
                                    float windRight = 0.0f;
                                    for (const auto& tx : lay1024.texts) {
                                        if (tx.id == "hud_wind") {
                                            windLine0Changed = countChangedInRect(tx.x, tx.y, 160.0f, 14.0f);
                                            windLine1Changed = countChangedInRect(tx.x, tx.y + 14.0f, 160.0f, 14.0f);
                                            windRight = tx.x + 160.0f;
                                        } else if (tx.id == "hud_ammo_text") {
                                            ammoTextChanged = countChangedInRect(tx.x - 4.0f, tx.y, 140.0f, 16.0f);
                                        }
                                    }
                                    const std::size_t binocChanged = countChangedInRect(
                                        lay1024.anchors.binocInfo.x,
                                        lay1024.anchors.binocInfo.y,
                                        lay1024.anchors.binocInfo.w,
                                        lay1024.anchors.binocInfo.h);
                                    const std::size_t timeChanged = countChangedInRect(
                                        lay1024.anchors.hudTime.x,
                                        lay1024.anchors.hudTime.y,
                                        lay1024.anchors.hudTime.w,
                                        lay1024.anchors.hudTime.h);
                                    const std::size_t radarChanged =
                                        countChangedInRect(16.0f, 16.0f, 148.0f, 148.0f);
                                    const std::size_t compassChanged =
                                        countChangedInRect(476.0f, 16.0f, 72.0f, 72.0f);
                                    const std::size_t reticleChanged =
                                        countChangedInRect(496.0f, 368.0f, 32.0f, 32.0f);
                                    const std::size_t vitalsChanged =
                                        countChangedInRect(16.0f, 648.0f, 160.0f, 32.0f);
                                    const std::size_t callboxChanged = countChangedInRect(
                                        lay1024.anchors.hudCallbox.x,
                                        lay1024.anchors.hudCallbox.y,
                                        lay1024.anchors.hudCallbox.w,
                                        lay1024.anchors.hudCallbox.h);
                                    const std::size_t ammoChanged =
                                        countChangedInRect(940.0f, 728.0f, 68.0f, 24.0f);
                                    warpContext->Unmap(stage1024.get(), 0u);

                                    std::cout << "HUD_1024X768_PIXEL_CHECK windLine0=" << windLine0Changed
                                              << " windLine1=" << windLine1Changed
                                              << " binoc=" << binocChanged
                                              << " time=" << timeChanged
                                              << " radar=" << radarChanged
                                              << " compass=" << compassChanged
                                              << " reticle=" << reticleChanged
                                              << " vitals=" << vitalsChanged
                                              << " callbox=" << callboxChanged
                                              << " ammo=" << ammoChanged
                                              << " ammoText=" << ammoTextChanged
                                              << " skipped=" << cleanHook.overlay().lastSkippedQuadCount()
                                              << "\n";
                                    check(windRight < lay1024.anchors.binocInfo.x,
                                          "Two-line hud_wind clears hiresbinoc box horizontally at 1024x768");
                                    check(windLine0Changed > 20u && windLine1Changed > 20u,
                                          "Two-line hud_wind renders readable pixels on both lines beneath radar at 1024x768");
                                    check(binocChanged > 200u,
                                          "Binoculars/scope info box renders visible pixels beneath compass at 1024x768");
                                    check(timeChanged > 20u,
                                          "Mission timer renders visible pixels in screens.scr:hudtime slot at 1024x768");
                                    check(radarChanged > 500u,
                                          "TSU radar disc renders visible pixels at top-left on 1024x768");
                                    check(compassChanged > 200u,
                                          "Top-center circular hud_compass dial renders visible pixels on 1024x768");
                                    check(reticleChanged > 50u,
                                          "Center crosshair reticle renders visible pixels on 1024x768");
                                    check(vitalsChanged > 500u,
                                          "Bottom-left health/stamina bars render visible pixels on 1024x768");
                                    check(callboxChanged > 200u,
                                          "Callbox renders visible pixels in screens.scr:hudcallbox slot on 1024x768");
                                    check(ammoChanged > 100u,
                                          "Right-aligned ammo digits and icon render visible pixels on 1024x768");
                                    check(ammoTextChanged > 20u,
                                          "Weapon/ammo text string renders visible pixels above ammo digits on 1024x768");
                                }
                            }
                        }
                        {
                            // Verify expanded hud_callbox_bg frames long combat banner text
                            // beyond the default 200px screens.scr:hudcallbox slot.
                            D3D11_TEXTURE2D_DESC tdCb{};
                            tdCb.Width = 640u;
                            tdCb.Height = 480u;
                            tdCb.MipLevels = 1u;
                            tdCb.ArraySize = 1u;
                            tdCb.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                            tdCb.SampleDesc.Count = 1u;
                            tdCb.Usage = D3D11_USAGE_DEFAULT;
                            tdCb.BindFlags = D3D11_BIND_RENDER_TARGET;

                            D3D11_TEXTURE2D_DESC sdCb = tdCb;
                            sdCb.Usage = D3D11_USAGE_STAGING;
                            sdCb.BindFlags = 0u;
                            sdCb.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                            pp::d3d11::ComRef<ID3D11Texture2D> rtCb;
                            pp::d3d11::ComRef<ID3D11Texture2D> stageCb;
                            pp::d3d11::ComRef<ID3D11RenderTargetView> rtvCb;
                            if (SUCCEEDED(device->CreateTexture2D(&tdCb, nullptr, rtCb.put())) &&
                                SUCCEEDED(device->CreateTexture2D(&sdCb, nullptr, stageCb.put())) &&
                                SUCCEEDED(device->CreateRenderTargetView(rtCb.get(), nullptr, rtvCb.put()))) {
                                pp::hud::HudConfig cbCfg{};
                                cbCfg.viewportWidth = 640.0f;
                                cbCfg.viewportHeight = 480.0f;
                                cbCfg.clHud = true;
                                cbCfg.showRadarDisc = false;
                                cbCfg.clShowWind = false;
                                pp::hud::HudSnapshot cbSnap{};
                                cbSnap.callboxActive = true;
                                cbSnap.callboxText = "TROPHY DOWN: TYRANNOSAURUS REX";
                                const pp::hud::HudLayout cbLay = pp::hud::computeHudLayout(cbCfg, cbSnap);
                                pp::hud::HudFrameOutput cbFrame{};
                                cbFrame.baseLayout = cbLay;
                                cbFrame.mergedSprites = cbLay.sprites;
                                cbFrame.mergedTexts = cbLay.texts;
                                const pp::hud::HudOverlayDrawList cbDl =
                                    pp::hud::buildHudOverlayDrawList(cbFrame, 640.0f, 480.0f);

                                const float cbBgColor[4] = {32.0f / 255.0f, 64.0f / 255.0f, 96.0f / 255.0f, 1.0f};
                                warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                const HRESULT cbHr =
                                    cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, cbDl);
                                check(SUCCEEDED(cbHr) && cleanHook.overlay().lastTexturedQuadCount() > 0u,
                                      "Expanded long callbox banner draws via ProductionD3D11Submitter");

                                warpContext->CopyResource(stageCb.get(), rtCb.get());
                                D3D11_MAPPED_SUBRESOURCE cbMap{};
                                if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &cbMap))) {
                                    const auto* base = static_cast<const std::uint8_t*>(cbMap.pData);
                                    std::size_t extChanged = 0u;
                                    for (UINT y = 400u; y < 420u; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * cbMap.RowPitch;
                                        for (UINT x = 202u; x < 264u; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++extChanged;
                                            }
                                        }
                                    }
                                    warpContext->Unmap(stageCb.get(), 0u);
                                    std::cout << "LONG_CALLBOX_PIXEL_CHECK extChanged=" << extChanged << "\n";
                                    check(extChanged > 200u,
                                          "Expanded callbox background and text render visible pixels past x=200");
                                }

                                // Verify multi-line callbox expands upward without spilling into hud_time.
                                pp::hud::HudSnapshot mlSnap{};
                                mlSnap.callboxActive = true;
                                mlSnap.callboxText = "CALLING RAPTOR\nPRESS SPACE";
                                const pp::hud::HudLayout mlLay = pp::hud::computeHudLayout(cbCfg, mlSnap);
                                pp::hud::HudFrameOutput mlFrame{};
                                mlFrame.baseLayout = mlLay;
                                mlFrame.mergedSprites = mlLay.sprites;
                                mlFrame.mergedTexts = mlLay.texts;
                                const pp::hud::HudOverlayDrawList mlDl =
                                    pp::hud::buildHudOverlayDrawList(mlFrame, 640.0f, 480.0f);
                                warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                const HRESULT mlHr =
                                    cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, mlDl);
                                check(SUCCEEDED(mlHr) && cleanHook.overlay().lastTextGlyphQuadCount() > 0u,
                                      "Multi-line callbox draws via ProductionD3D11Submitter");
                                warpContext->CopyResource(stageCb.get(), rtCb.get());
                                D3D11_MAPPED_SUBRESOURCE mlMap{};
                                if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &mlMap))) {
                                    const auto* base = static_cast<const std::uint8_t*>(mlMap.pData);
                                    std::size_t upperChanged = 0u;
                                    std::size_t timeOverlapChanged = 0u;
                                    // Above default hudcallbox y=400 (multi-line background/line 0 region).
                                    for (UINT y = 382u; y < 400u; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * mlMap.RowPitch;
                                        for (UINT x = 0u; x < 200u; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++upperChanged;
                                            }
                                        }
                                    }
                                    // Inside screens.scr hud_time region (y=430..455) should remain untouched.
                                    for (UINT y = 430u; y < 455u; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * mlMap.RowPitch;
                                        for (UINT x = 0u; x < 200u; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++timeOverlapChanged;
                                            }
                                        }
                                    }
                                    // Check clean gap between stamina bar bottom and expanded multi-line callbox top.
                                    std::size_t vitalsGapChanged = 0u;
                                    UINT gapY0 = 0u;
                                    UINT gapY1 = 0u;
                                    pp::hud::HudRect mlStamRect{};
                                    pp::hud::HudRect mlCbRect{};
                                    for (const auto& sp : mlLay.sprites) {
                                        if (sp.id == "hud_stamina_bar_bg") mlStamRect = sp.rect;
                                        if (sp.id == "hud_callbox_bg") mlCbRect = sp.rect;
                                    }
                                    if (mlStamRect.w > 0.0f && mlCbRect.w > 0.0f && mlStamRect.bottom() + 2.0f < mlCbRect.y) {
                                        gapY0 = static_cast<UINT>(std::ceil(mlStamRect.bottom())) + 1u;
                                        gapY1 = static_cast<UINT>(std::floor(mlCbRect.y));
                                        for (UINT y = gapY0; y < gapY1; ++y) {
                                            const auto* row = base + static_cast<std::size_t>(y) * mlMap.RowPitch;
                                            for (UINT x = 0u; x < 200u; ++x) {
                                                const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                                const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                                const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                                if (dr > 1 || dg > 1 || db > 1) {
                                                    ++vitalsGapChanged;
                                                }
                                            }
                                        }
                                    }
                                    warpContext->Unmap(stageCb.get(), 0u);
                                    std::cout << "MULTILINE_CALLBOX_PIXEL_CHECK upperChanged=" << upperChanged
                                              << " timeOverlapChanged=" << timeOverlapChanged
                                              << " vitalsGapChanged=" << vitalsGapChanged
                                              << " gapY=" << gapY0 << ".." << gapY1 << "\n";
                                    check(upperChanged > 200u && timeOverlapChanged == 0u &&
                                              gapY1 > gapY0 && vitalsGapChanged == 0u,
                                          "Multi-line callbox renders upward above y=400 and never overlaps hud_time or vitals");
                                }

                                // Verify wide single-line callbox keeps bottom-right ammo text and equipment badge clear above it.
                                pp::hud::HudSnapshot wcbSnap{};
                                wcbSnap.callboxActive = true;
                                wcbSnap.callboxText = "WIDE RADIO CALL: ALL UNITS CONVERGE ON THE RIDGE BEACON NOW";
                                wcbSnap.weapon.name = "RIFLE";
                                wcbSnap.weapon.ammoInMag = 6;
                                wcbSnap.weapon.ammoReserve = 24;
                                pp::hud::HudEquipmentSlot wcbEq{};
                                wcbEq.slotIndex = 0;
                                wcbEq.name = "BINOCULARS";
                                wcbEq.equipped = true;
                                wcbEq.active = true;
                                wcbSnap.equipment.push_back(wcbEq);
                                const pp::hud::HudLayout wcbLay = pp::hud::computeHudLayout(cbCfg, wcbSnap);
                                pp::hud::HudFrameOutput wcbFrame{};
                                wcbFrame.baseLayout = wcbLay;
                                wcbFrame.mergedSprites = wcbLay.sprites;
                                wcbFrame.mergedTexts = wcbLay.texts;
                                const pp::hud::HudOverlayDrawList wcbDl =
                                    pp::hud::buildHudOverlayDrawList(wcbFrame, 640.0f, 480.0f);
                                warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                const HRESULT wcbHr =
                                    cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, wcbDl);
                                check(SUCCEEDED(wcbHr) && cleanHook.overlay().lastTextGlyphQuadCount() > 0u,
                                      "Wide callbox with ammo text and equipment badge draws via ProductionD3D11Submitter");
                                warpContext->CopyResource(stageCb.get(), rtCb.get());
                                D3D11_MAPPED_SUBRESOURCE wcbMap{};
                                if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &wcbMap))) {
                                    const auto* base = static_cast<const std::uint8_t*>(wcbMap.pData);
                                    pp::hud::HudRect wcbRect{};
                                    for (const auto& sp : wcbLay.sprites) {
                                        if (sp.id == "hud_callbox_bg") wcbRect = sp.rect;
                                    }
                                    float eqX = 0.0f;
                                    float eqY = 0.0f;
                                    float eqW = 0.0f;
                                    float amX = 0.0f;
                                    float amY = 0.0f;
                                    float amW = 0.0f;
                                    for (const auto& tx : wcbLay.texts) {
                                        if (tx.id == "hud_equip_0") {
                                            eqX = tx.x;
                                            eqY = tx.y;
                                            eqW = cbCfg.font.measureTextWidth(tx.text);
                                        } else if (tx.id == "hud_ammo_text") {
                                            amX = tx.x;
                                            amY = tx.y;
                                            amW = cbCfg.font.measureTextWidth(tx.text);
                                        }
                                    }
                                    std::size_t eqChanged = 0u;
                                    std::size_t amChanged = 0u;
                                    std::size_t amGapChanged = 0u;
                                    std::size_t eqAmGapChanged = 0u;
                                    const UINT eqX0 = static_cast<UINT>(std::max(0.0f, std::floor(eqX)));
                                    const UINT eqX1 = static_cast<UINT>(std::min(640.0f, std::ceil(eqX + eqW)));
                                    const UINT eqY0 = static_cast<UINT>(std::max(0.0f, std::floor(eqY)));
                                    const UINT eqY1 = static_cast<UINT>(std::min(480.0f, std::ceil(eqY + cbCfg.font.glyphHeight)));
                                    for (UINT y = eqY0; y < eqY1; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * wcbMap.RowPitch;
                                        for (UINT x = eqX0; x < eqX1; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++eqChanged;
                                            }
                                        }
                                    }
                                    const UINT amX0 = static_cast<UINT>(std::max(0.0f, std::floor(amX)));
                                    const UINT amX1 = static_cast<UINT>(std::min(640.0f, std::ceil(amX + amW)));
                                    const UINT amY0 = static_cast<UINT>(std::max(0.0f, std::floor(amY)));
                                    const UINT amY1 = static_cast<UINT>(std::min(480.0f, std::ceil(amY + cbCfg.font.glyphHeight)));
                                    for (UINT y = amY0; y < amY1; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * wcbMap.RowPitch;
                                        for (UINT x = amX0; x < amX1; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++amChanged;
                                            }
                                        }
                                    }
                                    const UINT amGapY0 = amY1 + 1u;
                                    const UINT amGapY1 = static_cast<UINT>(std::floor(wcbRect.y));
                                    for (UINT y = amGapY0; y < amGapY1; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * wcbMap.RowPitch;
                                        for (UINT x = amX0; x < amX1; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++amGapChanged;
                                            }
                                        }
                                    }
                                    const UINT eqAmGapY0 = eqY1 + 1u;
                                    const UINT eqAmGapY1 = amY0;
                                    const UINT eqAmX0 = std::max(eqX0, amX0);
                                    const UINT eqAmX1 = std::min(eqX1, amX1);
                                    for (UINT y = eqAmGapY0; y < eqAmGapY1; ++y) {
                                        const auto* row = base + static_cast<std::size_t>(y) * wcbMap.RowPitch;
                                        for (UINT x = eqAmX0; x < eqAmX1; ++x) {
                                            const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                            const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                            const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                            if (dr > 1 || dg > 1 || db > 1) {
                                                ++eqAmGapChanged;
                                            }
                                        }
                                    }
                                    warpContext->Unmap(stageCb.get(), 0u);
                                    std::cout << "WIDE_CALLBOX_EQUIP_PIXEL_CHECK eqChanged=" << eqChanged
                                              << " amChanged=" << amChanged
                                              << " amGapChanged=" << amGapChanged
                                              << " eqAmGapChanged=" << eqAmGapChanged
                                              << " amGapY=" << amGapY0 << ".." << amGapY1
                                              << " eqAmGapY=" << eqAmGapY0 << ".." << eqAmGapY1 << "\n";
                                    check(eqChanged > 50u && amChanged > 50u &&
                                              amGapY1 > amGapY0 && amGapChanged == 0u &&
                                              eqAmGapY1 > eqAmGapY0 && eqAmGapChanged == 0u,
                                          "Wide callbox keeps hud_ammo_text and hud_equip_0 readable with clean vertical pixel gaps");
                                }

                                // Verify lowresbinoc telemetry and hud_area_limits pixels at 640x480
                                // clear hud_compass_strip above and hud_time below with zero overlap.
                                {
                                    pp::hud::HudSnapshot baSnap{};
                                    baSnap.reticleMode = pp::hud::ReticleMode::Binoculars;
                                    baSnap.binocTarget.active = true;
                                    baSnap.binocTarget.targetName = "UTAHRAPTOR";
                                    baSnap.binocTarget.distanceMeters = 42.0f;
                                    baSnap.binocTarget.bearingDeg = 123.0f;
                                    baSnap.binocTarget.zoomFactor = 4.0f;
                                    baSnap.showHudTime = true;
                                    baSnap.missionTimeSeconds = 125.0f;
                                    baSnap.areaLimitations = {true, 80.0f, 50.0f, 90.0f};
                                    const pp::hud::HudLayout baLay = pp::hud::computeHudLayout(cbCfg, baSnap);
                                    pp::hud::HudFrameOutput baFrame{};
                                    baFrame.baseLayout = baLay;
                                    baFrame.mergedSprites = baLay.sprites;
                                    baFrame.mergedTexts = baLay.texts;
                                    const pp::hud::HudOverlayDrawList baDl =
                                        pp::hud::buildHudOverlayDrawList(baFrame, 640.0f, 480.0f);
                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT baHr =
                                        cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, baDl);
                                    check(SUCCEEDED(baHr) && cleanHook.overlay().lastTextGlyphQuadCount() > 0u,
                                          "lowresbinoc and hud_area_limits draw via ProductionD3D11Submitter at 640x480");
                                    warpContext->CopyResource(stageCb.get(), rtCb.get());
                                    D3D11_MAPPED_SUBRESOURCE baMap{};
                                    if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &baMap))) {
                                        const auto* base = static_cast<const std::uint8_t*>(baMap.pData);
                                        auto countBox = [&](UINT x0, UINT y0, UINT x1, UINT y1) {
                                            std::size_t n = 0u;
                                            x0 = std::min<UINT>(x0, 640u);
                                            x1 = std::min<UINT>(x1, 640u);
                                            y0 = std::min<UINT>(y0, 480u);
                                            y1 = std::min<UINT>(y1, 480u);
                                            for (UINT y = y0; y < y1; ++y) {
                                                const auto* row = base + static_cast<std::size_t>(y) * baMap.RowPitch;
                                                for (UINT x = x0; x < x1; ++x) {
                                                    const int dr = std::abs(static_cast<int>(row[x * 4u + 0u]) - 32);
                                                    const int dg = std::abs(static_cast<int>(row[x * 4u + 1u]) - 64);
                                                    const int db = std::abs(static_cast<int>(row[x * 4u + 2u]) - 96);
                                                    if (dr > 1 || dg > 1 || db > 1) {
                                                        ++n;
                                                    }
                                                }
                                            }
                                            return n;
                                        };
                                        const pp::hud::HudRect bi = baLay.anchors.binocInfo;
                                        pp::hud::HudRect compRect{};
                                        for (const auto& sp : baLay.sprites) {
                                            if (sp.id == "hud_compass_strip") compRect = sp.rect;
                                        }
                                        float areaX = 0.0f, areaY = 0.0f, areaW = 0.0f;
                                        for (const auto& tx : baLay.texts) {
                                            if (tx.id == "hud_area_limits") {
                                                areaX = tx.x;
                                                areaY = tx.y;
                                                areaW = cbCfg.font.measureTextWidth(tx.text);
                                            }
                                        }
                                        const UINT biX0 = static_cast<UINT>(std::max(0.0f, std::floor(bi.x)));
                                        const UINT biX1 = static_cast<UINT>(std::min(640.0f, std::ceil(bi.right())));
                                        const UINT biY0 = static_cast<UINT>(std::max(0.0f, std::floor(bi.y)));
                                        const UINT biY1 = static_cast<UINT>(std::min(480.0f, std::ceil(bi.bottom())));
                                        const std::size_t binocChanged = countBox(biX0, biY0, biX1, biY1);
                                        const UINT compGapY0 = static_cast<UINT>(std::ceil(compRect.bottom())) + 1u;
                                        const UINT compGapY1 = biY0;
                                        const std::size_t compGapChanged = countBox(biX0, compGapY0, biX1, compGapY1);
                                        const UINT aX0 = static_cast<UINT>(std::max(0.0f, std::floor(areaX)));
                                        const UINT aX1 = static_cast<UINT>(std::min(640.0f, std::ceil(areaX + areaW)));
                                        const UINT aY0 = static_cast<UINT>(std::max(0.0f, std::floor(areaY)));
                                        const UINT aY1 = static_cast<UINT>(std::min(480.0f, std::ceil(areaY + cbCfg.font.glyphHeight)));
                                        const std::size_t areaChanged = countBox(aX0, aY0, aX1, aY1);
                                        const UINT timeGapY0 = static_cast<UINT>(std::ceil(baLay.anchors.hudTime.bottom())) + 1u;
                                        const UINT timeGapY1 = aY0;
                                        const std::size_t timeGapChanged = countBox(aX0, timeGapY0, aX1, timeGapY1);
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        std::cout << "BINOC_AREA_640_PIXEL_CHECK binocChanged=" << binocChanged
                                                  << " compGapChanged=" << compGapChanged
                                                  << " areaChanged=" << areaChanged
                                                  << " timeGapChanged=" << timeGapChanged
                                                  << " compGapY=" << compGapY0 << ".." << compGapY1
                                                  << " timeGapY=" << timeGapY0 << ".." << timeGapY1 << "\n";
                                        check(!baLay.anchors.binocHighRes &&
                                                  binocChanged > 500u &&
                                                  compGapY1 > compGapY0 && compGapChanged == 0u &&
                                                  areaChanged > 200u &&
                                                  timeGapY1 > timeGapY0 && timeGapChanged == 0u,
                                              "lowresbinoc and hud_area_limits render cleanly with zero overlap at 640x480");
                                    }
                                }

                                // Verify HurtFlash (red alpha blend) and NightVision (green additive)
                                // screen tint washes actually alter pixels via ProductionD3D11Submitter.
                                {
                                    pp::hud::HudFrameOutput tintFrame{};
                                    const pp::hud::HudOverlayDrawList hfDl =
                                        pp::hud::buildHudOverlayDrawList(
                                            tintFrame, 640.0f, 480.0f, false, 0.5f, nullptr);
                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT hfHr =
                                        cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, hfDl);
                                    warpContext->CopyResource(stageCb.get(), rtCb.get());
                                    D3D11_MAPPED_SUBRESOURCE hfMap{};
                                    int hfR = 0, hfG = 0, hfB = 0;
                                    if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &hfMap))) {
                                        const auto* px = static_cast<const std::uint8_t*>(hfMap.pData) +
                                                         static_cast<std::size_t>(240u) * hfMap.RowPitch +
                                                         static_cast<std::size_t>(320u) * 4u;
                                        hfR = px[0];
                                        hfG = px[1];
                                        hfB = px[2];
                                        warpContext->Unmap(stageCb.get(), 0u);
                                    }

                                    const pp::hud::HudOverlayDrawList nvDl =
                                        pp::hud::buildHudOverlayDrawList(
                                            tintFrame, 640.0f, 480.0f, true, 0.0f, nullptr);
                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT nvHr =
                                        cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, nvDl);
                                    warpContext->CopyResource(stageCb.get(), rtCb.get());
                                    D3D11_MAPPED_SUBRESOURCE nvMap{};
                                    int nvR = 0, nvG = 0, nvB = 0;
                                    if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &nvMap))) {
                                        const auto* px = static_cast<const std::uint8_t*>(nvMap.pData) +
                                                         static_cast<std::size_t>(240u) * nvMap.RowPitch +
                                                         static_cast<std::size_t>(320u) * 4u;
                                        nvR = px[0];
                                        nvG = px[1];
                                        nvB = px[2];
                                        warpContext->Unmap(stageCb.get(), 0u);
                                    }
                                    std::cout << "SCREEN_TINT_PIXEL_CHECK hurtRGB=(" << hfR << "," << hfG << "," << hfB
                                              << ") nvRGB=(" << nvR << "," << nvG << "," << nvB << ")\n";
                                    check(SUCCEEDED(hfHr) && hfR > 100 && hfG < 50 && hfB < 70,
                                          "HurtFlash renders red alpha-blend screen wash over known background");
                                    check(SUCCEEDED(nvHr) && nvG > 90 && nvG < 180 && nvG > nvR + 40 && nvG > nvB,
                                          "NightVision renders translucent green screen wash over known background");
                                }

                                // Verify authentic optics reticle substitution (scope -> centered
                                // crosshair_green, leaving outer viewport corners unobstructed) and
                                // hud_wind TGA glyph readability/gap beneath TSU radar disc at 640x480.
                                {
                                    pp::hud::HudOverlayDrawList scopeDl{};
                                    pp::hud::HudOverlayQuad scopeQuad{};
                                    scopeQuad.stem = "scope";
                                    scopeQuad.category = pp::hud::HudOverlayCategory::Optics;
                                    scopeQuad.ndcMinX = -1.0f;
                                    scopeQuad.ndcMinY = -1.0f;
                                    scopeQuad.ndcMaxX = 1.0f;
                                    scopeQuad.ndcMaxY = 1.0f;
                                    scopeQuad.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
                                    scopeQuad.color = {1.0f, 1.0f, 1.0f, 1.0f};
                                    scopeDl.quads.push_back(scopeQuad);
                                    scopeDl.opticsQuadCount = 1u;
                                    scopeDl.opticsActive = true;

                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT scHr =
                                        cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, scopeDl);
                                    warpContext->CopyResource(stageCb.get(), rtCb.get());
                                    std::uint32_t scopeCenterChanged = 0u;
                                    std::uint32_t scopeCornerChanged = 0u;
                                    D3D11_MAPPED_SUBRESOURCE scMap{};
                                    if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &scMap))) {
                                        auto pxDiff = [&](std::uint32_t x, std::uint32_t y) -> bool {
                                            const auto* px = static_cast<const std::uint8_t*>(scMap.pData) +
                                                             static_cast<std::size_t>(y) * scMap.RowPitch +
                                                             static_cast<std::size_t>(x) * 4u;
                                            return px[0] != 32u || px[1] != 64u || px[2] != 96u;
                                        };
                                        for (std::uint32_t y = 140u; y < 340u; ++y) {
                                            for (std::uint32_t x = 220u; x < 420u; ++x) {
                                                if (pxDiff(x, y)) ++scopeCenterChanged;
                                            }
                                        }
                                        const std::uint32_t corners[4][2] = {{4u, 4u}, {635u, 4u}, {4u, 475u}, {635u, 475u}};
                                        for (const auto& c : corners) {
                                            if (pxDiff(c[0], c[1])) ++scopeCornerChanged;
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                    }

                                    pp::hud::HudSnapshot windSnap{};
                                    windSnap.vitals.windDirDeg = 135.0f;
                                    windSnap.vitals.windSpeedMps = 4.5f;
                                    pp::hud::HudConfig windCfg = cbCfg;
                                    windCfg.viewportWidth = 640.0f;
                                    windCfg.viewportHeight = 480.0f;
                                    windCfg.clHud = true;
                                    windCfg.showRadarDisc = true;
                                    windCfg.clShowWind = true;
                                    const pp::hud::HudLayout windLay =
                                        pp::hud::computeHudLayout(windCfg, windSnap);
                                    const pp::hud::HudTextCommand* windCmd = nullptr;
                                    for (const auto& t : windLay.texts) {
                                        if (t.id == "hud_wind") {
                                            windCmd = &t;
                                            break;
                                        }
                                    }
                                    float radarBottomPx = 0.0f;
                                    for (const auto& s : windLay.sprites) {
                                        if (s.id == "radar_disc_bg") {
                                            radarBottomPx = std::max(radarBottomPx, s.rect.y + s.rect.h);
                                        }
                                    }
                                    pp::hud::HudFrameOutput windFrame{};
                                    windFrame.baseLayout = windLay;
                                    windFrame.mergedSprites = windLay.sprites;
                                    windFrame.mergedTexts = windLay.texts;
                                    const pp::hud::HudOverlayDrawList windDl =
                                        pp::hud::buildHudOverlayDrawList(windFrame, 640.0f, 480.0f);
                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT wHr =
                                        cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, windDl);
                                    warpContext->CopyResource(stageCb.get(), rtCb.get());
                                    std::uint32_t windTextChanged = 0u;
                                    std::uint32_t windGapChanged = 0u;
                                    const std::uint32_t gapY0 = static_cast<std::uint32_t>(std::ceil(radarBottomPx)) + 1u;
                                    const std::uint32_t gapY1 = windCmd ? static_cast<std::uint32_t>(std::floor(windCmd->y)) : 0u;
                                    D3D11_MAPPED_SUBRESOURCE wMap{};
                                    if (windCmd && SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &wMap))) {
                                        auto pxDiff = [&](std::uint32_t x, std::uint32_t y) -> bool {
                                            const auto* px = static_cast<const std::uint8_t*>(wMap.pData) +
                                                             static_cast<std::size_t>(y) * wMap.RowPitch +
                                                             static_cast<std::size_t>(x) * 4u;
                                            return px[0] != 32u || px[1] != 64u || px[2] != 96u;
                                        };
                                        const std::uint32_t wx0 = static_cast<std::uint32_t>(std::max(0.0f, windCmd->x));
                                        const std::uint32_t wy0 = static_cast<std::uint32_t>(std::max(0.0f, windCmd->y));
                                        const std::uint32_t wx1 = std::min(640u, wx0 + 220u);
                                        const std::uint32_t wy1 = std::min(480u, wy0 + 36u);
                                        for (std::uint32_t y = wy0; y < wy1; ++y) {
                                            for (std::uint32_t x = wx0; x < wx1; ++x) {
                                                if (pxDiff(x, y)) ++windTextChanged;
                                            }
                                        }
                                        if (gapY1 > gapY0) {
                                            for (std::uint32_t y = gapY0; y < gapY1; ++y) {
                                                for (std::uint32_t x = wx0; x < std::min(640u, wx0 + 160u); ++x) {
                                                    if (pxDiff(x, y)) ++windGapChanged;
                                                }
                                            }
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                    }
                                    std::cout << "OPTICS_WIND_640_PIXEL_CHECK scopeCenterChanged=" << scopeCenterChanged
                                              << " scopeCornerChanged=" << scopeCornerChanged
                                              << " windTextChanged=" << windTextChanged
                                              << " windGapY=" << gapY0 << ".." << gapY1
                                              << " windGapChanged=" << windGapChanged << "\n";
                                    check(SUCCEEDED(scHr) && scopeCenterChanged > 50u && scopeCornerChanged == 0u,
                                          "scope optics substitutes centered crosshair_green without obscuring corners");
                                    check(SUCCEEDED(wHr) && windCmd != nullptr && windTextChanged > 50u &&
                                              gapY1 > gapY0 && windGapChanged == 0u,
                                          "hud_wind renders authentic glyphs clear of TSU radar disc at 640x480");
                                }

                                // Verify authentic hud_compass_strip rotation and radar gap, plus
                                // 3-digit hud_ammo_digit alignment/gap left of hud_ammo_icon at 640x480.
                                {
                                    pp::hud::HudConfig caCfg = cbCfg;
                                    caCfg.viewportWidth = 640.0f;
                                    caCfg.viewportHeight = 480.0f;
                                    caCfg.clHud = true;
                                    caCfg.showRadarDisc = true;
                                    caCfg.clLgunImage = true;
                                    caCfg.clShowWind = false;

                                    pp::hud::HudSnapshot snap0{};
                                    snap0.viewerYawDeg = 0.0f;
                                    snap0.weapon.name = "RIFLE";
                                    snap0.weapon.ammoInMag = 125;
                                    snap0.weapon.ammoReserve = 40;
                                    snap0.weapon.ammoIcon = pp::hud::HudAmmoIcon::Bullet;
                                    const pp::hud::HudLayout lay0 = pp::hud::computeHudLayout(caCfg, snap0);

                                    pp::hud::HudSnapshot snap90 = snap0;
                                    snap90.viewerYawDeg = 90.0f;
                                    const pp::hud::HudLayout lay90 = pp::hud::computeHudLayout(caCfg, snap90);

                                    pp::hud::HudRect compassRect{};
                                    float radarRightPx = 0.0f;
                                    pp::hud::HudRect ammoIconRect{};
                                    float rightDigitRightPx = 0.0f;
                                    std::uint32_t digitCount = 0u;
                                    bool foundCompass = false;
                                    bool foundAmmoIcon = false;
                                    for (const auto& s : lay0.sprites) {
                                        if (s.id == "hud_compass_strip") {
                                            compassRect = s.rect;
                                            foundCompass = true;
                                        } else if (s.id == "radar_disc_bg") {
                                            radarRightPx = std::max(radarRightPx, s.rect.x + s.rect.w);
                                        } else if (s.id == "hud_ammo_icon") {
                                            ammoIconRect = s.rect;
                                            foundAmmoIcon = true;
                                        } else if (s.id.rfind("hud_ammo_digit", 0u) == 0u) {
                                            rightDigitRightPx = std::max(rightDigitRightPx, s.rect.x + s.rect.w);
                                            ++digitCount;
                                        }
                                    }

                                    pp::hud::HudFrameOutput f0{};
                                    f0.baseLayout = lay0;
                                    f0.mergedSprites = lay0.sprites;
                                    f0.mergedTexts = lay0.texts;
                                    const pp::hud::HudOverlayDrawList dl0 =
                                        pp::hud::buildHudOverlayDrawList(f0, 640.0f, 480.0f);

                                    pp::hud::HudFrameOutput f90{};
                                    f90.baseLayout = lay90;
                                    f90.mergedSprites = lay90.sprites;
                                    f90.mergedTexts = lay90.texts;
                                    const pp::hud::HudOverlayDrawList dl90 =
                                        pp::hud::buildHudOverlayDrawList(f90, 640.0f, 480.0f);

                                    auto captureRgba = [&](const pp::hud::HudOverlayDrawList& dl,
                                                           std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hr =
                                            cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dl);
                                        if (FAILED(hr)) return hr;
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE m{};
                                        const HRESULT mhr = warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                        if (FAILED(mhr)) return mhr;
                                        outBuf.resize(640u * 480u * 4u);
                                        for (std::uint32_t y = 0u; y < 480u; ++y) {
                                            const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                              static_cast<std::size_t>(y) * m.RowPitch;
                                            std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                        src, 640u * 4u);
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        return S_OK;
                                    };

                                    std::vector<std::uint8_t> buf0, buf90;
                                    const HRESULT hr0 = captureRgba(dl0, buf0);
                                    const HRESULT hr90 = captureRgba(dl90, buf90);

                                    auto pxChangedAt = [&](const std::vector<std::uint8_t>& buf,
                                                           std::uint32_t x, std::uint32_t y) -> bool {
                                        const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                        return buf[idx + 0u] != 32u || buf[idx + 1u] != 64u || buf[idx + 2u] != 96u;
                                    };

                                    std::uint32_t compassChanged = 0u;
                                    std::uint32_t compassRotDiff = 0u;
                                    std::uint32_t compassRadarGapChanged = 0u;
                                    const std::uint32_t cx0 = static_cast<std::uint32_t>(std::max(0.0f, compassRect.x));
                                    const std::uint32_t cy0 = static_cast<std::uint32_t>(std::max(0.0f, compassRect.y));
                                    const std::uint32_t cx1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(compassRect.x + compassRect.w)));
                                    const std::uint32_t cy1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(compassRect.y + compassRect.h)));
                                    const std::uint32_t crGapX0 = static_cast<std::uint32_t>(std::ceil(radarRightPx)) + 1u;
                                    const std::uint32_t crGapX1 = static_cast<std::uint32_t>(std::floor(compassRect.x));

                                    std::uint32_t digitChanged = 0u;
                                    std::uint32_t ammoIconChanged = 0u;
                                    std::uint32_t digitIconGapChanged = 0u;
                                    const std::uint32_t dgGapX0 = static_cast<std::uint32_t>(std::ceil(rightDigitRightPx)) + 1u;
                                    const std::uint32_t dgGapX1 = static_cast<std::uint32_t>(std::floor(ammoIconRect.x));

                                    if (SUCCEEDED(hr0) && SUCCEEDED(hr90) && !buf0.empty() && !buf90.empty()) {
                                        for (std::uint32_t y = cy0; y < cy1; ++y) {
                                            for (std::uint32_t x = cx0; x < cx1; ++x) {
                                                if (pxChangedAt(buf0, x, y)) ++compassChanged;
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (buf0[idx + 0u] != buf90[idx + 0u] ||
                                                    buf0[idx + 1u] != buf90[idx + 1u] ||
                                                    buf0[idx + 2u] != buf90[idx + 2u]) {
                                                    ++compassRotDiff;
                                                }
                                            }
                                        }
                                        if (crGapX1 > crGapX0) {
                                            for (std::uint32_t y = cy0; y < cy1; ++y) {
                                                for (std::uint32_t x = crGapX0; x < crGapX1; ++x) {
                                                    if (pxChangedAt(buf0, x, y)) ++compassRadarGapChanged;
                                                }
                                            }
                                        }
                                        const std::uint32_t ay0 = static_cast<std::uint32_t>(std::max(0.0f, ammoIconRect.y));
                                        const std::uint32_t ay1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(ammoIconRect.y + ammoIconRect.h)));
                                        const std::uint32_t dx0 = (rightDigitRightPx > 60.0f) ? static_cast<std::uint32_t>(std::floor(rightDigitRightPx - 50.0f)) : 0u;
                                        const std::uint32_t dx1 = std::min(640u, static_cast<std::uint32_t>(std::floor(rightDigitRightPx)));
                                        for (std::uint32_t y = ay0; y < ay1; ++y) {
                                            for (std::uint32_t x = dx0; x < dx1; ++x) {
                                                if (pxChangedAt(buf0, x, y)) ++digitChanged;
                                            }
                                        }
                                        const std::uint32_t ix0 = static_cast<std::uint32_t>(std::max(0.0f, ammoIconRect.x));
                                        const std::uint32_t ix1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(ammoIconRect.x + ammoIconRect.w)));
                                        for (std::uint32_t y = ay0; y < ay1; ++y) {
                                            for (std::uint32_t x = ix0; x < ix1; ++x) {
                                                if (pxChangedAt(buf0, x, y)) ++ammoIconChanged;
                                            }
                                        }
                                        if (dgGapX1 > dgGapX0) {
                                            for (std::uint32_t y = ay0; y < ay1; ++y) {
                                                for (std::uint32_t x = dgGapX0; x < dgGapX1; ++x) {
                                                    if (pxChangedAt(buf0, x, y)) ++digitIconGapChanged;
                                                }
                                            }
                                        }
                                    }

                                    std::cout << "COMPASS_AMMO_640_PIXEL_CHECK compassChanged=" << compassChanged
                                              << " compassRotDiff=" << compassRotDiff
                                              << " crGapX=" << crGapX0 << ".." << crGapX1
                                              << " crGapChanged=" << compassRadarGapChanged
                                              << " digits=" << digitCount
                                              << " digitChanged=" << digitChanged
                                              << " ammoIconChanged=" << ammoIconChanged
                                              << " dgGapX=" << dgGapX0 << ".." << dgGapX1
                                              << " dgGapChanged=" << digitIconGapChanged << "\n";
                                    check(SUCCEEDED(hr0) && SUCCEEDED(hr90) && foundCompass &&
                                              compassChanged > 100u && compassRotDiff > 50u &&
                                              crGapX1 > crGapX0 && compassRadarGapChanged == 0u,
                                          "hud_compass_strip renders, rotates with yaw, and stays clear of radar disc at 640x480");
                                    check(foundAmmoIcon && digitCount == 3u && digitChanged > 50u &&
                                              ammoIconChanged > 20u && dgGapX1 > dgGapX0 && digitIconGapChanged == 0u,
                                          "3-digit hud_ammo_digit renders cleanly left of hud_ammo_icon at 640x480");
                                }

                                // 640x480 pixel check: 10-segment SDECrosshair bar (hud_crosshair_bar_right_*)
                                // renders cleanly right of reticle_primary with value-driven pixel differences,
                                // and authentic tsu_blip_* markers render on both radar disc and compass dial.
                                {
                                    pp::hud::HudConfig cbCfg{};
                                    cbCfg.viewportWidth = 640.0f;
                                    cbCfg.viewportHeight = 480.0f;
                                    cbCfg.clHud = true;
                                    cbCfg.showRadarDisc = true;
                                    cbCfg.clShowWind = true;
                                    cbCfg.radarRange = 200.0f;
                                    cbCfg.compassFovDeg = 90.0f;

                                    pp::hud::HudSnapshot snapLow{};
                                    snapLow.viewerYawDeg = 0.0f;
                                    snapLow.reticleMode = pp::hud::ReticleMode::Default;
                                    snapLow.crosshairBarValue = 0.3f;
                                    snapLow.vitals.health = 100.0f;
                                    snapLow.vitals.maxHealth = 100.0f;
                                    snapLow.vitals.stamina = 100.0f;
                                    snapLow.vitals.maxStamina = 100.0f;

                                    pp::hud::HudSnapshot snapFull = snapLow;
                                    snapFull.crosshairBarValue = 1.0f;
                                    pp::hud::RadarBlipInput dinoBlip{};
                                    dinoBlip.id = "raptor_1";
                                    dinoBlip.kind = pp::hud::CompassBlipKind::Dino;
                                    dinoBlip.worldX = 0.0f;
                                    dinoBlip.worldZ = 100.0f;
                                    snapFull.blips.push_back(dinoBlip);
                                    pp::hud::RadarBlipInput goalBlip{};
                                    goalBlip.id = "evac_1";
                                    goalBlip.kind = pp::hud::CompassBlipKind::Goal;
                                    goalBlip.worldX = 80.0f;
                                    goalBlip.worldZ = 80.0f;
                                    snapFull.blips.push_back(goalBlip);

                                    const pp::hud::HudLayout layLow = pp::hud::computeHudLayout(cbCfg, snapLow);
                                    const pp::hud::HudLayout layFull = pp::hud::computeHudLayout(cbCfg, snapFull);

                                    pp::hud::HudRect barRect{1000.0f, 1000.0f, 0.0f, 0.0f};
                                    float barRight = 0.0f;
                                    float barBottom = 0.0f;
                                    std::uint32_t barSegCount = 0u;
                                    bool foundReticle = false;
                                    float reticleRight = 0.0f;
                                    std::uint32_t compassBlipCount = 0u;
                                    std::uint32_t radarBlipCount = 0u;
                                    pp::hud::HudRect compassBlipRect{};
                                    pp::hud::HudRect radarBlipRect{};
                                    for (const auto& sp : layFull.sprites) {
                                        if (sp.id == "reticle_primary") {
                                            foundReticle = true;
                                            reticleRight = sp.rect.x + sp.rect.w;
                                        } else if (sp.id.rfind("hud_crosshair_", 0) == 0) {
                                            ++barSegCount;
                                            barRect.x = std::min(barRect.x, sp.rect.x);
                                            barRect.y = std::min(barRect.y, sp.rect.y);
                                            barRight = std::max(barRight, sp.rect.x + sp.rect.w);
                                            barBottom = std::max(barBottom, sp.rect.y + sp.rect.h);
                                        } else if (sp.id == "compass_blip_raptor_1") {
                                            ++compassBlipCount;
                                            compassBlipRect = sp.rect;
                                        } else if (sp.id == "radar_blip_raptor_1") {
                                            ++radarBlipCount;
                                            radarBlipRect = sp.rect;
                                        }
                                    }
                                    barRect.w = (barRight > barRect.x) ? (barRight - barRect.x) : 0.0f;
                                    barRect.h = (barBottom > barRect.y) ? (barBottom - barRect.y) : 0.0f;

                                    pp::hud::HudFrameOutput fLow{};
                                    fLow.baseLayout = layLow;
                                    fLow.mergedSprites = layLow.sprites;
                                    fLow.mergedTexts = layLow.texts;
                                    const pp::hud::HudOverlayDrawList dlLow =
                                        pp::hud::buildHudOverlayDrawList(fLow, 640.0f, 480.0f);

                                    pp::hud::HudFrameOutput fFull{};
                                    fFull.baseLayout = layFull;
                                    fFull.mergedSprites = layFull.sprites;
                                    fFull.mergedTexts = layFull.texts;
                                    const pp::hud::HudOverlayDrawList dlFull =
                                        pp::hud::buildHudOverlayDrawList(fFull, 640.0f, 480.0f);

                                    auto captureBarRgba = [&](const pp::hud::HudOverlayDrawList& dl,
                                                              std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hr =
                                            cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dl);
                                        if (FAILED(hr)) return hr;
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE m{};
                                        const HRESULT mhr = warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                        if (FAILED(mhr)) return mhr;
                                        outBuf.resize(640u * 480u * 4u);
                                        for (std::uint32_t y = 0u; y < 480u; ++y) {
                                            const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                              static_cast<std::size_t>(y) * m.RowPitch;
                                            std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                        src, 640u * 4u);
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        return S_OK;
                                    };

                                    std::vector<std::uint8_t> bufLow, bufFull;
                                    const HRESULT hrLow = captureBarRgba(dlLow, bufLow);
                                    const HRESULT hrFull = captureBarRgba(dlFull, bufFull);

                                    auto rectDiffCount = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                        if (bufLow.empty() || bufFull.empty()) return 0u;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        std::uint32_t diffs = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (bufLow[idx + 0u] != bufFull[idx + 0u] ||
                                                    bufLow[idx + 1u] != bufFull[idx + 1u] ||
                                                    bufLow[idx + 2u] != bufFull[idx + 2u]) {
                                                    ++diffs;
                                                }
                                            }
                                        }
                                        return diffs;
                                    };

                                    const std::uint32_t barDiff = rectDiffCount(barRect);
                                    const std::uint32_t compassBlipDiff = rectDiffCount(compassBlipRect);
                                    const std::uint32_t radarBlipDiff = rectDiffCount(radarBlipRect);
                                    const bool barClearOfReticle = foundReticle && (barRect.x > reticleRight + 1.0f);

                                    std::cout << "CROSSHAIR_BAR_BLIPS_640_PIXEL_CHECK segs=" << barSegCount
                                              << " barDiff=" << barDiff
                                              << " clearOfReticle=" << (barClearOfReticle ? 1 : 0)
                                              << " compassBlipDiff=" << compassBlipDiff
                                              << " radarBlipDiff=" << radarBlipDiff << "\n";
                                    check(SUCCEEDED(hrLow) && SUCCEEDED(hrFull) && barSegCount == 10u &&
                                              barClearOfReticle && barDiff > 40u,
                                          "10-segment hud_crosshair bar renders clear of reticle and updates pixels with value at 640x480");
                                    check(compassBlipCount == 1u && radarBlipCount == 1u &&
                                              compassBlipDiff > 10u && radarBlipDiff > 10u,
                                          "authentic tsu_blip markers render on both compass dial and radar disc at 640x480");
                                }

                                // 640x480 pixel check: hud_time timer ticks inside screens.scr:hudtime,
                                // tsu_beam additive sweep rotates inside the TSU radar disc, and
                                // reticle_primary shifts RGB channels between crosshair_green and crosshair_red.
                                {
                                    pp::hud::HudConfig rtCfg{};
                                    rtCfg.viewportWidth = 640.0f;
                                    rtCfg.viewportHeight = 480.0f;
                                    rtCfg.clHud = true;
                                    rtCfg.showRadarDisc = true;
                                    rtCfg.clShowWind = true;

                                    pp::hud::HudSnapshot snapA{};
                                    snapA.viewerYawDeg = 0.0f;
                                    snapA.reticleMode = pp::hud::ReticleMode::Default;
                                    snapA.reticleColor = pp::hud::ReticleColor::Green;
                                    snapA.showHudTime = true;
                                    snapA.missionTimeSeconds = 125.0f; // 02:05, beam = 90 deg
                                    snapA.vitals.health = 100.0f;
                                    snapA.vitals.maxHealth = 100.0f;
                                    snapA.vitals.stamina = 100.0f;
                                    snapA.vitals.maxStamina = 100.0f;

                                    pp::hud::HudSnapshot snapB = snapA;
                                    snapB.reticleColor = pp::hud::ReticleColor::Red;
                                    snapB.missionTimeSeconds = 126.0f; // 02:06, beam = 180 deg

                                    const pp::hud::HudLayout layA = pp::hud::computeHudLayout(rtCfg, snapA);
                                    const pp::hud::HudLayout layB = pp::hud::computeHudLayout(rtCfg, snapB);

                                    bool foundTime = false;
                                    bool foundBeam = false;
                                    bool foundReticle = false;
                                    pp::hud::HudRect beamRect{};
                                    pp::hud::HudRect reticleRect{};
                                    for (const auto& sp : layA.sprites) {
                                        if (sp.id == "radar_disc_beam") {
                                            foundBeam = true;
                                            beamRect = sp.rect;
                                        } else if (sp.id == "reticle_primary") {
                                            foundReticle = true;
                                            reticleRect = sp.rect;
                                        }
                                    }
                                    for (const auto& tx : layA.texts) {
                                        if (tx.id == "hud_time" && tx.text == "02:05") {
                                            foundTime = true;
                                        }
                                    }
                                    const pp::hud::HudRect timeRect = layA.anchors.hudTime;
                                    const bool timeClearOfRadar =
                                        (timeRect.x + timeRect.w <= beamRect.x) ||
                                        (timeRect.x >= beamRect.x + beamRect.w) ||
                                        (timeRect.y + timeRect.h <= beamRect.y) ||
                                        (timeRect.y >= beamRect.y + beamRect.h);

                                    pp::hud::HudFrameOutput fA{};
                                    fA.baseLayout = layA;
                                    fA.mergedSprites = layA.sprites;
                                    fA.mergedTexts = layA.texts;
                                    const pp::hud::HudOverlayDrawList dlA =
                                        pp::hud::buildHudOverlayDrawList(fA, 640.0f, 480.0f);

                                    pp::hud::HudFrameOutput fB{};
                                    fB.baseLayout = layB;
                                    fB.mergedSprites = layB.sprites;
                                    fB.mergedTexts = layB.texts;
                                    const pp::hud::HudOverlayDrawList dlB =
                                        pp::hud::buildHudOverlayDrawList(fB, 640.0f, 480.0f);

                                    auto captureRtRgba = [&](const pp::hud::HudOverlayDrawList& dl,
                                                             std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hr =
                                            cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dl);
                                        if (FAILED(hr)) return hr;
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE m{};
                                        const HRESULT mhr = warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                        if (FAILED(mhr)) return mhr;
                                        outBuf.resize(640u * 480u * 4u);
                                        for (std::uint32_t y = 0u; y < 480u; ++y) {
                                            const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                              static_cast<std::size_t>(y) * m.RowPitch;
                                            std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                        src, 640u * 4u);
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        return S_OK;
                                    };

                                    std::vector<std::uint8_t> bufA, bufB;
                                    const HRESULT hrA = captureRtRgba(dlA, bufA);
                                    const HRESULT hrB = captureRtRgba(dlB, bufB);

                                    auto rectDiff = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                        if (bufA.empty() || bufB.empty()) return 0u;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        std::uint32_t diffs = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (bufA[idx + 0u] != bufB[idx + 0u] ||
                                                    bufA[idx + 1u] != bufB[idx + 1u] ||
                                                    bufA[idx + 2u] != bufB[idx + 2u]) {
                                                    ++diffs;
                                                }
                                            }
                                        }
                                        return diffs;
                                    };

                                    long long sumRedDelta = 0;
                                    long long sumGreenDelta = 0;
                                    if (!bufA.empty() && !bufB.empty() && foundReticle) {
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, reticleRect.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, reticleRect.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(reticleRect.x + reticleRect.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(reticleRect.y + reticleRect.h)));
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                sumRedDelta += static_cast<int>(bufB[idx + 0u]) - static_cast<int>(bufA[idx + 0u]);
                                                sumGreenDelta += static_cast<int>(bufB[idx + 1u]) - static_cast<int>(bufA[idx + 1u]);
                                            }
                                        }
                                    }

                                    const std::uint32_t timeDiff = rectDiff(timeRect);
                                    const std::uint32_t beamDiff = rectDiff(beamRect);
                                    const std::uint32_t reticleDiff = rectDiff(reticleRect);

                                    std::cout << "TIME_BEAM_RETICLE_640_PIXEL_CHECK timeDiff=" << timeDiff
                                              << " timeClearOfRadar=" << (timeClearOfRadar ? 1 : 0)
                                              << " beamDiff=" << beamDiff
                                              << " reticleDiff=" << reticleDiff
                                              << " dR=" << sumRedDelta
                                              << " dG=" << sumGreenDelta << "\n";
                                    check(SUCCEEDED(hrA) && SUCCEEDED(hrB) && foundTime && timeClearOfRadar && timeDiff > 10u,
                                          "hud_time renders authentic glyphs inside screens.scr:hudtime and updates with mission time at 640x480");
                                    check(foundBeam && beamDiff > 50u,
                                          "tsu_beam additive sweep rotates inside TSU radar disc with mission time at 640x480");
                                    check(foundReticle && reticleDiff > 50u && sumRedDelta > 0 && sumGreenDelta < 0,
                                          "reticle_primary switches pixels from crosshair_green to crosshair_red at 640x480");
                                }

                                // 640x480 vitals/scent pixel check: health & stamina bar fills drop visibly,
                                // hud_cover_scent renders clear of radar disc and hud_health_icon, and
                                // 1024x768 hiresbinoc target telemetry + hud_area_limits render with zero overlap.
                                {
                                    pp::hud::HudConfig vsCfg{};
                                    vsCfg.viewportWidth = 640.0f;
                                    vsCfg.viewportHeight = 480.0f;
                                    vsCfg.clHud = true;
                                    vsCfg.showRadarDisc = true;
                                    vsCfg.clShowWind = true;

                                    pp::hud::HudSnapshot snapFull{};
                                    snapFull.viewerYawDeg = 0.0f;
                                    snapFull.vitals.health = 100.0f;
                                    snapFull.vitals.maxHealth = 100.0f;
                                    snapFull.vitals.stamina = 100.0f;
                                    snapFull.vitals.maxStamina = 100.0f;
                                    snapFull.vitals.coverScentActive = false;
                                    snapFull.vitals.coverScentRemaining = 0.0f;

                                    pp::hud::HudSnapshot snapLow = snapFull;
                                    snapLow.vitals.health = 35.0f;
                                    snapLow.vitals.stamina = 20.0f;
                                    snapLow.vitals.coverScentActive = true;
                                    snapLow.vitals.coverScentRemaining = 0.75f;

                                    const pp::hud::HudLayout layFull = pp::hud::computeHudLayout(vsCfg, snapFull);
                                    const pp::hud::HudLayout layLow = pp::hud::computeHudLayout(vsCfg, snapLow);

                                    bool foundHealthBg = false;
                                    bool foundStaminaBg = false;
                                    bool foundHealthIcon = false;
                                    bool foundRadarBg = false;
                                    bool foundScent = false;
                                    pp::hud::HudRect healthBgRect{};
                                    pp::hud::HudRect staminaBgRect{};
                                    pp::hud::HudRect healthIconRect{};
                                    pp::hud::HudRect radarBgRect{};
                                    pp::hud::HudRect scentRect{};
                                    for (const auto& sp : layLow.sprites) {
                                        if (sp.id == "hud_health_bar_bg") {
                                            foundHealthBg = true;
                                            healthBgRect = sp.rect;
                                        } else if (sp.id == "hud_stamina_bar_bg") {
                                            foundStaminaBg = true;
                                            staminaBgRect = sp.rect;
                                        } else if (sp.id == "hud_health_icon") {
                                            foundHealthIcon = true;
                                            healthIconRect = sp.rect;
                                        } else if (sp.id == "radar_disc_bg") {
                                            foundRadarBg = true;
                                            radarBgRect = sp.rect;
                                        } else if (sp.id == "hud_cover_scent") {
                                            foundScent = true;
                                            scentRect = sp.rect;
                                        }
                                    }
                                    auto rectsDisjoint = [](const pp::hud::HudRect& a, const pp::hud::HudRect& b) -> bool {
                                        return (a.x + a.w <= b.x) || (a.x >= b.x + b.w) ||
                                               (a.y + a.h <= b.y) || (a.y >= b.y + b.h);
                                    };
                                    const bool scentClearOfHealth = foundScent && foundHealthIcon &&
                                                                    rectsDisjoint(scentRect, healthIconRect);
                                    const bool scentClearOfRadar = foundScent && foundRadarBg &&
                                                                   rectsDisjoint(scentRect, radarBgRect);

                                    pp::hud::HudFrameOutput fFull{};
                                    fFull.baseLayout = layFull;
                                    fFull.mergedSprites = layFull.sprites;
                                    fFull.mergedTexts = layFull.texts;
                                    const pp::hud::HudOverlayDrawList dlFull =
                                        pp::hud::buildHudOverlayDrawList(fFull, 640.0f, 480.0f);

                                    pp::hud::HudFrameOutput fLow{};
                                    fLow.baseLayout = layLow;
                                    fLow.mergedSprites = layLow.sprites;
                                    fLow.mergedTexts = layLow.texts;
                                    const pp::hud::HudOverlayDrawList dlLow =
                                        pp::hud::buildHudOverlayDrawList(fLow, 640.0f, 480.0f);

                                    auto captureRt640 = [&](const pp::hud::HudOverlayDrawList& dl,
                                                            std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hr =
                                            cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dl);
                                        if (FAILED(hr)) return hr;
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE m{};
                                        const HRESULT mhr = warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                        if (FAILED(mhr)) return mhr;
                                        outBuf.resize(640u * 480u * 4u);
                                        for (std::uint32_t y = 0u; y < 480u; ++y) {
                                            const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                              static_cast<std::size_t>(y) * m.RowPitch;
                                            std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                        src, 640u * 4u);
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        return S_OK;
                                    };

                                    std::vector<std::uint8_t> bufFull, bufLow;
                                    const HRESULT hrFull = captureRt640(dlFull, bufFull);
                                    const HRESULT hrLow = captureRt640(dlLow, bufLow);
                                    auto diffRect640 = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                        if (bufFull.empty() || bufLow.empty()) return 0u;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        std::uint32_t diffs = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (bufFull[idx + 0u] != bufLow[idx + 0u] ||
                                                    bufFull[idx + 1u] != bufLow[idx + 1u] ||
                                                    bufFull[idx + 2u] != bufLow[idx + 2u]) {
                                                    ++diffs;
                                                }
                                            }
                                        }
                                        return diffs;
                                    };

                                    const std::uint32_t healthDiff = diffRect640(healthBgRect);
                                    const std::uint32_t staminaDiff = diffRect640(staminaBgRect);
                                    const std::uint32_t scentDiff = diffRect640(scentRect);

                                    // 1024x768 hiresbinoc + hud_area_limits pixel check.
                                    pp::hud::HudConfig hiCfg{};
                                    hiCfg.viewportWidth = 1024.0f;
                                    hiCfg.viewportHeight = 768.0f;
                                    hiCfg.clHud = true;
                                    hiCfg.showRadarDisc = true;
                                    hiCfg.clShowWind = true;

                                    pp::hud::HudSnapshot hiNoBinoc{};
                                    hiNoBinoc.viewerYawDeg = 0.0f;
                                    hiNoBinoc.vitals.health = 100.0f;
                                    hiNoBinoc.vitals.maxHealth = 100.0f;
                                    hiNoBinoc.vitals.stamina = 100.0f;
                                    hiNoBinoc.vitals.maxStamina = 100.0f;

                                    pp::hud::HudSnapshot hiBinoc = hiNoBinoc;
                                    hiBinoc.reticleMode = pp::hud::ReticleMode::Binoculars;
                                    hiBinoc.binocTarget.active = true;
                                    hiBinoc.binocTarget.targetName = "T-REX";
                                    hiBinoc.binocTarget.distanceMeters = 142.0f;
                                    hiBinoc.binocTarget.bearingDeg = 25.0f;
                                    hiBinoc.binocTarget.zoomFactor = 4.0f;
                                    hiBinoc.areaLimitations.valid = true;
                                    hiBinoc.areaLimitations.visionPct = 85.0f;
                                    hiBinoc.areaLimitations.scentPct = 60.0f;
                                    hiBinoc.areaLimitations.soundPct = 40.0f;

                                    const pp::hud::HudLayout hiLayOff = pp::hud::computeHudLayout(hiCfg, hiNoBinoc);
                                    const pp::hud::HudLayout hiLayOn = pp::hud::computeHudLayout(hiCfg, hiBinoc);
                                    const pp::hud::HudRect binocRect = hiLayOn.anchors.binocInfo;
                                    bool foundBinocBg = false;
                                    bool foundBinocTarget = false;
                                    bool foundBinocRange = false;
                                    bool foundAreaText = false;
                                    pp::hud::HudRect areaRect{};
                                    for (const auto& sp : hiLayOn.sprites) {
                                        if (sp.id == "hud_binoc_bg") {
                                            foundBinocBg = true;
                                        }
                                    }
                                    for (const auto& tx : hiLayOn.texts) {
                                        if (tx.id == "hud_binoc_target" && tx.text == "T-REX") {
                                            foundBinocTarget = true;
                                        } else if (tx.id == "hud_binoc_range") {
                                            foundBinocRange = true;
                                        } else if (tx.id == "hud_area_limits") {
                                            foundAreaText = true;
                                            areaRect = {tx.x, tx.y, hiCfg.font.measureTextWidth(tx.text),
                                                        hiCfg.font.glyphHeight};
                                        }
                                    }
                                    const bool binocClearOfArea = foundBinocBg && foundAreaText &&
                                                                  rectsDisjoint(binocRect, areaRect);

                                    D3D11_TEXTURE2D_DESC rtHiDesc{};
                                    rtHiDesc.Width = 1024u;
                                    rtHiDesc.Height = 768u;
                                    rtHiDesc.MipLevels = 1u;
                                    rtHiDesc.ArraySize = 1u;
                                    rtHiDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                                    rtHiDesc.SampleDesc.Count = 1u;
                                    rtHiDesc.Usage = D3D11_USAGE_DEFAULT;
                                    rtHiDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

                                    D3D11_TEXTURE2D_DESC stageHiDesc = rtHiDesc;
                                    stageHiDesc.Usage = D3D11_USAGE_STAGING;
                                    stageHiDesc.BindFlags = 0u;
                                    stageHiDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                                    pp::d3d11::ComRef<ID3D11Texture2D> rtHi, stageHi;
                                    pp::d3d11::ComRef<ID3D11RenderTargetView> rtvHi;
                                    HRESULT hrHi = warpDevice->CreateTexture2D(&rtHiDesc, nullptr, rtHi.put());
                                    if (SUCCEEDED(hrHi)) {
                                        hrHi = warpDevice->CreateTexture2D(&stageHiDesc, nullptr, stageHi.put());
                                    }
                                    if (SUCCEEDED(hrHi)) {
                                        hrHi = warpDevice->CreateRenderTargetView(rtHi.get(), nullptr, rtvHi.put());
                                    }
                                    std::uint32_t hiresBinocDiff = 0u;
                                    std::uint32_t hiresAreaDiff = 0u;
                                    if (SUCCEEDED(hrHi)) {
                                        pp::hud::HudFrameOutput fHiOff{};
                                        fHiOff.baseLayout = hiLayOff;
                                        fHiOff.mergedSprites = hiLayOff.sprites;
                                        fHiOff.mergedTexts = hiLayOff.texts;
                                        const pp::hud::HudOverlayDrawList dlHiOff =
                                            pp::hud::buildHudOverlayDrawList(fHiOff, 1024.0f, 768.0f);

                                        pp::hud::HudFrameOutput fHiOn{};
                                        fHiOn.baseLayout = hiLayOn;
                                        fHiOn.mergedSprites = hiLayOn.sprites;
                                        fHiOn.mergedTexts = hiLayOn.texts;
                                        const pp::hud::HudOverlayDrawList dlHiOn =
                                            pp::hud::buildHudOverlayDrawList(fHiOn, 1024.0f, 768.0f);

                                        auto captureRt1024 = [&](const pp::hud::HudOverlayDrawList& dl,
                                                                 std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                            warpContext->ClearRenderTargetView(rtvHi.get(), cbBgColor);
                                            const HRESULT hr =
                                                cleanHook.overlay().draw(submitter, rtvHi.get(), 1024.0f, 768.0f, dl);
                                            if (FAILED(hr)) return hr;
                                            warpContext->CopyResource(stageHi.get(), rtHi.get());
                                            D3D11_MAPPED_SUBRESOURCE m{};
                                            const HRESULT mhr = warpContext->Map(stageHi.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                            if (FAILED(mhr)) return mhr;
                                            outBuf.resize(1024u * 768u * 4u);
                                            for (std::uint32_t y = 0u; y < 768u; ++y) {
                                                const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                                  static_cast<std::size_t>(y) * m.RowPitch;
                                                std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 1024u * 4u,
                                                            src, 1024u * 4u);
                                            }
                                            warpContext->Unmap(stageHi.get(), 0u);
                                            return S_OK;
                                        };
                                        std::vector<std::uint8_t> bufHiOff, bufHiOn;
                                        const HRESULT h1 = captureRt1024(dlHiOff, bufHiOff);
                                        const HRESULT h2 = captureRt1024(dlHiOn, bufHiOn);
                                        if (SUCCEEDED(h1) && SUCCEEDED(h2)) {
                                            auto diffRect1024 = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                                const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                                const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                                const std::uint32_t x1 = std::min(1024u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                                const std::uint32_t y1 = std::min(768u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                                std::uint32_t diffs = 0u;
                                                for (std::uint32_t y = y0; y < y1; ++y) {
                                                    for (std::uint32_t x = x0; x < x1; ++x) {
                                                        const std::size_t idx = (static_cast<std::size_t>(y) * 1024u + x) * 4u;
                                                        if (bufHiOff[idx + 0u] != bufHiOn[idx + 0u] ||
                                                            bufHiOff[idx + 1u] != bufHiOn[idx + 1u] ||
                                                            bufHiOff[idx + 2u] != bufHiOn[idx + 2u]) {
                                                            ++diffs;
                                                        }
                                                    }
                                                }
                                                return diffs;
                                            };
                                            hiresBinocDiff = diffRect1024(binocRect);
                                            hiresAreaDiff = diffRect1024(areaRect);
                                        } else {
                                            hrHi = FAILED(h1) ? h1 : h2;
                                        }
                                    }

                                    std::cout << "VITALS_SCENT_640_HIRESBINOC_1024_PIXEL_CHECK healthDiff=" << healthDiff
                                              << " staminaDiff=" << staminaDiff
                                              << " scentDiff=" << scentDiff
                                              << " scentClearHealth=" << (scentClearOfHealth ? 1 : 0)
                                              << " scentClearRadar=" << (scentClearOfRadar ? 1 : 0)
                                              << " hiresBinocDiff=" << hiresBinocDiff
                                              << " hiresAreaDiff=" << hiresAreaDiff
                                              << " binocClearArea=" << (binocClearOfArea ? 1 : 0) << "\n";
                                    check(SUCCEEDED(hrFull) && SUCCEEDED(hrLow) &&
                                              foundHealthBg && foundStaminaBg &&
                                              healthDiff > 100u && staminaDiff > 100u,
                                          "Health and stamina bar fills change pixels visibly when vitals drop at 640x480");
                                    check(foundScent && scentClearOfHealth && scentClearOfRadar && scentDiff > 50u,
                                          "hud_cover_scent renders clear of hud_health_icon and radar disc at 640x480");
                                    check(SUCCEEDED(hrHi) && foundBinocBg && foundBinocTarget && foundBinocRange &&
                                              foundAreaText && binocClearOfArea &&
                                              hiresBinocDiff > 200u && hiresAreaDiff > 50u,
                                          "hiresbinoc telemetry and hud_area_limits render with zero overlap at 1024x768");
                                }

                                // 640x480 AudioHudGameLoopHook::onRenderOverlay phase gating (Menu/Playing/Paused)
                                // and 1280x720 widescreen HUD composition pixel check over known background.
                                {
                                    auto countChanged640 = [&](const std::vector<std::uint8_t>& buf) -> std::uint32_t {
                                        if (buf.size() < 640u * 480u * 4u) return 0u;
                                        std::uint32_t diffs = 0u;
                                        for (std::size_t i = 0u; i < 640u * 480u * 4u; i += 4u) {
                                            if (buf[i + 0u] != 32u || buf[i + 1u] != 64u || buf[i + 2u] != 96u) {
                                                ++diffs;
                                            }
                                        }
                                        return diffs;
                                    };
                                    auto capturePhase640 = [&](pp::GameLoopPhase phase,
                                                               std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        pp::GameLoopFrameContext pCtx{};
                                        pCtx.phase = phase;
                                        pCtx.paused = (phase == pp::GameLoopPhase::Paused);
                                        pCtx.viewportWidth = 640u;
                                        pCtx.viewportHeight = 480u;
                                        pCtx.d3dDevice = warpDevice.get();
                                        pCtx.rendererSubmitter = &submitter;
                                        pCtx.backBufferRtv = rtvCb.get();
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        cleanHook.onRenderOverlay(pCtx);
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE m{};
                                        const HRESULT mhr = warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                        if (FAILED(mhr)) return mhr;
                                        outBuf.resize(640u * 480u * 4u);
                                        for (std::uint32_t y = 0u; y < 480u; ++y) {
                                            const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                              static_cast<std::size_t>(y) * m.RowPitch;
                                            std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                        src, 640u * 4u);
                                        }
                                        warpContext->Unmap(stageCb.get(), 0u);
                                        return S_OK;
                                    };

                                    std::vector<std::uint8_t> bufMenu, bufPlaying, bufSummary;
                                    const HRESULT hrMenu = capturePhase640(pp::GameLoopPhase::Menu, bufMenu);
                                    const HRESULT hrPlaying = capturePhase640(pp::GameLoopPhase::Playing, bufPlaying);
                                    const HRESULT hrSummary = capturePhase640(pp::GameLoopPhase::Summary, bufSummary);
                                    const std::uint32_t menuDiff = countChanged640(bufMenu);
                                    const std::uint32_t playingDiff = countChanged640(bufPlaying);
                                    const std::uint32_t summaryDiff = countChanged640(bufSummary);

                                    // 1280x720 widescreen HUD composition pixel check.
                                    pp::hud::HudConfig hdCfg{};
                                    hdCfg.viewportWidth = 1280.0f;
                                    hdCfg.viewportHeight = 720.0f;
                                    hdCfg.clHud = true;
                                    hdCfg.clShowWind = true;
                                    hdCfg.showRadarDisc = true;
                                    hdCfg.clAmmoString = true;

                                    pp::hud::HudSnapshot hdSnap{};
                                    hdSnap.viewerYawDeg = 45.0f;
                                    hdSnap.reticleMode = pp::hud::ReticleMode::Default;
                                    hdSnap.reticleColor = pp::hud::ReticleColor::Green;
                                    hdSnap.weapon.name = "Rifle";
                                    hdSnap.weapon.ammoInMag = 8;
                                    hdSnap.weapon.maxMag = 10;
                                    hdSnap.weapon.ammoReserve = 24;
                                    pp::hud::HudEquipmentSlot eqSlot{};
                                    eqSlot.slotIndex = 0;
                                    eqSlot.name = "Call";
                                    eqSlot.equipped = true;
                                    eqSlot.active = true;
                                    hdSnap.equipment.push_back(eqSlot);
                                    hdSnap.vitals.health = 85.0f;
                                    hdSnap.vitals.maxHealth = 100.0f;
                                    hdSnap.vitals.stamina = 70.0f;
                                    hdSnap.vitals.maxStamina = 100.0f;
                                    hdSnap.vitals.windDirDeg = 180.0f;
                                    hdSnap.vitals.windSpeedMps = pp::hud::mphToMps(12.0f);
                                    hdSnap.showHudTime = true;
                                    hdSnap.missionTimeSeconds = 125.0f;
                                    hdSnap.callboxActive = true;
                                    hdSnap.callboxText = "TARGET SPOTTED";

                                    const pp::hud::HudLayout hdLay = pp::hud::computeHudLayout(hdCfg, hdSnap);
                                    pp::hud::HudFrameOutput fHd{};
                                    fHd.baseLayout = hdLay;
                                    fHd.mergedSprites = hdLay.sprites;
                                    fHd.mergedTexts = hdLay.texts;
                                    const pp::hud::HudOverlayDrawList dlHd =
                                        pp::hud::buildHudOverlayDrawList(fHd, 1280.0f, 720.0f);

                                    auto rectsDisjointHd = [](const pp::hud::HudRect& a, const pp::hud::HudRect& b) -> bool {
                                        return (a.x + a.w <= b.x) || (a.x >= b.x + b.w) ||
                                               (a.y + a.h <= b.y) || (a.y >= b.y + b.h);
                                    };
                                    bool hdHasRadar = false, hdHasCompass = false, hdHasReticle = false;
                                    bool hdHasCallbox = false, hdHasAmmoText = false, hdHasEquip = false;
                                    pp::hud::HudRect hdRadar{}, hdCompass{}, hdReticle{};
                                    pp::hud::HudRect hdCallbox{}, hdAmmoText{}, hdEquip{};
                                    for (const auto& sp : hdLay.sprites) {
                                        if (sp.id == "radar_disc_bg") { hdHasRadar = true; hdRadar = sp.rect; }
                                        else if (sp.id == "hud_compass_strip") { hdHasCompass = true; hdCompass = sp.rect; }
                                        else if (sp.id == "reticle_primary") { hdHasReticle = true; hdReticle = sp.rect; }
                                        else if (sp.id == "hud_callbox_bg") { hdHasCallbox = true; hdCallbox = sp.rect; }
                                    }
                                    for (const auto& tx : hdLay.texts) {
                                        if (tx.id == "hud_ammo_text") {
                                            hdHasAmmoText = true;
                                            hdAmmoText = {tx.x, tx.y, hdCfg.font.measureTextWidth(tx.text), hdCfg.font.glyphHeight};
                                        } else if (tx.id.rfind("hud_equip", 0u) == 0u) {
                                            hdHasEquip = true;
                                            hdEquip = {tx.x, tx.y, hdCfg.font.measureTextWidth(tx.text), hdCfg.font.glyphHeight};
                                        }
                                    }
                                    const bool hdClearAmmo = hdHasCallbox && hdHasAmmoText && rectsDisjointHd(hdCallbox, hdAmmoText);
                                    const bool hdClearEquip = hdHasCallbox && hdHasEquip && rectsDisjointHd(hdCallbox, hdEquip);

                                    D3D11_TEXTURE2D_DESC rtHdDesc{};
                                    rtHdDesc.Width = 1280u;
                                    rtHdDesc.Height = 720u;
                                    rtHdDesc.MipLevels = 1u;
                                    rtHdDesc.ArraySize = 1u;
                                    rtHdDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                                    rtHdDesc.SampleDesc.Count = 1u;
                                    rtHdDesc.Usage = D3D11_USAGE_DEFAULT;
                                    rtHdDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

                                    D3D11_TEXTURE2D_DESC stageHdDesc = rtHdDesc;
                                    stageHdDesc.Usage = D3D11_USAGE_STAGING;
                                    stageHdDesc.BindFlags = 0u;
                                    stageHdDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

                                    pp::d3d11::ComRef<ID3D11Texture2D> rtHd, stageHd;
                                    pp::d3d11::ComRef<ID3D11RenderTargetView> rtvHd;
                                    HRESULT hrHd = warpDevice->CreateTexture2D(&rtHdDesc, nullptr, rtHd.put());
                                    if (SUCCEEDED(hrHd)) hrHd = warpDevice->CreateTexture2D(&stageHdDesc, nullptr, stageHd.put());
                                    if (SUCCEEDED(hrHd)) hrHd = warpDevice->CreateRenderTargetView(rtHd.get(), nullptr, rtvHd.put());

                                    std::uint32_t hdRadarDiff = 0u, hdCompassDiff = 0u, hdReticleDiff = 0u, hdCallboxDiff = 0u;
                                    if (SUCCEEDED(hrHd)) {
                                        warpContext->ClearRenderTargetView(rtvHd.get(), cbBgColor);
                                        hrHd = cleanHook.overlay().draw(submitter, rtvHd.get(), 1280.0f, 720.0f, dlHd);
                                        if (SUCCEEDED(hrHd)) {
                                            warpContext->CopyResource(stageHd.get(), rtHd.get());
                                            D3D11_MAPPED_SUBRESOURCE m{};
                                            hrHd = warpContext->Map(stageHd.get(), 0u, D3D11_MAP_READ, 0u, &m);
                                            if (SUCCEEDED(hrHd)) {
                                                auto countRectHd = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                                    const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                                    const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                                    const std::uint32_t x1 = std::min(1280u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                                    const std::uint32_t y1 = std::min(720u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                                    std::uint32_t diffs = 0u;
                                                    for (std::uint32_t y = y0; y < y1; ++y) {
                                                        const auto* row = static_cast<const std::uint8_t*>(m.pData) +
                                                                          static_cast<std::size_t>(y) * m.RowPitch;
                                                        for (std::uint32_t x = x0; x < x1; ++x) {
                                                            const std::size_t idx = static_cast<std::size_t>(x) * 4u;
                                                            if (row[idx + 0u] != 32u || row[idx + 1u] != 64u || row[idx + 2u] != 96u) {
                                                                ++diffs;
                                                            }
                                                        }
                                                    }
                                                    return diffs;
                                                };
                                                hdRadarDiff = countRectHd(hdRadar);
                                                hdCompassDiff = countRectHd(hdCompass);
                                                hdReticleDiff = countRectHd(hdReticle);
                                                hdCallboxDiff = countRectHd(hdCallbox);
                                                warpContext->Unmap(stageHd.get(), 0u);
                                            }
                                        }
                                    }

                                    std::cout << "PHASE_GATE_640_HUD_1280X720_PIXEL_CHECK menuDiff=" << menuDiff
                                              << " playingDiff=" << playingDiff
                                              << " summaryDiff=" << summaryDiff
                                              << " hdRadarDiff=" << hdRadarDiff
                                              << " hdCompassDiff=" << hdCompassDiff
                                              << " hdReticleDiff=" << hdReticleDiff
                                              << " hdCallboxDiff=" << hdCallboxDiff
                                              << " hdClearAmmo=" << (hdClearAmmo ? 1 : 0)
                                              << " hdClearEquip=" << (hdClearEquip ? 1 : 0) << "\n";
                                    check(SUCCEEDED(hrMenu) && SUCCEEDED(hrPlaying) && SUCCEEDED(hrSummary) &&
                                              menuDiff == 0u && summaryDiff == 0u && playingDiff > 5000u,
                                          "onRenderOverlay draws HUD pixels in Playing and suppresses them in Menu/Summary");
                                    check(SUCCEEDED(hrHd) && hdHasRadar && hdHasCompass && hdHasReticle &&
                                              hdHasCallbox && hdClearAmmo && hdClearEquip &&
                                              hdRadarDiff > 500u && hdCompassDiff > 100u &&
                                              hdReticleDiff > 50u && hdCallboxDiff > 200u,
                                          "1280x720 widescreen HUD renders radar, compass, reticle, and callbox clear of ammo/equip");

                                    // Paused phase visibility, suppressOverlay gating, cl_hud=0 suppression,
                                    // and 1280x720 hud_time / hud_health_bar pixel check.
                                    std::vector<std::uint8_t> bufPaused, bufSuppressed, bufRestored;
                                    const HRESULT hrPaused = capturePhase640(pp::GameLoopPhase::Paused, bufPaused);
                                    cleanHook.setSuppressOverlay(true);
                                    const HRESULT hrSuppressed = capturePhase640(pp::GameLoopPhase::Playing, bufSuppressed);
                                    cleanHook.setSuppressOverlay(false);
                                    const HRESULT hrRestored = capturePhase640(pp::GameLoopPhase::Playing, bufRestored);
                                    const std::uint32_t pausedDiff = countChanged640(bufPaused);
                                    const std::uint32_t suppressedDiff = countChanged640(bufSuppressed);
                                    const std::uint32_t restoredDiff = countChanged640(bufRestored);

                                    pp::hud::HudConfig offCfg{};
                                    offCfg.viewportWidth = 640.0f;
                                    offCfg.viewportHeight = 480.0f;
                                    offCfg.clHud = false;
                                    const pp::hud::HudLayout offLay = pp::hud::computeHudLayout(offCfg, hdSnap);
                                    pp::hud::HudFrameOutput fOff{};
                                    fOff.baseLayout = offLay;
                                    fOff.mergedSprites = offLay.sprites;
                                    fOff.mergedTexts = offLay.texts;
                                    const pp::hud::HudOverlayDrawList dlOff =
                                        pp::hud::buildHudOverlayDrawList(fOff, 640.0f, 480.0f);
                                    warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                    const HRESULT hrOff = cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dlOff);
                                    std::uint32_t clHudOffDiff = 0u;
                                    if (SUCCEEDED(hrOff)) {
                                        warpContext->CopyResource(stageCb.get(), rtCb.get());
                                        D3D11_MAPPED_SUBRESOURCE mOff{};
                                        if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &mOff))) {
                                            std::vector<std::uint8_t> bufOff(640u * 480u * 4u);
                                            for (std::uint32_t y = 0u; y < 480u; ++y) {
                                                const auto* src = static_cast<const std::uint8_t*>(mOff.pData) +
                                                                  static_cast<std::size_t>(y) * mOff.RowPitch;
                                                std::memcpy(bufOff.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                            src, 640u * 4u);
                                            }
                                            warpContext->Unmap(stageCb.get(), 0u);
                                            clHudOffDiff = countChanged640(bufOff);
                                        }
                                    }

                                    bool hdHasTime = false, hdHasHealthBar = false;
                                    pp::hud::HudRect hdTimeRect{}, hdHealthBarRect{};
                                    for (const auto& sp : hdLay.sprites) {
                                        if (sp.id == "hud_health_bar_fill") {
                                            hdHasHealthBar = true;
                                            hdHealthBarRect = sp.rect;
                                        }
                                    }
                                    for (const auto& tx : hdLay.texts) {
                                        if (tx.id == "hud_time") {
                                            hdHasTime = true;
                                            hdTimeRect = {tx.x, tx.y, hdCfg.font.measureTextWidth(tx.text), hdCfg.font.glyphHeight};
                                        }
                                    }
                                    const bool hdTimeClear = hdHasTime && hdHasRadar && hdHasCallbox &&
                                                             rectsDisjointHd(hdTimeRect, hdRadar) &&
                                                             rectsDisjointHd(hdTimeRect, hdCallbox);
                                    std::uint32_t hdTimeDiff = 0u, hdHealthDiff = 0u;
                                    if (SUCCEEDED(hrHd)) {
                                        D3D11_MAPPED_SUBRESOURCE mHd{};
                                        if (SUCCEEDED(warpContext->Map(stageHd.get(), 0u, D3D11_MAP_READ, 0u, &mHd))) {
                                            auto countRectHd2 = [&](const pp::hud::HudRect& r) -> std::uint32_t {
                                                const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                                const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                                const std::uint32_t x1 = std::min(1280u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                                const std::uint32_t y1 = std::min(720u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                                std::uint32_t diffs = 0u;
                                                for (std::uint32_t y = y0; y < y1; ++y) {
                                                    const auto* row = static_cast<const std::uint8_t*>(mHd.pData) +
                                                                      static_cast<std::size_t>(y) * mHd.RowPitch;
                                                    for (std::uint32_t x = x0; x < x1; ++x) {
                                                        const std::size_t idx = static_cast<std::size_t>(x) * 4u;
                                                        if (row[idx + 0u] != 32u || row[idx + 1u] != 64u || row[idx + 2u] != 96u) {
                                                            ++diffs;
                                                        }
                                                    }
                                                }
                                                return diffs;
                                            };
                                            hdTimeDiff = countRectHd2(hdTimeRect);
                                            hdHealthDiff = countRectHd2(hdHealthBarRect);
                                            warpContext->Unmap(stageHd.get(), 0u);
                                        }
                                    }

                                    std::cout << "PAUSED_SUPPRESS_CLHUD_640_HD_VITALS_PIXEL_CHECK pausedDiff=" << pausedDiff
                                              << " suppressedDiff=" << suppressedDiff
                                              << " restoredDiff=" << restoredDiff
                                              << " clHudOffDiff=" << clHudOffDiff
                                              << " hdTimeDiff=" << hdTimeDiff
                                              << " hdHealthDiff=" << hdHealthDiff
                                              << " hdTimeClear=" << (hdTimeClear ? 1 : 0) << "\n";
                                    check(SUCCEEDED(hrPaused) && SUCCEEDED(hrSuppressed) && SUCCEEDED(hrRestored) &&
                                              pausedDiff == playingDiff && suppressedDiff == 0u && restoredDiff == playingDiff,
                                          "onRenderOverlay renders HUD in Paused when renderWhenPaused=true and obeys setSuppressOverlay");
                                    check(SUCCEEDED(hrOff) && clHudOffDiff > 0u && clHudOffDiff < playingDiff &&
                                              offLay.texts.empty() && !offLay.sprites.empty() &&
                                              offLay.sprites.size() == offLay.reticle.sprites.size(),
                                          "cl_hud=0 keeps only reticle sprites and suppresses HUD sprites/text at 640x480");
                                    check(SUCCEEDED(hrHd) && hdHasTime && hdHasHealthBar && hdTimeClear &&
                                              hdTimeDiff > 10u && hdHealthDiff > 50u,
                                          "1280x720 hud_time and hud_health_bar_fill render visibly with hud_time clear of radar and callbox");

                                    // Reload text (RELOAD 50%), cvar toggles (cl_ammostring, cl_showwind,
                                    // cl_lgunimage), and showRadarDisc=false wind repositioning at 640x480.
                                    auto renderAndRead640 = [&](const pp::hud::HudConfig& cfg640,
                                                                const pp::hud::HudSnapshot& snap640,
                                                                pp::hud::HudLayout& outLay,
                                                                std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        outLay = pp::hud::computeHudLayout(cfg640, snap640);
                                        pp::hud::HudFrameOutput fo{};
                                        fo.baseLayout = outLay;
                                        fo.mergedSprites = outLay.sprites;
                                        fo.mergedTexts = outLay.texts;
                                        const pp::hud::HudOverlayDrawList dl =
                                            pp::hud::buildHudOverlayDrawList(fo, 640.0f, 480.0f);
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hr = cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dl);
                                        outBuf.clear();
                                        if (SUCCEEDED(hr)) {
                                            warpContext->CopyResource(stageCb.get(), rtCb.get());
                                            D3D11_MAPPED_SUBRESOURCE m{};
                                            if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &m))) {
                                                outBuf.resize(640u * 480u * 4u);
                                                for (std::uint32_t y = 0u; y < 480u; ++y) {
                                                    const auto* src = static_cast<const std::uint8_t*>(m.pData) +
                                                                      static_cast<std::size_t>(y) * m.RowPitch;
                                                    std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                                src, 640u * 4u);
                                                }
                                                warpContext->Unmap(stageCb.get(), 0u);
                                            }
                                        }
                                        return hr;
                                    };
                                    auto countRectBuf640 = [](const std::vector<std::uint8_t>& buf,
                                                              const pp::hud::HudRect& r) -> std::uint32_t {
                                        if (buf.size() < 640u * 480u * 4u) return 0u;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        std::uint32_t diffs = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (buf[idx + 0u] != 32u || buf[idx + 1u] != 64u || buf[idx + 2u] != 96u) {
                                                    ++diffs;
                                                }
                                            }
                                        }
                                        return diffs;
                                    };
                                    auto findSpriteRect = [](const pp::hud::HudLayout& lay, std::string_view id, pp::hud::HudRect& out) -> bool {
                                        for (const auto& sp : lay.sprites) {
                                            if (sp.id == id) {
                                                out = sp.rect;
                                                return true;
                                            }
                                        }
                                        return false;
                                    };
                                    auto findTextRect = [](const pp::hud::HudLayout& lay, const pp::hud::HudConfig& cfg,
                                                           std::string_view id, pp::hud::HudRect& out, std::string& outText) -> bool {
                                        for (const auto& tx : lay.texts) {
                                            if (tx.id == id) {
                                                outText = tx.text;
                                                float maxW = 0.0f;
                                                std::size_t lines = 0u;
                                                std::size_t start = 0u;
                                                for (std::size_t i = 0u; i <= tx.text.size(); ++i) {
                                                    if (i == tx.text.size() || tx.text[i] == '\n') {
                                                        std::size_t end = i;
                                                        if (end > start && tx.text[end - 1u] == '\r') --end;
                                                        const std::string_view ln(tx.text.data() + start, end - start);
                                                        maxW = std::max(maxW, cfg.font.measureTextWidth(ln));
                                                        ++lines;
                                                        start = i + 1u;
                                                    }
                                                }
                                                const float h = (lines > 1u)
                                                    ? static_cast<float>(lines) * cfg.font.lineSpacing
                                                    : cfg.font.glyphHeight;
                                                out = {tx.x, tx.y, maxW, h};
                                                return true;
                                            }
                                        }
                                        return false;
                                    };

                                    pp::hud::HudConfig cvarCfg{};
                                    cvarCfg.viewportWidth = 640.0f;
                                    cvarCfg.viewportHeight = 480.0f;
                                    pp::hud::HudSnapshot reloadSnap = hdSnap;
                                    reloadSnap.weapon.reloading = true;
                                    reloadSnap.weapon.reloadProgress = 0.5f;

                                    pp::hud::HudLayout reloadLay{};
                                    std::vector<std::uint8_t> reloadBuf;
                                    const HRESULT hrReload = renderAndRead640(cvarCfg, reloadSnap, reloadLay, reloadBuf);
                                    pp::hud::HudRect reloadTextRect{}, reloadCallboxRect{}, reloadIconRect{}, reloadWindRect{};
                                    std::string reloadTextStr, reloadWindStr;
                                    const bool hasReloadText = findTextRect(reloadLay, cvarCfg, "hud_ammo_text", reloadTextRect, reloadTextStr);
                                    const bool hasReloadCb = findSpriteRect(reloadLay, "hud_callbox_bg", reloadCallboxRect);
                                    const bool hasReloadIcon = findSpriteRect(reloadLay, "hud_ammo_icon", reloadIconRect);
                                    const bool hasReloadWind = findTextRect(reloadLay, cvarCfg, "hud_wind", reloadWindRect, reloadWindStr);
                                    const std::uint32_t reloadTextDiff = hasReloadText ? countRectBuf640(reloadBuf, reloadTextRect) : 0u;
                                    const bool reloadTextClear = hasReloadText && hasReloadCb && rectsDisjointHd(reloadTextRect, reloadCallboxRect);

                                    // cl_ammostring=false, cl_showwind=false, cl_lgunimage=false
                                    pp::hud::HudConfig hideCfg = cvarCfg;
                                    hideCfg.clAmmoString = false;
                                    hideCfg.clShowWind = false;
                                    hideCfg.clLgunImage = false;
                                    pp::hud::HudLayout hideLay{};
                                    std::vector<std::uint8_t> hideBuf;
                                    const HRESULT hrHide = renderAndRead640(hideCfg, reloadSnap, hideLay, hideBuf);
                                    pp::hud::HudRect dummyRect{};
                                    std::string dummyText;
                                    const bool hideHasAmmoText = findTextRect(hideLay, hideCfg, "hud_ammo_text", dummyRect, dummyText);
                                    const bool hideHasWind = findTextRect(hideLay, hideCfg, "hud_wind", dummyRect, dummyText);
                                    const bool hideHasAmmoIcon = findSpriteRect(hideLay, "hud_ammo_icon", dummyRect);
                                    const std::uint32_t hideAmmoTextDiff = hasReloadText ? countRectBuf640(hideBuf, reloadTextRect) : 0u;
                                    const std::uint32_t hideWindDiff = hasReloadWind ? countRectBuf640(hideBuf, reloadWindRect) : 0u;
                                    const std::uint32_t hideAmmoIconDiff = hasReloadIcon ? countRectBuf640(hideBuf, reloadIconRect) : 0u;

                                    // showRadarDisc=false shifts hud_wind up without overlapping hud_compass_strip
                                    pp::hud::HudConfig noRadarCfg = cvarCfg;
                                    noRadarCfg.showRadarDisc = false;
                                    pp::hud::HudLayout noRadarLay{};
                                    std::vector<std::uint8_t> noRadarBuf;
                                    const HRESULT hrNoRadar = renderAndRead640(noRadarCfg, reloadSnap, noRadarLay, noRadarBuf);
                                    pp::hud::HudRect noRadarWindRect{}, noRadarCompassRect{};
                                    std::string noRadarWindStr;
                                    const bool noRadarHasDisc = findSpriteRect(noRadarLay, "radar_disc_bg", dummyRect);
                                    const bool noRadarHasWind = findTextRect(noRadarLay, noRadarCfg, "hud_wind", noRadarWindRect, noRadarWindStr);
                                    const bool noRadarHasCompass = findSpriteRect(noRadarLay, "hud_compass_strip", noRadarCompassRect);
                                    const std::uint32_t noRadarWindDiff = hasReloadWind && noRadarHasWind
                                        ? countRectBuf640(noRadarBuf, noRadarWindRect) : 0u;
                                    const bool noRadarWindMovedUp = noRadarHasWind && hasReloadWind && noRadarWindRect.y < reloadWindRect.y;
                                    const bool noRadarWindClear = noRadarHasWind && noRadarHasCompass &&
                                                                  rectsDisjointHd(noRadarWindRect, noRadarCompassRect);

                                    std::cout << "RELOAD_CVARS_RADAR_OFF_640_PIXEL_CHECK reloadTextDiff=" << reloadTextDiff
                                              << " reloadTextClear=" << (reloadTextClear ? 1 : 0)
                                              << " hideAmmoTextDiff=" << hideAmmoTextDiff
                                              << " hideWindDiff=" << hideWindDiff
                                              << " hideAmmoIconDiff=" << hideAmmoIconDiff
                                              << " noRadarWindDiff=" << noRadarWindDiff
                                              << " noRadarWindMovedUp=" << (noRadarWindMovedUp ? 1 : 0)
                                              << " noRadarWindClear=" << (noRadarWindClear ? 1 : 0) << "\n";
                                    check(SUCCEEDED(hrReload) && hasReloadText &&
                                              reloadTextStr.find("RELOAD 50%") != std::string::npos &&
                                              reloadTextDiff > 40u && reloadTextClear,
                                          "weapon.reloading renders RELOAD 50% visibly and clear of hud_callbox_bg at 640x480");
                                    check(SUCCEEDED(hrHide) && !hideHasAmmoText && !hideHasWind && !hideHasAmmoIcon &&
                                              hideAmmoTextDiff == 0u && hideWindDiff == 0u && hideAmmoIconDiff == 0u,
                                          "cl_ammostring=0, cl_showwind=0, and cl_lgunimage=0 suppress their pixels at 640x480");
                                    check(SUCCEEDED(hrNoRadar) && !noRadarHasDisc && noRadarHasWind &&
                                              noRadarWindMovedUp && noRadarWindClear && noRadarWindDiff > 40u,
                                          "showRadarDisc=false suppresses radar and shifts hud_wind up clear of hud_compass_strip at 640x480");

                                    // Verify ammo icon variants (Shell/Tranq/Battery), active vs inactive equipment
                                    // badge tint, and showHudTime=false / callboxActive=false suppression at 640x480.
                                    auto rectXorDiff640 = [](const std::vector<std::uint8_t>& a,
                                                             const std::vector<std::uint8_t>& b,
                                                             const pp::hud::HudRect& r) -> std::uint32_t {
                                        if (a.size() < 640u * 480u * 4u || b.size() < 640u * 480u * 4u) return 0u;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        std::uint32_t diffs = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (a[idx + 0u] != b[idx + 0u] || a[idx + 1u] != b[idx + 1u] || a[idx + 2u] != b[idx + 2u]) {
                                                    ++diffs;
                                                }
                                            }
                                        }
                                        return diffs;
                                    };
                                    auto meanGreenMinusRed640 = [](const std::vector<std::uint8_t>& buf,
                                                                   const pp::hud::HudRect& r) -> double {
                                        if (buf.size() < 640u * 480u * 4u) return 0.0;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        double sum = 0.0;
                                        std::uint32_t count = 0u;
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (buf[idx + 0u] != 32u || buf[idx + 1u] != 64u || buf[idx + 2u] != 96u) {
                                                    sum += static_cast<double>(buf[idx + 1u]) - static_cast<double>(buf[idx + 0u]);
                                                    ++count;
                                                }
                                            }
                                        }
                                        return (count > 0u) ? (sum / static_cast<double>(count)) : 0.0;
                                    };

                                    pp::hud::HudSnapshot iconBaseSnap = hdSnap;
                                    iconBaseSnap.weapon.reloading = false;
                                    iconBaseSnap.weapon.ammoIcon = pp::hud::HudAmmoIcon::Bullet;
                                    iconBaseSnap.equipment.clear();
                                    pp::hud::HudEquipmentSlot eqActive{};
                                    eqActive.slotIndex = 0;
                                    eqActive.name = "CALLER";
                                    eqActive.equipped = true;
                                    eqActive.active = true;
                                    pp::hud::HudEquipmentSlot eqIdle{};
                                    eqIdle.slotIndex = 1;
                                    eqIdle.name = "BINOCS";
                                    eqIdle.equipped = true;
                                    eqIdle.active = false;
                                    iconBaseSnap.equipment.push_back(eqActive);
                                    iconBaseSnap.equipment.push_back(eqIdle);

                                    pp::hud::HudLayout bulletLay{};
                                    std::vector<std::uint8_t> bulletBuf;
                                    const HRESULT hrBullet = renderAndRead640(cvarCfg, iconBaseSnap, bulletLay, bulletBuf);
                                    pp::hud::HudRect iconRect{}, eq0Rect{}, eq1Rect{}, timeRect{}, cbRect{};
                                    std::string eq0Str, eq1Str, timeStr;
                                    const bool hasIconRect = findSpriteRect(bulletLay, "hud_ammo_icon", iconRect);
                                    const bool hasEq0 = findTextRect(bulletLay, cvarCfg, "hud_equip_0", eq0Rect, eq0Str);
                                    const bool hasEq1 = findTextRect(bulletLay, cvarCfg, "hud_equip_1", eq1Rect, eq1Str);
                                    const bool hasTimeBase = findTextRect(bulletLay, cvarCfg, "hud_time", timeRect, timeStr);
                                    const bool hasCbBase = findSpriteRect(bulletLay, "hud_callbox_bg", cbRect);
                                    const std::uint32_t bulletIconDiff = hasIconRect ? countRectBuf640(bulletBuf, iconRect) : 0u;
                                    const std::uint32_t eq0Diff = hasEq0 ? countRectBuf640(bulletBuf, eq0Rect) : 0u;
                                    const std::uint32_t eq1Diff = hasEq1 ? countRectBuf640(bulletBuf, eq1Rect) : 0u;
                                    const double eq0GMR = hasEq0 ? meanGreenMinusRed640(bulletBuf, eq0Rect) : 0.0;
                                    const double eq1GMR = hasEq1 ? meanGreenMinusRed640(bulletBuf, eq1Rect) : 0.0;
                                    const bool eqClear = hasEq0 && hasEq1 && rectsDisjointHd(eq0Rect, eq1Rect) &&
                                                         (!hasCbBase || (rectsDisjointHd(eq0Rect, cbRect) && rectsDisjointHd(eq1Rect, cbRect)));

                                    auto testAmmoVariant = [&](pp::hud::HudAmmoIcon variant, std::uint32_t& outDiff, std::uint32_t& outVsBullet) {
                                        pp::hud::HudSnapshot s = iconBaseSnap;
                                        s.weapon.ammoIcon = variant;
                                        pp::hud::HudLayout l{};
                                        std::vector<std::uint8_t> b;
                                        const HRESULT hr = renderAndRead640(cvarCfg, s, l, b);
                                        outDiff = (SUCCEEDED(hr) && hasIconRect) ? countRectBuf640(b, iconRect) : 0u;
                                        outVsBullet = (SUCCEEDED(hr) && hasIconRect) ? rectXorDiff640(bulletBuf, b, iconRect) : 0u;
                                    };
                                    std::uint32_t shellDiff = 0u, shellVsBullet = 0u;
                                    std::uint32_t tranqDiff = 0u, tranqVsBullet = 0u;
                                    std::uint32_t batteryDiff = 0u, batteryVsBullet = 0u;
                                    testAmmoVariant(pp::hud::HudAmmoIcon::Shell, shellDiff, shellVsBullet);
                                    testAmmoVariant(pp::hud::HudAmmoIcon::Tranq, tranqDiff, tranqVsBullet);
                                    testAmmoVariant(pp::hud::HudAmmoIcon::Battery, batteryDiff, batteryVsBullet);

                                    // Verify showHudTime=false and callboxActive=false suppress pixels.
                                    pp::hud::HudSnapshot suppressedSnap = iconBaseSnap;
                                    suppressedSnap.showHudTime = false;
                                    suppressedSnap.callboxActive = false;
                                    pp::hud::HudLayout suppressedLay{};
                                    std::vector<std::uint8_t> suppressedBuf;
                                    const HRESULT hrSuppTimeCb = renderAndRead640(cvarCfg, suppressedSnap, suppressedLay, suppressedBuf);
                                    const bool suppHasTime = findTextRect(suppressedLay, cvarCfg, "hud_time", dummyRect, dummyText);
                                    const bool suppHasCb = findSpriteRect(suppressedLay, "hud_callbox_bg", dummyRect);
                                    const std::uint32_t suppTimeDiff = hasTimeBase ? countRectBuf640(suppressedBuf, timeRect) : 0u;
                                    const std::uint32_t suppCbDiff = hasCbBase ? countRectBuf640(suppressedBuf, cbRect) : 0u;

                                    std::cout << "AMMO_ICONS_EQUIP_SUPPRESS_640_PIXEL_CHECK bullet=" << bulletIconDiff
                                              << " shell=" << shellDiff << "(vsB=" << shellVsBullet << ")"
                                              << " tranq=" << tranqDiff << "(vsB=" << tranqVsBullet << ")"
                                              << " battery=" << batteryDiff << "(vsB=" << batteryVsBullet << ")"
                                              << " eq0Diff=" << eq0Diff << " eq1Diff=" << eq1Diff
                                              << " eq0GMR=" << eq0GMR << " eq1GMR=" << eq1GMR
                                              << " eqClear=" << (eqClear ? 1 : 0)
                                              << " suppTimeDiff=" << suppTimeDiff
                                              << " suppCbDiff=" << suppCbDiff << "\n";
                                    check(SUCCEEDED(hrBullet) && hasIconRect && bulletIconDiff > 20u &&
                                              shellDiff > 20u && tranqDiff > 20u && batteryDiff > 20u &&
                                              (shellVsBullet > 0u || tranqVsBullet > 0u || batteryVsBullet > 0u),
                                          "hud_ammo_icon Bullet/Shell/Tranq/Battery render visibly with distinct art at 640x480");
                                    check(hasEq0 && hasEq1 && eq0Diff > 20u && eq1Diff > 20u &&
                                              eq0GMR > eq1GMR + 15.0 && eqClear,
                                          "active hud_equip_0 renders greener than inactive hud_equip_1 and stays clear of callbox at 640x480");
                                    check(SUCCEEDED(hrSuppTimeCb) && !suppHasTime && !suppHasCb &&
                                              suppTimeDiff == 0u && suppCbDiff == 0u,
                                          "showHudTime=false and callboxActive=false suppress their pixels at 640x480");

                                    // Verify HurtFlash full-screen red wash, NightVision additive green wash,
                                    // and Scope/Binoculars centered reticle substitution (no opaque UV atlas).
                                    auto renderAndRead640Ex = [&](const pp::hud::HudConfig& cfgEx,
                                                                  const pp::hud::HudSnapshot& snapEx,
                                                                  bool nvgActive,
                                                                  float hurtAlpha,
                                                                  std::vector<std::uint8_t>& outBuf) -> HRESULT {
                                        const pp::hud::HudLayout layEx = pp::hud::computeHudLayout(cfgEx, snapEx);
                                        pp::hud::HudFrameOutput foEx{};
                                        foEx.baseLayout = layEx;
                                        foEx.mergedSprites = layEx.sprites;
                                        foEx.mergedTexts = layEx.texts;
                                        pp::hud::HudOverlayBuildOptions optEx{};
                                        optEx.includeNightVisionTint = true;
                                        optEx.includeHurtFlash = true;
                                        const pp::hud::HudOverlayDrawList dlEx =
                                            pp::hud::buildHudOverlayDrawList(foEx, 640.0f, 480.0f,
                                                                             nvgActive, hurtAlpha, nullptr, optEx);
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        const HRESULT hrEx = cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, dlEx);
                                        outBuf.clear();
                                        if (SUCCEEDED(hrEx)) {
                                            warpContext->CopyResource(stageCb.get(), rtCb.get());
                                            D3D11_MAPPED_SUBRESOURCE mappedEx{};
                                            if (SUCCEEDED(warpContext->Map(stageCb.get(), 0, D3D11_MAP_READ, 0, &mappedEx))) {
                                                outBuf.resize(640u * 480u * 4u);
                                                const auto* srcEx = static_cast<const std::uint8_t*>(mappedEx.pData);
                                                for (std::uint32_t y = 0; y < 480u; ++y) {
                                                    std::memcpy(outBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                                srcEx + static_cast<std::size_t>(y) * mappedEx.RowPitch,
                                                                640u * 4u);
                                                }
                                                warpContext->Unmap(stageCb.get(), 0);
                                            }
                                        }
                                        return hrEx;
                                    };

                                    auto samplePx = [](const std::vector<std::uint8_t>& buf, std::uint32_t x, std::uint32_t y,
                                                       std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
                                        const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                        r = buf[idx + 0u];
                                        g = buf[idx + 1u];
                                        b = buf[idx + 2u];
                                    };

                                    pp::hud::HudConfig reticleOnlyCfg = cvarCfg;
                                    reticleOnlyCfg.clHud = false;
                                    pp::hud::HudSnapshot fxSnap = iconBaseSnap;
                                    fxSnap.reticleMode = pp::hud::ReticleMode::Default;
                                    fxSnap.reticleColor = pp::hud::ReticleColor::Neutral;

                                    std::vector<std::uint8_t> hurtBuf, nvgBuf, scopeBuf, binocBuf;
                                    const HRESULT hrHurt = renderAndRead640Ex(reticleOnlyCfg, fxSnap, false, 0.50f, hurtBuf);
                                    const HRESULT hrNvg = renderAndRead640Ex(reticleOnlyCfg, fxSnap, true, 0.0f, nvgBuf);

                                    std::uint8_t hR = 0, hG = 0, hB = 0;
                                    std::uint8_t nR = 0, nG = 0, nB = 0;
                                    if (hurtBuf.size() >= 640u * 480u * 4u) samplePx(hurtBuf, 8u, 8u, hR, hG, hB);
                                    if (nvgBuf.size() >= 640u * 480u * 4u) samplePx(nvgBuf, 8u, 8u, nR, nG, nB);

                                    pp::hud::HudSnapshot scopeSnap = fxSnap;
                                    scopeSnap.reticleMode = pp::hud::ReticleMode::Scope;
                                    const HRESULT hrScope = renderAndRead640Ex(reticleOnlyCfg, scopeSnap, false, 0.0f, scopeBuf);

                                    pp::hud::HudSnapshot binocSnap = fxSnap;
                                    binocSnap.reticleMode = pp::hud::ReticleMode::Binoculars;
                                    const HRESULT hrBinoc = renderAndRead640Ex(reticleOnlyCfg, binocSnap, false, 0.0f, binocBuf);

                                    const pp::hud::HudRect centerReticleRect{200.0f, 120.0f, 240.0f, 240.0f};
                                    const pp::hud::HudRect cornerBgRect{0.0f, 0.0f, 40.0f, 40.0f};
                                    const std::uint32_t scopeCenterDiff = (scopeBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(scopeBuf, centerReticleRect) : 0u;
                                    const std::uint32_t scopeCornerDiff = (scopeBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(scopeBuf, cornerBgRect) : 0u;
                                    const std::uint32_t binocCenterDiff = (binocBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(binocBuf, centerReticleRect) : 0u;
                                    const std::uint32_t binocCornerDiff = (binocBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(binocBuf, cornerBgRect) : 0u;

                                    std::cout << "HURT_NVG_OPTICS_640_PIXEL_CHECK hurtRGB=" << static_cast<int>(hR) << "," << static_cast<int>(hG) << "," << static_cast<int>(hB)
                                              << " nvgRGB=" << static_cast<int>(nR) << "," << static_cast<int>(nG) << "," << static_cast<int>(nB)
                                              << " scopeCenter=" << scopeCenterDiff << " scopeCorner=" << scopeCornerDiff
                                              << " binocCenter=" << binocCenterDiff << " binocCorner=" << binocCornerDiff << "\n";
                                    check(SUCCEEDED(hrHurt) && hR > 100u && hG < 60u && hB < 65u,
                                          "HurtFlash renders red full-screen wash over (32,64,96) at 640x480");
                                    check(SUCCEEDED(hrNvg) && nG > 85u && nG < 180u && nG > nR + 40u && nG > nB,
                                          "NightVision renders translucent green screen tint respecting nightVisionTintAlpha over (32,64,96) at 640x480");
                                    check(SUCCEEDED(hrScope) && scopeCenterDiff > 200u && scopeCornerDiff == 0u,
                                          "Scope optics substitutes centered reticle and leaves corners clear at 640x480");
                                    check(SUCCEEDED(hrBinoc) && binocCenterDiff > 200u && binocCornerDiff == 0u,
                                          "Binoculars optics substitutes centered reticle and leaves corners clear at 640x480");

                                    // Check compass dial rotation, radar blip projection, Indicator reticle ring,
                                    // and multi-line callbox vertical wrapping pixels at 640x480.
                                    pp::hud::HudConfig full640Cfg = cvarCfg;
                                    full640Cfg.viewportWidth = 640.0f;
                                    full640Cfg.viewportHeight = 480.0f;
                                    full640Cfg.showRadarDisc = true;
                                    full640Cfg.radarRange = 60.0f;

                                    pp::hud::HudSnapshot compassNorth = iconBaseSnap;
                                    compassNorth.viewerYawDeg = 0.0f;
                                    pp::hud::HudSnapshot compassEast = compassNorth;
                                    compassEast.viewerYawDeg = 90.0f;
                                    std::vector<std::uint8_t> compNBuf, compEBuf;
                                    const HRESULT hrCompN = renderAndRead640Ex(full640Cfg, compassNorth, false, 0.0f, compNBuf);
                                    const HRESULT hrCompE = renderAndRead640Ex(full640Cfg, compassEast, false, 0.0f, compEBuf);
                                    const auto compLay = pp::hud::computeHudLayout(full640Cfg, compassNorth);
                                    pp::hud::HudRect compRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& sp : compLay.sprites) {
                                        if (sp.id == "hud_compass_strip") {
                                            compRect = sp.rect;
                                            break;
                                        }
                                    }
                                    const std::uint32_t compDelta = (compNBuf.size() >= 640u * 480u * 4u && compEBuf.size() >= 640u * 480u * 4u && compRect.w > 0.0f)
                                        ? rectXorDiff640(compNBuf, compEBuf, compRect) : 0u;

                                    pp::hud::HudSnapshot blipNorth = compassNorth;
                                    blipNorth.blips = {{"d1", pp::hud::CompassBlipKind::Dino, 0.0f, 40.0f}};
                                    pp::hud::HudSnapshot blipEast = compassNorth;
                                    blipEast.blips = {{"d1", pp::hud::CompassBlipKind::Dino, 40.0f, 0.0f}};
                                    std::vector<std::uint8_t> blipNBuf, blipEBuf;
                                    const HRESULT hrBlipN = renderAndRead640Ex(full640Cfg, blipNorth, false, 0.0f, blipNBuf);
                                    const HRESULT hrBlipE = renderAndRead640Ex(full640Cfg, blipEast, false, 0.0f, blipEBuf);
                                    const auto blipLay = pp::hud::computeHudLayout(full640Cfg, blipNorth);
                                    pp::hud::HudRect radarRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& sp : blipLay.sprites) {
                                        if (sp.id == "radar_disc_base" || sp.id == "radar_disc_map") {
                                            radarRect = sp.rect;
                                            break;
                                        }
                                    }
                                    const std::uint32_t blipDelta = (blipNBuf.size() >= 640u * 480u * 4u && blipEBuf.size() >= 640u * 480u * 4u && radarRect.w > 0.0f)
                                        ? rectXorDiff640(blipNBuf, blipEBuf, radarRect) : 0u;

                                    pp::hud::HudSnapshot defRetSnap = fxSnap;
                                    defRetSnap.reticleMode = pp::hud::ReticleMode::Default;
                                    defRetSnap.reticleColor = pp::hud::ReticleColor::Green;
                                    pp::hud::HudSnapshot indRetSnap = fxSnap;
                                    indRetSnap.reticleMode = pp::hud::ReticleMode::Indicator;
                                    indRetSnap.reticleColor = pp::hud::ReticleColor::Green;
                                    std::vector<std::uint8_t> defRetBuf, indRetBuf;
                                    const HRESULT hrDefRet = renderAndRead640Ex(reticleOnlyCfg, defRetSnap, false, 0.0f, defRetBuf);
                                    const HRESULT hrIndRet = renderAndRead640Ex(reticleOnlyCfg, indRetSnap, false, 0.0f, indRetBuf);
                                    const pp::hud::HudRect indBox{270.0f, 190.0f, 100.0f, 100.0f};
                                    const std::uint32_t defRetPx = (defRetBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(defRetBuf, indBox) : 0u;
                                    const std::uint32_t indRetPx = (indRetBuf.size() >= 640u * 480u * 4u) ? countRectBuf640(indRetBuf, indBox) : 0u;

                                    pp::hud::HudSnapshot mlCallSnap = iconBaseSnap;
                                    mlCallSnap.callboxActive = true;
                                    mlCallSnap.callboxText = "WOUND: UTAHRAPTOR\nPRESS E TO TRACK";
                                    std::vector<std::uint8_t> mlCallBuf;
                                    const HRESULT hrMlCall = renderAndRead640Ex(full640Cfg, mlCallSnap, false, 0.0f, mlCallBuf);
                                    const auto mlCallLay = pp::hud::computeHudLayout(full640Cfg, mlCallSnap);
                                    pp::hud::HudRect cbTopRow{0.0f, 0.0f, 0.0f, 0.0f};
                                    pp::hud::HudRect cbBotRow{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& tx : mlCallLay.texts) {
                                        if (tx.id == "hud_callbox_text") {
                                            cbTopRow = {tx.x, tx.y, 180.0f, 14.0f};
                                            cbBotRow = {tx.x, tx.y + 14.0f, 180.0f, 14.0f};
                                            break;
                                        }
                                    }
                                    const std::uint32_t cbRow1Px = (mlCallBuf.size() >= 640u * 480u * 4u && cbTopRow.w > 0.0f) ? countRectBuf640(mlCallBuf, cbTopRow) : 0u;
                                    const std::uint32_t cbRow2Px = (mlCallBuf.size() >= 640u * 480u * 4u && cbBotRow.w > 0.0f) ? countRectBuf640(mlCallBuf, cbBotRow) : 0u;

                                    std::cout << "COMPASS_BLIP_IND_CALLBOX_640_PIXEL_CHECK compDelta=" << compDelta
                                              << " blipDelta=" << blipDelta
                                              << " defRetPx=" << defRetPx << " indRetPx=" << indRetPx
                                              << " cbRow1Px=" << cbRow1Px << " cbRow2Px=" << cbRow2Px << "\n";
                                    check(SUCCEEDED(hrCompN) && SUCCEEDED(hrCompE) && compDelta > 50u,
                                          "hud_compass rotates pixels when viewerYawDeg changes from 0 to 90 at 640x480");
                                    check(SUCCEEDED(hrBlipN) && SUCCEEDED(hrBlipE) && blipDelta > 10u,
                                          "Radar disc tsu_blip_dino shifts pixels when moving from North to East at 640x480");
                                    check(SUCCEEDED(hrDefRet) && SUCCEEDED(hrIndRet) && indRetPx > defRetPx,
                                          "Indicator reticle renders larger footprint than Default reticle at 640x480");
                                    check(SUCCEEDED(hrMlCall) && cbRow1Px > 20u && cbRow2Px > 20u,
                                          "Multi-line callbox text wraps ink onto two distinct vertical rows at 640x480");

                                    // Check ReticleColor (Green vs Red vs Neutral), tsu_beam additive sweep rotation,
                                    // and HurtFlash alpha scaling pixels at 640x480.
                                    pp::hud::HudSnapshot retGreenSnap = fxSnap;
                                    retGreenSnap.reticleMode = pp::hud::ReticleMode::Default;
                                    retGreenSnap.reticleColor = pp::hud::ReticleColor::Green;
                                    pp::hud::HudSnapshot retRedSnap = retGreenSnap;
                                    retRedSnap.reticleColor = pp::hud::ReticleColor::Red;
                                    std::vector<std::uint8_t> retGBuf, retRBuf;
                                    const HRESULT hrRetG = renderAndRead640Ex(reticleOnlyCfg, retGreenSnap, false, 0.0f, retGBuf);
                                    const HRESULT hrRetR = renderAndRead640Ex(reticleOnlyCfg, retRedSnap, false, 0.0f, retRBuf);
                                    auto sumRgDiff = [&](const std::vector<std::uint8_t>& buf, const pp::hud::HudRect& r) -> std::int64_t {
                                        std::int64_t acc = 0;
                                        const std::uint32_t x0 = static_cast<std::uint32_t>(std::max(0.0f, r.x));
                                        const std::uint32_t y0 = static_cast<std::uint32_t>(std::max(0.0f, r.y));
                                        const std::uint32_t x1 = std::min<std::uint32_t>(640u, static_cast<std::uint32_t>(std::ceil(r.x + r.w)));
                                        const std::uint32_t y1 = std::min<std::uint32_t>(480u, static_cast<std::uint32_t>(std::ceil(r.y + r.h)));
                                        for (std::uint32_t y = y0; y < y1; ++y) {
                                            for (std::uint32_t x = x0; x < x1; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (std::abs(static_cast<int>(buf[idx + 0]) - 32) > 4 ||
                                                    std::abs(static_cast<int>(buf[idx + 1]) - 64) > 4 ||
                                                    std::abs(static_cast<int>(buf[idx + 2]) - 96) > 4) {
                                                    acc += static_cast<int>(buf[idx + 0]) - static_cast<int>(buf[idx + 1]);
                                                }
                                            }
                                        }
                                        return acc;
                                    };
                                    const pp::hud::HudRect retBox{296.0f, 216.0f, 48.0f, 48.0f};
                                    const std::int64_t retGRg = (retGBuf.size() >= 640u * 480u * 4u) ? sumRgDiff(retGBuf, retBox) : 0;
                                    const std::int64_t retRRg = (retRBuf.size() >= 640u * 480u * 4u) ? sumRgDiff(retRBuf, retBox) : 0;

                                    pp::hud::HudSnapshot beam0Snap = compassNorth;
                                    beam0Snap.showHudTime = false;
                                    beam0Snap.missionTimeSeconds = 0.0f;
                                    pp::hud::HudSnapshot beam90Snap = beam0Snap;
                                    beam90Snap.missionTimeSeconds = 1.0f; // 90 deg sweep (90 deg/sec)
                                    std::vector<std::uint8_t> beam0Buf, beam90Buf;
                                    const HRESULT hrBeam0 = renderAndRead640Ex(full640Cfg, beam0Snap, false, 0.0f, beam0Buf);
                                    const HRESULT hrBeam90 = renderAndRead640Ex(full640Cfg, beam90Snap, false, 0.0f, beam90Buf);
                                    const std::uint32_t beamDelta = (beam0Buf.size() >= 640u * 480u * 4u && beam90Buf.size() >= 640u * 480u * 4u && radarRect.w > 0.0f)
                                        ? rectXorDiff640(beam0Buf, beam90Buf, radarRect) : 0u;

                                    std::vector<std::uint8_t> hfLowBuf, hfHighBuf;
                                    const HRESULT hrHfLow = renderAndRead640Ex(reticleOnlyCfg, fxSnap, false, 0.20f, hfLowBuf);
                                    const HRESULT hrHfHigh = renderAndRead640Ex(reticleOnlyCfg, fxSnap, false, 0.60f, hfHighBuf);
                                    const std::size_t cornerIdx = (10u * 640u + 10u) * 4u;
                                    const unsigned hfLowR = (hfLowBuf.size() > cornerIdx) ? hfLowBuf[cornerIdx] : 0u;
                                    const unsigned hfHighR = (hfHighBuf.size() > cornerIdx) ? hfHighBuf[cornerIdx] : 0u;

                                    std::cout << "RETICLE_BEAM_HURTSCALE_640_PIXEL_CHECK retGRg=" << retGRg
                                              << " retRRg=" << retRRg
                                              << " beamDelta=" << beamDelta
                                              << " hfLowR=" << hfLowR << " hfHighR=" << hfHighR << "\n";
                                    check(SUCCEEDED(hrRetG) && SUCCEEDED(hrRetR) && retRRg > retGRg + 1000,
                                          "ReticleColor::Red shifts reticle pixels markedly redder than ReticleColor::Green at 640x480");
                                    check(SUCCEEDED(hrBeam0) && SUCCEEDED(hrBeam90) && beamDelta > 20u,
                                          "Radar disc tsu_beam rotates pixels when beamAngleDeg changes from 0 to 90 at 640x480");
                                    check(SUCCEEDED(hrHfLow) && SUCCEEDED(hrHfHigh) && hfHighR > hfLowR + 40u,
                                          "HurtFlash red intensity scales monotonically with alpha (0.60 > 0.20) at 640x480");

                                    // Check health/stamina bar fill cropping, cover scent text indicator,
                                    // and wind text direction update pixels at 640x480.
                                    pp::hud::HudSnapshot fullVitalsSnap = compassNorth;
                                    fullVitalsSnap.showHudTime = false;
                                    fullVitalsSnap.vitals.health = 100.0f;
                                    fullVitalsSnap.vitals.maxHealth = 100.0f;
                                    fullVitalsSnap.vitals.stamina = 100.0f;
                                    fullVitalsSnap.vitals.maxStamina = 100.0f;
                                    fullVitalsSnap.vitals.coverScentActive = false;
                                    fullVitalsSnap.vitals.windDirDeg = 0.0f;
                                    fullVitalsSnap.vitals.windSpeedMps = 4.0f;

                                    pp::hud::HudSnapshot lowHealthSnap = fullVitalsSnap;
                                    lowHealthSnap.vitals.health = 25.0f;
                                    pp::hud::HudSnapshot lowStaminaSnap = fullVitalsSnap;
                                    lowStaminaSnap.vitals.stamina = 25.0f;
                                    pp::hud::HudSnapshot scentOnSnap = fullVitalsSnap;
                                    scentOnSnap.vitals.coverScentActive = true;
                                    scentOnSnap.vitals.coverScentRemaining = 0.75f;
                                    pp::hud::HudSnapshot wind180Snap = fullVitalsSnap;
                                    wind180Snap.vitals.windDirDeg = 180.0f;
                                    wind180Snap.vitals.windSpeedMps = 9.5f;

                                    pp::hud::HudConfig windOnCfg = full640Cfg;
                                    windOnCfg.clShowWind = true;

                                    std::vector<std::uint8_t> fvBuf, lhBuf, lsBuf, scBuf, w0Buf, w180Buf;
                                    const HRESULT hrFv = renderAndRead640Ex(full640Cfg, fullVitalsSnap, false, 0.0f, fvBuf);
                                    const HRESULT hrLh = renderAndRead640Ex(full640Cfg, lowHealthSnap, false, 0.0f, lhBuf);
                                    const HRESULT hrLs = renderAndRead640Ex(full640Cfg, lowStaminaSnap, false, 0.0f, lsBuf);
                                    const HRESULT hrSc = renderAndRead640Ex(full640Cfg, scentOnSnap, false, 0.0f, scBuf);
                                    const HRESULT hrW0 = renderAndRead640Ex(windOnCfg, fullVitalsSnap, false, 0.0f, w0Buf);
                                    const HRESULT hrW180 = renderAndRead640Ex(windOnCfg, wind180Snap, false, 0.0f, w180Buf);

                                    const auto fvLay = pp::hud::computeHudLayout(full640Cfg, fullVitalsSnap);
                                    pp::hud::HudRect hpRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    pp::hud::HudRect stamRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& sp : fvLay.sprites) {
                                        if (sp.id == "hud_health_bar_bg") hpRect = sp.rect;
                                        if (sp.id == "hud_stamina_bar_bg") stamRect = sp.rect;
                                    }
                                    const auto scLay = pp::hud::computeHudLayout(full640Cfg, scentOnSnap);
                                    pp::hud::HudRect scentRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& sp : scLay.sprites) {
                                        if (sp.id == "hud_cover_scent") {
                                            scentRect = {sp.rect.x, sp.rect.y, 160.0f, 24.0f};
                                            break;
                                        }
                                    }
                                    const auto w0Lay = pp::hud::computeHudLayout(windOnCfg, fullVitalsSnap);
                                    pp::hud::HudRect windRect{0.0f, 0.0f, 0.0f, 0.0f};
                                    for (const auto& tx : w0Lay.texts) {
                                        if (tx.id == "hud_wind") {
                                            windRect = {tx.x, tx.y, 200.0f, 40.0f};
                                            break;
                                        }
                                    }

                                    const std::uint32_t hpDelta = (fvBuf.size() >= 640u * 480u * 4u && lhBuf.size() >= 640u * 480u * 4u && hpRect.w > 0.0f)
                                        ? rectXorDiff640(fvBuf, lhBuf, hpRect) : 0u;
                                    const std::uint32_t stamDelta = (fvBuf.size() >= 640u * 480u * 4u && lsBuf.size() >= 640u * 480u * 4u && stamRect.w > 0.0f)
                                        ? rectXorDiff640(fvBuf, lsBuf, stamRect) : 0u;
                                    const std::uint32_t scentDelta = (fvBuf.size() >= 640u * 480u * 4u && scBuf.size() >= 640u * 480u * 4u && scentRect.w > 0.0f)
                                        ? rectXorDiff640(fvBuf, scBuf, scentRect) : 0u;
                                    const std::uint32_t windDelta = (w0Buf.size() >= 640u * 480u * 4u && w180Buf.size() >= 640u * 480u * 4u && windRect.w > 0.0f)
                                        ? rectXorDiff640(w0Buf, w180Buf, windRect) : 0u;

                                    std::cout << "VITALS_SCENT_WIND_640_PIXEL_CHECK hpDelta=" << hpDelta
                                              << " stamDelta=" << stamDelta
                                              << " scentDelta=" << scentDelta
                                              << " windDelta=" << windDelta << "\n";
                                    check(SUCCEEDED(hrFv) && SUCCEEDED(hrLh) && hpDelta > 50u,
                                          "Health bar fill visibly crops pixels when health drops from 100% to 25% at 640x480");
                                    check(SUCCEEDED(hrFv) && SUCCEEDED(hrLs) && stamDelta > 50u,
                                          "Stamina bar fill visibly crops pixels when stamina drops from 100% to 25% at 640x480");
                                    check(SUCCEEDED(hrSc) && scentDelta > 20u,
                                          "Cover scent indicator renders readable TGA text pixels when active at 640x480");
                                    check(SUCCEEDED(hrW0) && SUCCEEDED(hrW180) && windDelta > 20u,
                                          "Wind text visibly updates pixels when wind direction/speed changes at 640x480");

                                    // Check ammo digits (cl_ammostring=false), SDECrosshair 10-segment bar,
                                    // binocTarget telemetry, and showWeapon=false hiding under Scope at 640x480.
                                    pp::hud::HudConfig noAmmoStrCfg = full640Cfg;
                                    noAmmoStrCfg.clAmmoString = false;

                                    pp::hud::HudSnapshot ammo12Snap = fullVitalsSnap;
                                    ammo12Snap.weapon.ammoInMag = 12;
                                    ammo12Snap.weapon.ammoReserve = 48;

                                    pp::hud::HudSnapshot ammo5Snap = ammo12Snap;
                                    ammo5Snap.weapon.ammoInMag = 5;

                                    pp::hud::HudSnapshot barEmptySnap = ammo12Snap;
                                    barEmptySnap.crosshairBarValue = 0.0f;
                                    pp::hud::HudSnapshot barFullSnap = ammo12Snap;
                                    barFullSnap.crosshairBarValue = 1.0f;

                                    pp::hud::HudSnapshot binocTargetSnap = ammo12Snap;
                                    binocTargetSnap.reticleMode = pp::hud::ReticleMode::Binoculars;
                                    binocTargetSnap.binocTarget.active = true;
                                    binocTargetSnap.binocTarget.targetName = "VELOCIRAPTOR";
                                    binocTargetSnap.binocTarget.distanceMeters = 42.0f;
                                    binocTargetSnap.binocTarget.bearingDeg = 15.0f;
                                    binocTargetSnap.binocTarget.zoomFactor = 4.0f;

                                    pp::hud::HudSnapshot scopeHideWepSnap = ammo12Snap;
                                    scopeHideWepSnap.reticleMode = pp::hud::ReticleMode::Scope;

                                    std::vector<std::uint8_t> a12Buf, a5Buf, b0Buf, b1Buf, binBuf, scopeWepBuf;
                                    const HRESULT hrA12 = renderAndRead640Ex(noAmmoStrCfg, ammo12Snap, false, 0.0f, a12Buf);
                                    const HRESULT hrA5 = renderAndRead640Ex(noAmmoStrCfg, ammo5Snap, false, 0.0f, a5Buf);
                                    const HRESULT hrB0 = renderAndRead640Ex(noAmmoStrCfg, barEmptySnap, false, 0.0f, b0Buf);
                                    const HRESULT hrB1 = renderAndRead640Ex(noAmmoStrCfg, barFullSnap, false, 0.0f, b1Buf);
                                    const HRESULT hrBin = renderAndRead640Ex(noAmmoStrCfg, binocTargetSnap, false, 0.0f, binBuf);
                                    const HRESULT hrScopeWep = renderAndRead640Ex(noAmmoStrCfg, scopeHideWepSnap, false, 0.0f, scopeWepBuf);

                                    const pp::hud::HudRect ammoDigitRect{540.0f, 430.0f, 90.0f, 40.0f};
                                    const pp::hud::HudRect xhairBarRect{340.0f, 225.0f, 80.0f, 30.0f};
                                    const auto binLay = pp::hud::computeHudLayout(noAmmoStrCfg, binocTargetSnap);
                                    const pp::hud::HudRect binocRect = binLay.anchors.binocInfo;

                                    const std::uint32_t ammoDigitDelta = (a12Buf.size() >= 640u * 480u * 4u && a5Buf.size() >= 640u * 480u * 4u)
                                        ? rectXorDiff640(a12Buf, a5Buf, ammoDigitRect) : 0u;
                                    const std::uint32_t xhairBarDelta = (b0Buf.size() >= 640u * 480u * 4u && b1Buf.size() >= 640u * 480u * 4u)
                                        ? rectXorDiff640(b0Buf, b1Buf, xhairBarRect) : 0u;
                                    const std::uint32_t binocDelta = (a12Buf.size() >= 640u * 480u * 4u && binBuf.size() >= 640u * 480u * 4u && binocRect.w > 0.0f)
                                        ? rectXorDiff640(a12Buf, binBuf, binocRect) : 0u;
                                    const std::uint32_t scopeHideWepDelta = (a12Buf.size() >= 640u * 480u * 4u && scopeWepBuf.size() >= 640u * 480u * 4u)
                                        ? rectXorDiff640(a12Buf, scopeWepBuf, ammoDigitRect) : 0u;

                                    std::cout << "AMMO_XHAIRBAR_BINOC_640_PIXEL_CHECK ammoDigitDelta=" << ammoDigitDelta
                                              << " xhairBarDelta=" << xhairBarDelta
                                              << " binocDelta=" << binocDelta
                                              << " scopeHideWepDelta=" << scopeHideWepDelta << "\n";
                                    check(SUCCEEDED(hrA12) && SUCCEEDED(hrA5) && ammoDigitDelta > 50u,
                                          "Ammo digit sprites visibly update pixels when ammoInMag changes from 12 to 5 at 640x480");
                                    check(SUCCEEDED(hrB0) && SUCCEEDED(hrB1) && xhairBarDelta > 50u,
                                          "SDECrosshair 10-segment bar visibly updates pixels from 0.0 to 1.0 at 640x480");
                                    check(SUCCEEDED(hrBin) && binocDelta > 200u,
                                          "Binoculars target telemetry visibly changes pixels below compass dial at 640x480");
                                    check(SUCCEEDED(hrScopeWep) && scopeHideWepDelta > 50u,
                                          "Scope reticle mode hides weapon ammo digits pixels (showweapon rule) at 640x480");

                                    // Check thermal_optics reticle substitution (corners keep background, center changes),
                                    // Goal/Item radar disc blips, and simultaneous NightVision + HurtFlash wash at 640x480.
                                    pp::hud::HudOverlayDrawList thermalList{};
                                    pp::hud::HudOverlayQuad thermalQ{};
                                    thermalQ.category = pp::hud::HudOverlayCategory::Optics;
                                    thermalQ.stem = "thermal_optics";
                                    thermalQ.ndcMinX = -1.0f;
                                    thermalQ.ndcMinY = -1.0f;
                                    thermalQ.ndcMaxX = 1.0f;
                                    thermalQ.ndcMaxY = 1.0f;
                                    thermalQ.uvMinX = 0.0f;
                                    thermalQ.uvMinY = 0.0f;
                                    thermalQ.uvMaxX = 1.0f;
                                    thermalQ.uvMaxY = 1.0f;
                                    thermalQ.spriteTint = {1.0f, 1.0f, 1.0f, 1.0f};
                                    thermalList.quads.push_back(thermalQ);

                                    std::vector<std::uint8_t> thermalBuf;
                                    HRESULT hrThermal = E_FAIL;
                                    {
                                        warpContext->ClearRenderTargetView(rtvCb.get(), cbBgColor);
                                        hrThermal = cleanHook.overlay().draw(submitter, rtvCb.get(), 640.0f, 480.0f, thermalList);
                                        if (SUCCEEDED(hrThermal)) {
                                            warpContext->CopyResource(stageCb.get(), rtCb.get());
                                            D3D11_MAPPED_SUBRESOURCE mapTh{};
                                            if (SUCCEEDED(warpContext->Map(stageCb.get(), 0u, D3D11_MAP_READ, 0u, &mapTh))) {
                                                thermalBuf.resize(static_cast<std::size_t>(640u) * 480u * 4u);
                                                const auto* srcBytes = static_cast<const std::uint8_t*>(mapTh.pData);
                                                for (std::uint32_t y = 0u; y < 480u; ++y) {
                                                    std::memcpy(thermalBuf.data() + static_cast<std::size_t>(y) * 640u * 4u,
                                                                srcBytes + static_cast<std::size_t>(y) * mapTh.RowPitch,
                                                                640u * 4u);
                                                }
                                                warpContext->Unmap(stageCb.get(), 0u);
                                            }
                                        }
                                    }
                                    const std::size_t thCornerIdx = (10u * 640u + 10u) * 4u;
                                    const bool thCornerIntact = (thermalBuf.size() > thCornerIdx + 2u) &&
                                        std::abs(static_cast<int>(thermalBuf[thCornerIdx + 0]) - 32) <= 2 &&
                                        std::abs(static_cast<int>(thermalBuf[thCornerIdx + 1]) - 64) <= 2 &&
                                        std::abs(static_cast<int>(thermalBuf[thCornerIdx + 2]) - 96) <= 2;
                                    std::uint32_t thCenterChanged = 0u;
                                    if (thermalBuf.size() >= 640u * 480u * 4u) {
                                        for (std::uint32_t y = 160u; y < 320u; ++y) {
                                            for (std::uint32_t x = 240u; x < 400u; ++x) {
                                                const std::size_t idx = (static_cast<std::size_t>(y) * 640u + x) * 4u;
                                                if (std::abs(static_cast<int>(thermalBuf[idx + 0]) - 32) > 4 ||
                                                    std::abs(static_cast<int>(thermalBuf[idx + 1]) - 64) > 4 ||
                                                    std::abs(static_cast<int>(thermalBuf[idx + 2]) - 96) > 4) {
                                                    ++thCenterChanged;
                                                }
                                            }
                                        }
                                    }

                                    pp::hud::HudSnapshot noBlipsSnap = compassNorth;
                                    noBlipsSnap.showHudTime = false;
                                    noBlipsSnap.blips.clear();
                                    pp::hud::HudSnapshot goalItemSnap = noBlipsSnap;
                                    goalItemSnap.blips = {
                                        {"g1", pp::hud::CompassBlipKind::Goal, 30.0f, 35.0f},
                                        {"i1", pp::hud::CompassBlipKind::Item, -30.0f, 35.0f}
                                    };
                                    std::vector<std::uint8_t> noBlipBuf, goalItemBuf, comboWashBuf;
                                    const HRESULT hrNoBlip = renderAndRead640Ex(full640Cfg, noBlipsSnap, false, 0.0f, noBlipBuf);
                                    const HRESULT hrGoalItem = renderAndRead640Ex(full640Cfg, goalItemSnap, false, 0.0f, goalItemBuf);
                                    const std::uint32_t goalItemDelta =
                                        (noBlipBuf.size() >= 640u * 480u * 4u && goalItemBuf.size() >= 640u * 480u * 4u && radarRect.w > 0.0f)
                                            ? rectXorDiff640(noBlipBuf, goalItemBuf, radarRect) : 0u;

                                    const HRESULT hrComboWash = renderAndRead640Ex(reticleOnlyCfg, fxSnap, true, 0.50f, comboWashBuf);
                                    const unsigned cwR = (comboWashBuf.size() > thCornerIdx + 2u) ? comboWashBuf[thCornerIdx + 0] : 0u;
                                    const unsigned cwG = (comboWashBuf.size() > thCornerIdx + 2u) ? comboWashBuf[thCornerIdx + 1] : 0u;
                                    const unsigned cwB = (comboWashBuf.size() > thCornerIdx + 2u) ? comboWashBuf[thCornerIdx + 2] : 0u;

                                    std::cout << "THERMAL_BLIPS_COMBO_640_PIXEL_CHECK thCornerIntact=" << (thCornerIntact ? 1 : 0)
                                              << " thCenterChanged=" << thCenterChanged
                                              << " goalItemDelta=" << goalItemDelta
                                              << " comboWashRGB=(" << cwR << "," << cwG << "," << cwB << ")\n";
                                    check(SUCCEEDED(hrThermal) && thCornerIntact && thCenterChanged > 100u,
                                          "thermal_optics substitutes crosshair_green reticle keeping viewport corners intact at 640x480");
                                    check(SUCCEEDED(hrNoBlip) && SUCCEEDED(hrGoalItem) && goalItemDelta > 20u,
                                          "Goal and Item radar disc blips visibly update pixels inside radarRect at 640x480");
                                    // HurtFlash (0.50 alpha) composites over NightVision (33,100,89) -> ~(144,56,51),
                                    // noticeably greener than HurtFlash alone (144,38,54).
                                    check(SUCCEEDED(hrComboWash) && cwR > 120u && cwG > 48u && cwB < 64u,
                                          "Simultaneous NightVision + HurtFlash composites both washes cleanly at 640x480");
                                }
                            }
                        }
                    }
                }
                cleanHook.onShutdown();
            }
        }
    }
#endif

    registry.forEachReverse([](pp::IGameLoopHooks& h) { h.onShutdown(); });
    check(!hook.isInitialized() && !hook.hasLastFrameResult() && !hook.isOverlayInitialized(),
          "AudioHudGameLoopHook::onShutdown releases overlay and clears frame state");

    // Starting on a paused first frame seeds the HUD snapshot but must still
    // pause any weather/ambient/field voices it just created.
    SoftwareAudioMixer initialPausedMixer(44100u);
    AudioHudGameLoopHook initialPausedHook(initialPausedMixer, cfg);
    auto& ipSr = initialPausedHook.integration().session().sound();
    ipSr.bank().addClip(makeConstClip("rain_loop", 22050, 256, 7000));
    ipSr.populateDefaultCues();
    ipSr.weather().setConfig(wcfg);
    pp::GameLoopFrameContext firstPausedCtx = initCtx;
    firstPausedCtx.phase = pp::GameLoopPhase::Paused;
    firstPausedCtx.paused = true;
    firstPausedCtx.simDtSeconds = 1.0 / 60.0;
    firstPausedCtx.lastTick = &tick;
    initialPausedHook.onInit(firstPausedCtx);
    initialPausedHook.onAfterStep(firstPausedCtx);
    const auto ipSnaps = initialPausedMixer.activeVoiceSnapshots();
    bool ipAllPaused = !ipSnaps.empty();
    for (const auto& vs : ipSnaps) {
        if (!vs.paused) {
            ipAllPaused = false;
        }
    }
    std::vector<float> ipMix(128u * 2u, 0.0f);
    initialPausedMixer.mixFloat(128u, ipMix);
    float ipPeak = 0.0f;
    for (float s : ipMix) {
        const float a = std::fabs(s);
        if (a > ipPeak) ipPeak = a;
    }
    check(initialPausedHook.hasLastFrameResult() && ipAllPaused && ipPeak == 0.0f,
          "Initial paused frame seeds HUD snapshot and pauses newly started voices");

    // Verify owning default-constructed hook honors setUseWasapiIfAvailable(false)
    // before onInit() (main.cpp offscreen swap pattern) and never opens WASAPI.
    AudioHudGameLoopHook owningHook{};
    owningHook.setUseWasapiIfAvailable(false);
    check(owningHook.integration().backendStatus() == "software_mixer" &&
              !owningHook.integration().isWasapiActive(),
          "Default-constructed AudioHudGameLoopHook switches to software_mixer when WASAPI disabled before onInit");
    owningHook.onInit(initCtx);
    check(owningHook.isInitialized() &&
              !owningHook.integration().isWasapiActive() &&
              owningHook.integration().backendStatus() == "software_mixer",
          "AudioHudGameLoopHook::onInit does not open WASAPI after setUseWasapiIfAvailable(false)");
    owningHook.onShutdown();
}

static void testCombatBannersAndOpticsToggle() {
    using namespace pp::audio;
    using namespace pp::hud;

    SoftwareAudioMixer mixer(44100u);
    LiveAudioHudConfig cfg{};
    cfg.emitOverlayDrawList = true;
    cfg.enableAmbientLoop = false;
    cfg.enableWeatherAudio = false;
    LiveAudioHudIntegration bridge(mixer, cfg);

    pp::FieldTickResult tick{};
    tick.walk.cameraPose.eye = {0.0f, 1.7f, 0.0f};
    tick.walk.footPosition = {0.0f, 0.0f, 0.0f};
    tick.sim.playerHealth = 2000.0f;
    tick.ammoInMagazine = 4u;
    tick.magazineCapacity = 5u;
    tick.reserveAmmo = 20u;

    pp::FieldActorSyncState raptor{};
    raptor.actorId = 101u;
    raptor.actorName = "raptor_1";
    raptor.speciesName = "Utahraptor";
    raptor.position = {10.0f, 0.0f, 20.0f};
    raptor.hitThisTick = true;

    // 1. Wound / hit-confirm banner appears and reticle turns Red.
    tick.sim.shotHitAnimal = true;
    tick.sim.hitAnimalId = 101u;
    LiveAudioHudFrameInputs in{};
    in.dtSec = 0.05;
    auto rHit = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.combatBannerActive() &&
              bridge.combatBannerText() == "WOUND: UTAHRAPTOR" &&
              rHit.snapshot.callboxActive &&
              rHit.snapshot.callboxText == "WOUND: UTAHRAPTOR" &&
              rHit.snapshot.reticleColor == ReticleColor::Red &&
              rHit.overlay.callBoxActive,
          "Shot hit triggers WOUND banner, callbox overlay, and red reticle hit-confirm");

    // 2. Hit-confirm reticle flash holds briefly after shot tick ends, then reverts.
    tick.sim.shotHitAnimal = false;
    raptor.hitThisTick = false;
    in.dtSec = 0.10;
    auto rHold = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.combatBannerActive() &&
              rHold.snapshot.reticleColor == ReticleColor::Red,
          "Wound banner and red hit-confirm reticle persist briefly across subsequent frames");

    // 3. Trophy down overrides wound banner with longer duration.
    raptor.incapacitatedThisTick = true;
    raptor.defeated = true;
    tick.sim.shotHitAnimal = true;
    in.dtSec = 0.05;
    auto rTrophy = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.combatBannerActive() &&
              bridge.combatBannerText() == "TROPHY DOWN: UTAHRAPTOR" &&
              rTrophy.snapshot.callboxText == "TROPHY DOWN: UTAHRAPTOR",
          "Defeated target triggers TROPHY DOWN banner over wound banner");

    // 4. Sedated target shows TARGET SEDATED banner.
    raptor.defeated = false;
    raptor.asleep = true;
    raptor.incapacitatedThisTick = true;
    auto rSedated = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.combatBannerActive() &&
              bridge.combatBannerText() == "TARGET SEDATED: UTAHRAPTOR" &&
              rSedated.snapshot.callboxText == "TARGET SEDATED: UTAHRAPTOR",
          "Sedated target triggers TARGET SEDATED banner");

    // 5. Explicit caller callbox takes precedence over combat banner.
    tick.sim.shotHitAnimal = false;
    raptor.incapacitatedThisTick = false;
    in.callboxActive = true;
    in.callboxText = "RADIO CALL";
    auto rCaller = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(rCaller.snapshot.callboxActive &&
              rCaller.snapshot.callboxText == "RADIO CALL",
          "Explicit caller callbox text takes precedence over combat banner");

    // 6. Combat banner decays cleanly to inactive after timeout.
    in.callboxActive = false;
    in.callboxText.clear();
    in.dtSec = 3.5;
    auto rExpired = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(!bridge.combatBannerActive() &&
              !rExpired.snapshot.callboxActive &&
              rExpired.snapshot.reticleColor == ReticleColor::Neutral,
          "Combat banner and hit-confirm reticle expire cleanly after duration");

    // 7. Already-defeated corpse hit does not falsely re-emit TROPHY DOWN.
    raptor.defeated = true;
    raptor.asleep = false;
    raptor.incapacitatedThisTick = false;
    tick.sim.shotHitAnimal = true;
    in.dtSec = 0.05;
    auto rCorpse = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.combatBannerText() == "WOUND: UTAHRAPTOR" &&
              rCorpse.snapshot.callboxText == "WOUND: UTAHRAPTOR",
          "Hitting already-defeated actor does not falsely re-emit TROPHY DOWN");

    // 8. RMB scope & binoculars reticle overlay show when active and hide when un-aiming.
    tick.sim.shotHitAnimal = false;
    in.dtSec = 0.5;
    in.scopeActive = true;
    auto rScope = bridge.updateFromFieldTick(tick, {raptor}, in);
    in.scopeActive = false;
    in.binocularsActive = true;
    auto rBinoc = bridge.updateFromFieldTick(tick, {raptor}, in);
    in.binocularsActive = false;
    auto rClear = bridge.updateFromFieldTick(tick, {raptor}, in);
    check(rScope.snapshot.reticleMode == ReticleMode::Scope &&
              rScope.overlay.opticsActive &&
              rBinoc.snapshot.reticleMode == ReticleMode::Binoculars &&
              rBinoc.overlay.opticsActive &&
              rClear.snapshot.reticleMode == ReticleMode::Default &&
              !rClear.overlay.opticsActive,
          "Scope and binoculars optics overlays activate cleanly and hide when un-aiming");

    // 9. Toggling night vision while binoculars stay active syncs OpticsState::mode().
    in.scopeActive = false;
    in.binocularsActive = true;
    in.nightVisionActive = false;
    (void)bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.session().hud().optics().mode() == OpticsMode::Binoculars &&
              !bridge.session().hud().optics().isNightVisionActive(),
          "Binoculars without night vision sets OpticsMode::Binoculars");
    in.nightVisionActive = true;
    (void)bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.session().hud().optics().mode() == OpticsMode::NightVisionBinocs &&
              bridge.session().hud().optics().isNightVisionActive(),
          "Enabling night vision while binoculars active switches to OpticsMode::NightVisionBinocs");
    in.nightVisionActive = false;
    (void)bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.session().hud().optics().mode() == OpticsMode::Binoculars &&
              !bridge.session().hud().optics().isNightVisionActive(),
          "Disabling night vision while binoculars active returns to OpticsMode::Binoculars");
    in.binocularsActive = false;
    (void)bridge.updateFromFieldTick(tick, {raptor}, in);
    check(bridge.session().hud().optics().mode() == OpticsMode::None,
          "Turning binoculars off clears OpticsMode::None");

    // 10. Transient combat banners suppress spurious UiClick callbox cue.
    {
        HudAudioDispatcher disp;
        HudSnapshot sBase{};
        sBase.vitals.health = 100.0f;
        sBase.vitals.maxHealth = 100.0f;
        sBase.weapon.name = "Rifle";
        (void)disp.diff(sBase);

        HudSnapshot sBanner = sBase;
        sBanner.callboxActive = true;
        sBanner.callboxText = "WOUND: UTAHRAPTOR";
        HudAudioTriggers sup{};
        sup.suppressCallboxClickCue = true;
        const auto suppressedEvents = disp.diff(sBanner, sup);
        bool sawSuppressedClick = false;
        for (const auto& ev : suppressedEvents) {
            if (ev.category == AudioCueCategory::UiClick) {
                sawSuppressedClick = true;
            }
        }
        check(!sawSuppressedClick,
              "Combat banner with suppressCallboxClickCue does not emit spurious UiClick");

        disp.reset();
        (void)disp.diff(sBase);
        HudSnapshot sRadio = sBase;
        sRadio.callboxActive = true;
        sRadio.callboxText = "RADIO CALL";
        const auto normalEvents = disp.diff(sRadio);
        bool sawNormalClick = false;
        for (const auto& ev : normalEvents) {
            if (ev.category == AudioCueCategory::UiClick) {
                sawNormalClick = true;
            }
        }
        check(normalEvents.size() > 0 && sawNormalClick,
              "Explicit caller callbox activation still emits UiClick");
    }

    // 11. Binoculars take precedence over scope/aiming when both are active,
    //     and AudioHudGameLoopHook::setAiming aliases setScopeActive cleanly.
    {
        in.binocularsActive = true;
        in.scopeActive = true;
        in.nightVisionActive = true;
        auto rBoth = bridge.updateFromFieldTick(tick, {raptor}, in);
        check(rBoth.snapshot.reticleMode == ReticleMode::Binoculars &&
                  bridge.session().hud().optics().mode() == OpticsMode::NightVisionBinocs &&
                  rBoth.overlay.opticsActive,
              "Binoculars take precedence over simultaneous scope/aiming flag");

        AudioHudGameLoopHook hook;
        hook.setAiming(true);
        check(hook.isAiming() && hook.scopeActive(),
              "AudioHudGameLoopHook::setAiming(true) activates scope state");
        hook.setAiming(false);
        check(!hook.isAiming() && !hook.scopeActive(),
              "AudioHudGameLoopHook::setAiming(false) clears scope state");
    }
}

int main(int argc, char** argv) {
    if (argc > 1) {
        runCorpusTests(argc, argv);
    } else {
        testMillibels();
        testSpatialAttenuationAndPan();
        testSoftwareMixer();
        testCrosshairBlendModes();
        testHudReticleCompassAndLayout();
        testHudAudioBridge();
        testWeatherAudio();
        testScriptAudio();
        testSoundScene();
        testSoundRuntimeAndWindConstants();
        testSoundEmittersAndDiagnostics();
        testHudScreensAndDialogs();
        testHudOptics();
        testHudFontAtlas();
        testHudCallBox();
        testCallBoxAudioBridge();
        testAudioBusController();
        testSoundRuntimeConsoleAndToggles();
        testHudRuntime();
        testHudRuntimeDiagnostics();
        testAudioHudSession();
        testLiveTargetAndEmitterLifecycle();
        testWeaponLoopController();
        testSoundRuntimeWeaponLoop();
        testVoicePauseAndPlaybackRate();
        testVoiceSeekAndInfo();
        testVoiceGainAndLoop();
        testVoiceFade();
        testVoicePosition();
        testVoiceRange();
        testVoiceQueriesAndBulkControls();
        testStemFadeAndPause();
        testStemGainRateAndPauseAll();
        testStemLoopPositionalAndRange();
        testStemPositionAndSeek();
        testSoundInfoStemAndAll();
        testSoundAllTargetSymmetry();
        testOutputMuteAndMasterGain();
        testOutputMetering();
        testOutputLimiter();
        testOutputBalanceAndMono();
        testDinoSoundAttenuationAndCullParity();
        testPlayerDamageHurtDeathParity();
        testPlayerPostureAndSessionReactions();
        testPlayerMessageAttachmentAndEquipFrame();
        testSessionDeployablesAndReclaim();
        testSessionDeployableLifecycle();
        testNonFiniteAndParseHardening();
        testLiveAudioHudIntegration();
        testAudioHudGameLoopHook();
        testCombatBannersAndOpticsToggle();
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        testHudD3D11OverlayWarp();
#endif
    }
    if (gFailures != 0) {
        std::cerr << "AUDIO_HUD_TESTS failed=" << gFailures << "\n";
        return 1;
    }
    std::cout << "AUDIO_HUD_TESTS passed\n";
    return 0;
}

#endif // PP_AUDIO_WASAPI_SMOKE_ONLY
