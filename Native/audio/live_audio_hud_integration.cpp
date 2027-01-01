#include "audio/live_audio_hud_integration.hpp"

#include "audio/hud_audio_bridge.hpp"
#include "core/audio_router.hpp"
#include "core/field_weapon.hpp"
#include "core/ground_walk.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

namespace pp::audio {

namespace {

inline constexpr double kRadToDegLocal = 57.2957795130823208768;

inline std::string toLowerAsciiLocal(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

inline std::string mapFieldCueToCueId(const pp::FieldAudioCueEvent& cue,
                                      AudioCueCategory& outCategory) {
    const char* rawName = pp::resolveCueSoundName(cue);
    std::string_view name = (rawName != nullptr) ? std::string_view(rawName) : std::string_view{};
    std::string_view group = (cue.soundGroup != nullptr) ? std::string_view(cue.soundGroup) : std::string_view{};

    if (pp::isPlayerHurtSoundSlot(cue.soundGroup, cue.soundSlot)) {
        outCategory = AudioCueCategory::PlayerPain;
        return std::string(kPlayerCuePain);
    }
    if (pp::isPlayerDeathSoundSlot(cue.soundGroup, cue.soundSlot)) {
        outCategory = AudioCueCategory::PlayerDeath;
        return std::string(kPlayerCueDeath);
    }
    if ((cue.soundGroup != nullptr && std::strcmp(cue.soundGroup, pp::kPlayerSoundGroup) == 0 &&
         cue.soundSlot == pp::kPlayerQuicksandSoundSlot) ||
        toLowerAsciiLocal(name) == "player-in-quicksand") {
        outCategory = AudioCueCategory::AmbientLoop;
        return std::string(kPlayerCueQuicksand);
    }
    if (pp::isPlayerFootstepCue(cue.soundGroup, cue.soundSlot)) {
        const std::string lowerName = toLowerAsciiLocal(name);
        outCategory = AudioCueCategory::FootstepDirt;
        if (lowerName.find("water") != std::string::npos ||
            lowerName.find("splash") != std::string::npos) {
            outCategory = AudioCueCategory::FootstepWater;
            return std::string(kPlayerCueFootWater);
        }
        if (lowerName.find("mud") != std::string::npos) {
            return std::string(kPlayerCueFootMud);
        }
        if (lowerName.find("stone") != std::string::npos) {
            return std::string(kPlayerCueFootStone);
        }
        return std::string(kPlayerCueFootDirt);
    }
    if (pp::isWeaponSoundGroup(cue.soundGroup)) {
        const std::string lowerName = toLowerAsciiLocal(name);
        outCategory = AudioCueCategory::WeaponFire;
        if (lowerName.find("noammo") != std::string::npos ||
            lowerName.find("no-ammo") != std::string::npos ||
            lowerName.find("no_ammo") != std::string::npos ||
            lowerName.find("dry") != std::string::npos ||
            lowerName.find("empty") != std::string::npos) {
            outCategory = AudioCueCategory::WeaponNoAmmo;
        } else if (lowerName.find("load") != std::string::npos ||
                   lowerName.find("reload") != std::string::npos ||
                   lowerName.find("cock") != std::string::npos ||
                   lowerName.find("pump") != std::string::npos ||
                   lowerName.find("powerup") != std::string::npos) {
            outCategory = AudioCueCategory::WeaponReload;
        } else if (lowerName.find("beep") != std::string::npos) {
            outCategory = AudioCueCategory::UiClick;
        } else if (lowerName.find("loop") != std::string::npos) {
            outCategory = AudioCueCategory::AmbientLoop;
        }
        if (!name.empty()) {
            return std::string(name);
        }
        return std::string(kWeaponCueRifleFire);
    }
    if (pp::isDinosaurFootstepSoundGroup(cue.soundGroup)) {
        const std::string lowerGroup = toLowerAsciiLocal(group);
        const std::string lowerName = toLowerAsciiLocal(name);
        const bool isSplash = (lowerGroup.find("splash") != std::string::npos) ||
                              (lowerGroup.find("water") != std::string::npos) ||
                              (lowerName.find("splash") != std::string::npos) ||
                              (lowerName.find("water") != std::string::npos);
        outCategory = isSplash
                          ? AudioCueCategory::FootstepWater
                          : AudioCueCategory::FootstepDirt;
        return name.empty()
                   ? std::string(isSplash ? kPlayerCueFootWater : kPlayerCueFootDirt)
                   : std::string(name);
    }
    if (!name.empty()) {
        const AudioCueCategory classified = classifyWavStem(name);
        outCategory = (classified != AudioCueCategory::Unknown)
                          ? classified
                          : AudioCueCategory::DinoVocal;
        return std::string(name);
    }
    if (group.empty() && name.empty()) {
        // Real FieldSession::step() emits wildlife calls with null soundGroup/soundName
        // (Native/core/field_session.hpp:1500-1507, matching AudioCueRouter::submitCue).
        outCategory = AudioCueCategory::DinoVocal;
        return {};
    }
    outCategory = AudioCueCategory::Unknown;
    return {};
}

inline pp::hud::CompassBlipKind actorBlipKind(const pp::FieldActorSyncState& actor) noexcept {
    if (actor.defeated) {
        return pp::hud::CompassBlipKind::Item;
    }
    if (actor.asleep) {
        return pp::hud::CompassBlipKind::Goal;
    }
    return pp::hud::CompassBlipKind::Dino;
}

} // namespace

pp::hud::HudSnapshot buildHudSnapshotFromFieldTick(
    const pp::FieldTickResult& tick,
    const std::vector<pp::FieldActorSyncState>& actors,
    const LiveAudioHudFrameInputs& inputs,
    float playerMaxHealth) {
    pp::hud::HudSnapshot snap{};
    snap.viewerX = tick.walk.cameraPose.eye.x;
    snap.viewerZ = tick.walk.cameraPose.eye.z;
    snap.viewerYawDeg = static_cast<float>(
        static_cast<double>(tick.walk.flyPose.yaw) * kRadToDegLocal);

    if (inputs.binocularsActive) {
        snap.reticleMode = pp::hud::ReticleMode::Binoculars;
    } else if (inputs.scopeActive) {
        snap.reticleMode = pp::hud::ReticleMode::Scope;
    } else if (tick.sim.aiming) {
        snap.reticleMode = pp::hud::ReticleMode::Indicator;
    } else {
        snap.reticleMode = pp::hud::ReticleMode::Default;
    }

    if (tick.sim.shotHitAnimal) {
        snap.reticleColor = pp::hud::ReticleColor::Red;
    } else if (tick.sim.aiming) {
        snap.reticleColor = pp::hud::ReticleColor::Green;
    } else {
        snap.reticleColor = pp::hud::ReticleColor::Neutral;
    }

    const bool discreteMode = (tick.equipmentMode == pp::kEquipmentModeDiscrete);
    const std::int32_t chargeDisplayCount =
        discreteMode
            ? 0
            : std::max(0, pp::getEquipmentDisplayCount(
                              tick.equipmentMode,
                              static_cast<std::int32_t>(tick.ammoInMagazine),
                              tick.chargeValue));
    const std::int32_t chargeDisplayMax =
        discreteMode
            ? 0
            : std::max(1, pp::getEquipmentMaxAmmoDisplay(
                              tick.equipmentMode,
                              static_cast<std::int32_t>(tick.magazineCapacity)));

    snap.weapon.name = inputs.weaponName.empty() ? std::string("rifle") : inputs.weaponName;
    snap.weapon.ammoIcon = inputs.ammoIcon;
    snap.weapon.ammoInMag = discreteMode ? static_cast<int>(tick.ammoInMagazine)
                                         : static_cast<int>(chargeDisplayCount);
    snap.weapon.maxMag = discreteMode ? static_cast<int>(tick.magazineCapacity)
                                      : static_cast<int>(chargeDisplayMax);
    snap.weapon.ammoReserve = static_cast<int>(tick.reserveAmmo);
    snap.weapon.reloading = tick.reloading;
    snap.weapon.reloadProgress = tick.reloadProgress;
    // Battery/energy weapons ([this+0x174] != 1) drive the continuous energy bar.
    snap.weapon.chargeMode = inputs.weaponChargeMode || !discreteMode;
    snap.weapon.charge = inputs.weaponChargeMode
                             ? inputs.weaponCharge
                             : (std::isfinite(tick.chargeValue) ? tick.chargeValue : 0.0f);
    snap.weapon.firing = tick.sim.weapon.fired || tick.sim.weapon.loopSoundActive || tick.sim.showShrinkBeam;
    if (snap.weapon.chargeMode) {
        snap.weapon.ammoIcon = pp::hud::HudAmmoIcon::Battery;
    }

    // Original crosshair: red for lethal weapons, green for non-lethal (tranq) weapons.
    {
        std::string wl = snap.weapon.name;
        std::transform(wl.begin(), wl.end(), wl.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        // Projectiles.sss DmgType: 1=Lethal (Shotgun/Sniper Rifle/2mm Rail Gun),
        // 2..5=Non-lethal (Tranq Pistol/Tranq Rifle/Electron Gun/Stun Gun/Sonic/Stasis/Shrink).
        const bool nonLethal = wl.find("tranq") != std::string::npos ||
                               wl.find("trank") != std::string::npos ||
                               wl.find("electro") != std::string::npos ||
                               wl.find("shock") != std::string::npos ||
                               wl.find("foam") != std::string::npos ||
                               wl.find("stun") != std::string::npos ||
                               wl.find("sonic") != std::string::npos ||
                               wl.find("stasis") != std::string::npos ||
                               wl.find("shrink") != std::string::npos;
        if (!tick.sim.shotHitAnimal) {
            snap.reticleColor = nonLethal ? pp::hud::ReticleColor::Green : pp::hud::ReticleColor::Red;
        }
        if (inputs.nightVisionActive) {
            snap.reticleColor = pp::hud::ReticleColor::Red;
        }
    }

    snap.vitals.health = tick.sim.playerHealth;
    snap.vitals.maxHealth = (std::isfinite(playerMaxHealth) && playerMaxHealth > 0.0f)
                                ? playerMaxHealth
                                : kPlayerDefaultMaxHealthRaw;
    // Right-hand segmented bar mirrors SDECrosshair::vtable[4] (0x0044010A,
    // bar_right_10..bar_right_100): bound to active weapon ammo/charge
    // ([this+0xa4] vs [this+0xbc]), draining from right to left toward the compass.
    // Charge/energy weapons (equipmentMode != kEquipmentModeDiscrete) scale chargeValue
    // by 10.0f against max 10 per vtable[6] (0x0045F194) and vtable[2] (0x004611EF).
    if (!discreteMode) {
        snap.vitals.stamina = static_cast<float>(std::min(chargeDisplayCount, chargeDisplayMax));
        snap.vitals.maxStamina = static_cast<float>(chargeDisplayMax);
    } else if (tick.magazineCapacity > 0u) {
        snap.vitals.stamina = static_cast<float>(
            std::min(tick.ammoInMagazine, tick.magazineCapacity));
        snap.vitals.maxStamina = static_cast<float>(tick.magazineCapacity);
    } else if (tick.ammoInMagazine > 0u) {
        snap.vitals.stamina = static_cast<float>(tick.ammoInMagazine);
        snap.vitals.maxStamina = static_cast<float>(tick.ammoInMagazine);
    } else {
        snap.vitals.stamina = 0.0f;
        snap.vitals.maxStamina = 1.0f;
    }
    snap.vitals.windDirDeg = inputs.windDirDeg;
    snap.vitals.windSpeedMps = inputs.windSpeedMps;
    snap.vitals.coverScentActive = inputs.coverScentActive;
    snap.vitals.coverScentRemaining = inputs.coverScentRemaining;

    snap.callboxActive = inputs.callboxActive;
    snap.callboxText = inputs.callboxText;
    snap.showHudTime = tick.mission.hasTimeLimit;
    snap.missionTimeSeconds = static_cast<float>(
        tick.mission.hasTimeLimit ? tick.mission.remainingTimeSeconds : tick.mission.elapsedSeconds);

    snap.blips.reserve(actors.size());
    for (const pp::FieldActorSyncState& actor : actors) {
        if (actor.portaledAway) continue;
        pp::hud::RadarBlipInput blip{};
        blip.id = actor.actorName.empty()
                      ? ("actor_" + std::to_string(actor.actorId))
                      : actor.actorName;
        blip.kind = actorBlipKind(actor);
        blip.worldX = actor.position.x;
        blip.worldZ = actor.position.z;
        snap.blips.push_back(std::move(blip));
    }

    return snap;
}

ListenerState buildListenerFromZoneWalk(const pp::ZoneWalkFrame& walk) noexcept {
    const float yaw = std::isfinite(walk.flyPose.yaw) ? walk.flyPose.yaw : 0.0f;
    const float pitch = std::isfinite(walk.flyPose.pitch) ? walk.flyPose.pitch : 0.0f;
    const float sy = std::sin(yaw);
    const float cy = std::cos(yaw);
    const float sp = std::sin(pitch);
    const float cp = std::cos(pitch);

    ListenerState listener{};
    listener.position = {
        walk.cameraPose.eye.x,
        walk.cameraPose.eye.y,
        walk.cameraPose.eye.z,
    };
    // +Z forward at yaw=0, +X right at yaw=0, +Y up.
    listener.forward = {sy * cp, sp, cy * cp};
    listener.right = {cy, 0.0f, -sy};
    listener.up = {-sy * sp, cp, -cy * sp};
    return listener;
}

// Forwarding proxy keeping AudioHudSession / SoundRuntime transparently bound
// to whichever IAudioBackend is currently active (e.g. seamlessly redirecting
// all session, callbox, equipment, and damage audio to SoftwareAudioMixer if
// WasapiAudioBackend::initialize() fails at runtime).
class LiveAudioHudIntegration::BackendProxy final : public IAudioBackend {
public:
    explicit BackendProxy(IAudioBackend* target) noexcept : target_(target) {}

    void setTarget(IAudioBackend* target) noexcept { target_ = target; }
    IAudioBackend* target() const noexcept { return target_; }

    std::uint32_t outputSampleRate() const noexcept override {
        return target_ ? target_->outputSampleRate() : 44100u;
    }
    VoiceHandle play(const AudioClip& clip, const SpatialSoundParams& params) override {
        return target_ ? target_->play(clip, params) : kInvalidVoice;
    }
    void stop(VoiceHandle handle) override {
        if (target_) target_->stop(handle);
    }
    void stopAll() override {
        if (target_) target_->stopAll();
    }
    bool isPlaying(VoiceHandle handle) const noexcept override {
        return target_ ? target_->isPlaying(handle) : false;
    }
    std::size_t activeVoiceCount() const noexcept override {
        return target_ ? target_->activeVoiceCount() : 0u;
    }
    void setListener(const ListenerState& listener) noexcept override {
        if (target_) target_->setListener(listener);
    }
    void setMasterGain(float gain) noexcept override {
        if (target_) target_->setMasterGain(gain);
    }
    float masterGain() const noexcept override {
        return target_ ? target_->masterGain() : 0.0f;
    }
    void setMuted(bool muted) noexcept override {
        if (target_) target_->setMuted(muted);
    }
    bool isMuted() const noexcept override {
        return target_ ? target_->isMuted() : false;
    }
    OutputMeterSnapshot outputMeter() const noexcept override {
        return target_ ? target_->outputMeter() : OutputMeterSnapshot{};
    }
    void resetOutputMeter() noexcept override {
        if (target_) target_->resetOutputMeter();
    }
    void setLimiterMode(OutputLimiterMode mode) noexcept override {
        if (target_) target_->setLimiterMode(mode);
    }
    OutputLimiterMode limiterMode() const noexcept override {
        return target_ ? target_->limiterMode() : OutputLimiterMode::HardClip;
    }
    void setOutputBalance(float balance) noexcept override {
        if (target_) target_->setOutputBalance(balance);
    }
    float outputBalance() const noexcept override {
        return target_ ? target_->outputBalance() : 0.0f;
    }
    void setOutputMono(bool mono) noexcept override {
        if (target_) target_->setOutputMono(mono);
    }
    bool isOutputMono() const noexcept override {
        return target_ ? target_->isOutputMono() : false;
    }
    bool updateVoiceParams(VoiceHandle handle, const SpatialSoundParams& params) noexcept override {
        return target_ ? target_->updateVoiceParams(handle, params) : false;
    }
    bool setVoicePaused(VoiceHandle handle, bool paused) noexcept override {
        return target_ ? target_->setVoicePaused(handle, paused) : false;
    }
    bool isVoicePaused(VoiceHandle handle) const noexcept override {
        return target_ ? target_->isVoicePaused(handle) : false;
    }
    bool setVoicePlaybackRate(VoiceHandle handle, float rate) noexcept override {
        return target_ ? target_->setVoicePlaybackRate(handle, rate) : false;
    }
    float voicePlaybackRate(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voicePlaybackRate(handle) : 0.0f;
    }
    bool setVoiceGain(VoiceHandle handle, float gain) noexcept override {
        return target_ ? target_->setVoiceGain(handle, gain) : false;
    }
    float voiceGain(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voiceGain(handle) : 0.0f;
    }
    bool fadeVoiceGain(VoiceHandle handle, float targetGain, double durationSec, bool stopAtEnd) noexcept override {
        return target_ ? target_->fadeVoiceGain(handle, targetGain, durationSec, stopAtEnd) : false;
    }
    bool isVoiceFading(VoiceHandle handle) const noexcept override {
        return target_ ? target_->isVoiceFading(handle) : false;
    }
    bool setVoiceLoop(VoiceHandle handle, bool loop) noexcept override {
        return target_ ? target_->setVoiceLoop(handle, loop) : false;
    }
    bool isVoiceLooping(VoiceHandle handle) const noexcept override {
        return target_ ? target_->isVoiceLooping(handle) : false;
    }
    bool setVoicePosition(VoiceHandle handle, const Vec3& position) noexcept override {
        return target_ ? target_->setVoicePosition(handle, position) : false;
    }
    Vec3 voicePosition(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voicePosition(handle) : Vec3{};
    }
    bool setVoicePositional(VoiceHandle handle, bool positional) noexcept override {
        return target_ ? target_->setVoicePositional(handle, positional) : false;
    }
    bool isVoicePositional(VoiceHandle handle) const noexcept override {
        return target_ ? target_->isVoicePositional(handle) : false;
    }
    std::size_t stopStem(std::string_view stem) override {
        return target_ ? target_->stopStem(stem) : 0u;
    }
    std::size_t setStemPaused(std::string_view stem, bool paused) override {
        return target_ ? target_->setStemPaused(stem, paused) : 0u;
    }
    std::size_t setAllVoicesPaused(bool paused) override {
        return target_ ? target_->setAllVoicesPaused(paused) : 0u;
    }
    std::size_t activeStemCount(std::string_view stem) const override {
        return target_ ? target_->activeStemCount(stem) : 0u;
    }
    std::size_t setStemGain(std::string_view stem, float gain) override {
        return target_ ? target_->setStemGain(stem, gain) : 0u;
    }
    std::size_t setStemPlaybackRate(std::string_view stem, float rate) override {
        return target_ ? target_->setStemPlaybackRate(stem, rate) : 0u;
    }
    std::size_t setStemLoop(std::string_view stem, bool loop) override {
        return target_ ? target_->setStemLoop(stem, loop) : 0u;
    }
    std::size_t setStemPositional(std::string_view stem, bool positional) override {
        return target_ ? target_->setStemPositional(stem, positional) : 0u;
    }
    std::size_t setStemPosition(std::string_view stem, const Vec3& position) override {
        return target_ ? target_->setStemPosition(stem, position) : 0u;
    }
    std::size_t setStemRange(std::string_view stem, float minDistance, float maxDistance, float rolloffFactor) override {
        return target_ ? target_->setStemRange(stem, minDistance, maxDistance, rolloffFactor) : 0u;
    }
    std::size_t setStemPositionSec(std::string_view stem, double seconds) override {
        return target_ ? target_->setStemPositionSec(stem, seconds) : 0u;
    }
    std::size_t fadeStem(std::string_view stem, float targetGain, double durationSec, bool stopAtEnd) override {
        return target_ ? target_->fadeStem(stem, targetGain, durationSec, stopAtEnd) : 0u;
    }
    std::size_t fadeAllVoices(float targetGain, double durationSec, bool stopAtEnd) override {
        return target_ ? target_->fadeAllVoices(targetGain, durationSec, stopAtEnd) : 0u;
    }
    bool setVoiceRange(VoiceHandle handle, float minDistance, float maxDistance, float rolloffFactor) noexcept override {
        return target_ ? target_->setVoiceRange(handle, minDistance, maxDistance, rolloffFactor) : false;
    }
    float voiceMinDistance(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voiceMinDistance(handle) : 0.0f;
    }
    float voiceMaxDistance(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voiceMaxDistance(handle) : 0.0f;
    }
    float voiceRolloffFactor(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voiceRolloffFactor(handle) : 0.0f;
    }
    bool setVoicePositionSec(VoiceHandle handle, double seconds) noexcept override {
        return target_ ? target_->setVoicePositionSec(handle, seconds) : false;
    }
    double voicePositionSec(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voicePositionSec(handle) : 0.0;
    }
    double voiceDurationSec(VoiceHandle handle) const noexcept override {
        return target_ ? target_->voiceDurationSec(handle) : 0.0;
    }
    std::vector<VoiceSnapshot> activeVoiceSnapshots() const override {
        return target_ ? target_->activeVoiceSnapshots() : std::vector<VoiceSnapshot>{};
    }

private:
    IAudioBackend* target_ = nullptr;
};

LiveAudioHudIntegration::LiveAudioHudIntegration(LiveAudioHudConfig config)
    : config_(std::move(config)) {
    if (config_.useWasapiIfAvailable && WasapiAudioBackend::isCompiledIn()) {
        ownedWasapi_ = std::make_unique<WasapiAudioBackend>(config_.sampleRate);
        activeBackend_ = ownedWasapi_.get();
        backendStatus_ = "wasapi_pending_init";
    } else {
        ownedSoftware_ = std::make_unique<SoftwareAudioMixer>(config_.sampleRate);
        activeBackend_ = ownedSoftware_.get();
        if (config_.useWasapiIfAvailable) {
            backendStatus_ = "software_fallback_wasapi_disabled";
            stats_.usingSoftwareFallback = true;
        } else {
            backendStatus_ = "software_mixer";
        }
    }
    backendProxy_ = std::make_unique<BackendProxy>(activeBackend_);
    session_ = std::make_unique<AudioHudSession>(*backendProxy_);
    session_->sound().setAmbientSoundsEnabled(config_.enableAmbientLoop);
    session_->hud().config().viewportWidth = config_.viewportWidth;
    session_->hud().config().viewportHeight = config_.viewportHeight;
}

LiveAudioHudIntegration::LiveAudioHudIntegration(IAudioBackend& externalBackend,
                                                 LiveAudioHudConfig config)
    : config_(std::move(config)),
      activeBackend_(&externalBackend) {
    backendStatus_ = "external_backend";
    backendProxy_ = std::make_unique<BackendProxy>(activeBackend_);
    session_ = std::make_unique<AudioHudSession>(*backendProxy_);
    session_->sound().setAmbientSoundsEnabled(config_.enableAmbientLoop);
    session_->hud().config().viewportWidth = config_.viewportWidth;
    session_->hud().config().viewportHeight = config_.viewportHeight;
}

LiveAudioHudIntegration::~LiveAudioHudIntegration() {
    shutdownOutput();
}

bool LiveAudioHudIntegration::loadCorpus(const std::filesystem::path& audioDir,
                                         const std::filesystem::path& scriptsDir,
                                         const std::filesystem::path& stxDir,
                                         std::vector<std::string>* errors) {
    return session_->loadCorpus(audioDir, scriptsDir, stxDir, errors);
}

void copyBackendOutputSettings(const IAudioBackend& src, IAudioBackend& dst) noexcept {
    dst.setMasterGain(src.masterGain());
    dst.setMuted(src.isMuted());
    dst.setLimiterMode(src.limiterMode());
    dst.setOutputBalance(src.outputBalance());
    dst.setOutputMono(src.isOutputMono());
}

void stopPersistentAudioAndScheduled(IAudioBackend* activeBackend,
                                     AudioHudSession* session,
                                     VoiceHandle& ambientLoopVoice,
                                     float& ambientLoopGain,
                                     LiveAudioHudStats& stats) noexcept {
    if (ambientLoopVoice != kInvalidVoice && activeBackend) {
        activeBackend->stop(ambientLoopVoice);
    }
    ambientLoopVoice = kInvalidVoice;
    ambientLoopGain = -1.0f;
    stats.ambientLoopActive = false;
    if (session) {
        SoundRuntime& sr = session->sound();
        sr.stopWeather();
        sr.stopAllEmitters();
        sr.stopCallBoxLoop();
        sr.stopWeaponLoop();
        sr.scheduler().clear();
    }
    stats.weatherLoopActive = false;
}

void LiveAudioHudIntegration::setUseWasapiIfAvailable(bool enable) noexcept {
    config_.useWasapiIfAvailable = enable;
    const bool isOwning = (ownedWasapi_ != nullptr || ownedSoftware_ != nullptr);
    if (!isOwning) {
        return;
    }
    if (!enable) {
        stopPersistentAudioAndScheduled(
            activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
        if (!ownedSoftware_) {
            ownedSoftware_ = std::make_unique<SoftwareAudioMixer>(config_.sampleRate);
        }
        if (activeBackend_ && activeBackend_ != ownedSoftware_.get()) {
            copyBackendOutputSettings(*activeBackend_, *ownedSoftware_);
        }
        if (ownedWasapi_) {
            ownedWasapi_->shutdown();
        }
        activeBackend_ = ownedSoftware_.get();
        if (backendProxy_) {
            backendProxy_->setTarget(activeBackend_);
        }
        backendStatus_ = "software_mixer";
        stats_.wasapiInitialized = false;
        stats_.usingSoftwareFallback = false;
    } else if (WasapiAudioBackend::isCompiledIn()) {
        if (!ownedWasapi_) {
            ownedWasapi_ = std::make_unique<WasapiAudioBackend>(config_.sampleRate);
        }
        if (!ownedWasapi_->isInitialized()) {
            stopPersistentAudioAndScheduled(
                activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
            if (activeBackend_ && activeBackend_ != ownedWasapi_.get()) {
                copyBackendOutputSettings(*activeBackend_, *ownedWasapi_);
            }
            activeBackend_ = ownedWasapi_.get();
            if (backendProxy_) {
                backendProxy_->setTarget(activeBackend_);
            }
            backendStatus_ = "wasapi_pending_init";
            stats_.wasapiInitialized = false;
            stats_.usingSoftwareFallback = false;
        }
    }
}

bool LiveAudioHudIntegration::initializeOutput() {
    const bool isOwning = (ownedWasapi_ != nullptr || ownedSoftware_ != nullptr);
    if (isOwning && !config_.useWasapiIfAvailable) {
        stopPersistentAudioAndScheduled(
            activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
        if (!ownedSoftware_) {
            ownedSoftware_ = std::make_unique<SoftwareAudioMixer>(config_.sampleRate);
        }
        if (activeBackend_ && activeBackend_ != ownedSoftware_.get()) {
            copyBackendOutputSettings(*activeBackend_, *ownedSoftware_);
        }
        if (ownedWasapi_) {
            ownedWasapi_->shutdown();
        }
        activeBackend_ = ownedSoftware_.get();
        if (backendProxy_) {
            backendProxy_->setTarget(activeBackend_);
        }
        backendStatus_ = "software_mixer";
        stats_.wasapiInitialized = false;
        stats_.usingSoftwareFallback = false;
        return false;
    }
    if (!ownedWasapi_) {
        backendStatus_ = activeBackend_ ? backendStatus_ : "no_backend";
        stats_.wasapiInitialized = false;
        return false;
    }
    if (ownedWasapi_->isInitialized()) {
        if (activeBackend_ && activeBackend_ != ownedWasapi_.get()) {
            stopPersistentAudioAndScheduled(
                activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
            copyBackendOutputSettings(*activeBackend_, *ownedWasapi_);
        }
        activeBackend_ = ownedWasapi_.get();
        if (backendProxy_) {
            backendProxy_->setTarget(activeBackend_);
        }
        stats_.wasapiInitialized = true;
        stats_.usingSoftwareFallback = false;
        return true;
    }
    if (ownedWasapi_->initialize()) {
        if (activeBackend_ && activeBackend_ != ownedWasapi_.get()) {
            stopPersistentAudioAndScheduled(
                activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
            copyBackendOutputSettings(*activeBackend_, *ownedWasapi_);
        }
        activeBackend_ = ownedWasapi_.get();
        if (backendProxy_) {
            backendProxy_->setTarget(activeBackend_);
        }
        backendStatus_ = "wasapi_active";
        stats_.wasapiInitialized = true;
        stats_.usingSoftwareFallback = false;
        return true;
    }
    // Gracefully fall back to a deterministic software mixer so the live game
    // loop continues dispatching cues and updating telemetry without an endpoint.
    stopPersistentAudioAndScheduled(
        activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
    if (!ownedSoftware_) {
        ownedSoftware_ = std::make_unique<SoftwareAudioMixer>(config_.sampleRate);
    }
    if (activeBackend_ && activeBackend_ != ownedSoftware_.get()) {
        copyBackendOutputSettings(*activeBackend_, *ownedSoftware_);
    }
    activeBackend_ = ownedSoftware_.get();
    if (backendProxy_) {
        backendProxy_->setTarget(activeBackend_);
    }
    backendStatus_ = ownedWasapi_->statusMessage() + " (software fallback active)";
    stats_.wasapiInitialized = false;
    stats_.usingSoftwareFallback = true;
    return false;
}

void LiveAudioHudIntegration::shutdownOutput() noexcept {
    stopPersistentAudioAndScheduled(
        activeBackend_, session_.get(), ambientLoopVoice_, ambientLoopGain_, stats_);
    if (ownedWasapi_) {
        ownedWasapi_->shutdown();
        stats_.wasapiInitialized = false;
    }
}

std::vector<CuePlayResult> LiveAudioHudIntegration::dispatchFieldAudioCues(
    const std::vector<pp::FieldAudioCueEvent>& cues,
    const pp::FieldTickResult& tick,
    const ListenerState& listener,
    std::size_t& outStoppedCount,
    bool skipPlayerHurtCue,
    bool skipPlayerDeathCue,
    const std::vector<pp::FieldActorSyncState>* actors,
    bool skipLoopStart) {
    std::vector<CuePlayResult> results;
    outStoppedCount = 0u;
    if (cues.empty() || !activeBackend_) {
        return results;
    }

    SoundRuntime& sr = session_->sound();
    results.reserve(cues.size());

    for (const pp::FieldAudioCueEvent& cue : cues) {
        if (skipPlayerHurtCue && pp::isPlayerHurtSoundSlot(cue.soundGroup, cue.soundSlot)) {
            continue;
        }
        if (skipPlayerDeathCue && pp::isPlayerDeathSoundSlot(cue.soundGroup, cue.soundSlot)) {
            continue;
        }
        AudioCueCategory category = AudioCueCategory::Unknown;
        const std::string cueId = mapFieldCueToCueId(cue, category);

        if (cue.stopLoop) {
            if (!cueId.empty()) {
                outStoppedCount += activeBackend_->stopStem(cueId);
                if (cueId == kPlayerCueQuicksand) {
                    outStoppedCount += activeBackend_->stopStem("player-in-quicksand");
                } else if (cueId == kWeaponCueShrinkrayLoop || cueId == "ws-shrinkray-hum-loop") {
                    outStoppedCount += activeBackend_->stopStem("ws-shrinkray-hum-loop");
                    outStoppedCount += activeBackend_->stopStem("ws-shrinkray-fire");
                } else if (cueId == kWeaponCueElectronRodLoop || cueId == "ws-electron-rod") {
                    outStoppedCount += activeBackend_->stopStem("ws-electron-rod");
                } else if (cueId == kWeaponCueRailgunLoop || cueId == "ws-railgun-loop") {
                    outStoppedCount += activeBackend_->stopStem("ws-railgun-loop");
                }
            }
            ++stats_.fieldAudioCuesStopped;
            continue;
        }
        if (!sr.soundEnabled()) {
            continue;
        }
        if (skipLoopStart && cue.looping) {
            continue;
        }
        if (cueId == kPlayerCueQuicksand && cue.looping) {
            // Never stack multiple overlapping quicksand loop voices.
            (void)activeBackend_->stopStem(kPlayerCueQuicksand);
            (void)activeBackend_->stopStem("player-in-quicksand");
        }

        SpatialSoundParams params{};
        const bool spatial = pp::isVoiceSpatialized(cue.soundGroup);
        params.positional = spatial;
        params.loop = cue.looping;
        params.baseGain = (std::isfinite(cue.gainScale) && cue.gainScale > 0.0f)
                              ? cue.gainScale
                              : 1.0f;
        params.playbackRate = (std::isfinite(cue.pitchScale) && cue.pitchScale > 0.0f)
                                  ? cue.pitchScale
                                  : 1.0f;
        params.minDistance = config_.defaultMinDistance;
        params.maxDistance = config_.maxAudioDistance;
        params.position = spatial
                              ? Vec3{cue.position.x, cue.position.y, cue.position.z}
                              : Vec3{tick.walk.cameraPose.eye.x,
                                     tick.walk.cameraPose.eye.y,
                                     tick.walk.cameraPose.eye.z};
        params = sr.buses().applyBusGain(AudioBus::Sfx, params);

        auto resolveActorSpecies = [&](const pp::FieldAudioCueEvent& ev) -> std::string_view {
            if (actors == nullptr || actors->empty() || ev.actorId == pp::kInvalidActorId) {
                return {};
            }
            for (const pp::FieldActorSyncState& actor : *actors) {
                if (actor.actorId == ev.actorId) {
                    return !actor.speciesName.empty()
                               ? std::string_view(actor.speciesName)
                               : std::string_view(actor.actorName);
                }
            }
            return {};
        };

        CuePlayResult played{};
        if (pp::isDinosaurFootstepSoundGroup(cue.soundGroup)) {
            const char* rawName = pp::resolveCueSoundName(cue);
            if (rawName == nullptr || *rawName == '\0') {
                const std::string lowerGroup =
                    (cue.soundGroup != nullptr) ? toLowerAsciiLocal(cue.soundGroup) : std::string{};
                const bool isSplash =
                    (lowerGroup.find("splash") != std::string::npos) ||
                    (lowerGroup.find("water") != std::string::npos);
                played = playDinoCue(
                    *activeBackend_,
                    sr.bank(),
                    sr.cues(),
                    resolveActorSpecies(cue),
                    isSplash ? DinoCueKind::Splash : DinoCueKind::Foot,
                    listener,
                    params,
                    static_cast<std::size_t>(cue.animalIndex));
            }
        }
        if (played.handle == kInvalidVoice && category == AudioCueCategory::DinoVocal &&
            cueId.empty()) {
            const float dx = cue.position.x - listener.position.x;
            const float dz = cue.position.z - listener.position.z;
            const float distSq = dx * dx + dz * dz;
            const double actorCdUntil =
                (cue.actorId != pp::kInvalidActorId && dinoVocalCooldownUntilSec_.count(cue.actorId))
                    ? dinoVocalCooldownUntilSec_[cue.actorId]
                    : 0.0;
            // Exact PrimalPrey.exe SDinoSound 3D cull distance (400.0f @ 0x004C59C0 / 0x004C5A0C)
            // and SDXSound3DBuffer default minDistance (1.0f @ 0x00592325), with SDinosaur::PlayRoar
            // (0x0044E40D) juvenile volume/pitch scaling when actorScale < 0.5f.
            const float cullDist =
                (std::isfinite(config_.maxAudioDistance) && config_.maxAudioDistance > 0.0f)
                    ? std::min(config_.maxAudioDistance, pp::kSoundCullDistance)
                    : pp::kSoundCullDistance;
            const bool vocalAllowed =
                distSq <= (cullDist * cullDist) &&
                elapsedAudioTimeSec_ >= globalDinoVocalCooldownUntilSec_ &&
                elapsedAudioTimeSec_ >= actorCdUntil;
            if (!vocalAllowed) {
                continue;
            }
            const std::string_view species = resolveActorSpecies(cue);
            if (!species.empty()) {
                const OriginalDinoRoarPitchVolume roarPV =
                    computeOriginalDinoRoarPitchVolume(cue.pitchScale);
                params.minDistance = pp::kOriginalSound3DMinDistance;
                params.maxDistance = cullDist;
                params.baseGain *= roarPV.volume;
                played = playDinoCue(
                    *activeBackend_,
                    sr.bank(),
                    sr.cues(),
                    species,
                    DinoCueKind::Vocal,
                    listener,
                    params,
                    static_cast<std::size_t>(cue.animalIndex));
                if (played.handle != kInvalidVoice) {
                    if (config_.dinoVocalActorCooldownSec > 0.0 && cue.actorId != pp::kInvalidActorId) {
                        const double jitter = static_cast<double>((cue.actorId * 2654435761u) % 8000u) * 0.001;
                        dinoVocalCooldownUntilSec_[cue.actorId] =
                            elapsedAudioTimeSec_ + config_.dinoVocalActorCooldownSec + jitter;
                    }
                    if (config_.dinoVocalGlobalCooldownSec > 0.0) {
                        globalDinoVocalCooldownUntilSec_ =
                            elapsedAudioTimeSec_ + config_.dinoVocalGlobalCooldownSec;
                    }
                }
            }
        }
        if (played.handle == kInvalidVoice && !cueId.empty()) {
            played = playCueAt(*activeBackend_, sr.bank(), sr.cues(), cueId, listener, params);
            if (played.handle == kInvalidVoice) {
                // Direct WAV stem lookup for raw stems emitted by FieldSession::step()
                // (e.g. "ws-railgun-loop", "ws-shrinkray-hum-loop", dino footstep/call stems)
                // so looping/named cues play their exact stem and match stopStem(cueId).
                if (const AudioClip* clip = sr.bank().findClip(cueId)) {
                    played.stem = clip->stem;
                    played.gains = computeSpatialGains(listener, params);
                    activeBackend_->setListener(listener);
                    played.handle = activeBackend_->play(*clip, params);
                }
            }
        }
        if (played.handle == kInvalidVoice && category != AudioCueCategory::Unknown) {
            const std::size_t variant =
                (category == AudioCueCategory::DinoVocal)
                    ? static_cast<std::size_t>(cue.animalIndex)
                    : 0u;
            played = playCategoryAt(*activeBackend_, sr.bank(), category, variant, listener, params);
        }
        if (played.handle != kInvalidVoice) {
            results.push_back(played);
            ++stats_.fieldAudioCuesDispatched;
        }
    }

    return results;
}

LiveAudioHudFrameResult LiveAudioHudIntegration::updateFromFieldTick(
    const pp::FieldTickResult& tick,
    const std::vector<pp::FieldActorSyncState>& actors,
    const LiveAudioHudFrameInputs& inputs) {
    LiveAudioHudFrameResult out{};
    out.snapshot = buildHudSnapshotFromFieldTick(tick, actors, inputs, config_.playerMaxHealth);
    out.listener = buildListenerFromZoneWalk(tick.walk);

    if (activeBackend_) {
        activeBackend_->setListener(out.listener);
        ++stats_.listenerUpdates;
    }

    HudAudioTriggers triggers = inputs.extraTriggers;
    if (tick.sim.weapon.dryFired) {
        triggers.dryFireAttempt = true;
    }

    // Trigger SPlayer::vtable[37] hurt flash inside AudioHudSession when a new
    // hurt event arrives from FieldRuntime (including consecutive hits while a
    // previous hurt flash is still fading out). Skip on Succeeded ticks, and
    // skip stale hurtFlash.active (without newDamageTaken) on Failed ticks or
    // when the player is already dead so timeout failures and post-death ticks
    // never play phantom pain/death audio or arm an internal hurt flash while
    // still allowing a same-tick lethal hit cue.
    const bool newDamageTaken = (tick.sim.playerDamageTaken > 0.0f);
    const bool fieldHurtNow = tick.sim.hurtFlash.active || newDamageTaken;
    const bool playerHealthPositive = (tick.sim.playerHealth > 0.0f);
    const bool missionSucceededNow = (tick.mission.status == pp::MissionStatus::Succeeded);
    const bool missionFailedNow = (tick.mission.status == pp::MissionStatus::Failed);
    bool skipHurtCueThisFrame =
        missionSucceededNow || ((missionFailedNow || !playerHealthPositive) && !newDamageTaken);
    bool skipDeathCueThisFrame =
        missionSucceededNow || ((missionFailedNow || !playerHealthPositive) && !newDamageTaken);
    if (!missionSucceededNow &&
        (newDamageTaken ||
         (!missionFailedNow && playerHealthPositive &&
          tick.sim.hurtFlash.active && !prevHurtFlashActive_))) {
        const float postHealth =
            std::isfinite(tick.sim.playerHealth) ? std::max(0.0f, tick.sim.playerHealth) : 0.0f;
        const float hitDamage = newDamageTaken ? tick.sim.playerDamageTaken : 10.0f;
        // FieldSession reports post-damage playerHealth. Reconstruct pre-hit health
        // matching evaluatePlayerProjectileDamage()'s kPlayerDamageDivisor scaling so
        // non-lethal hits stay alive (> 0) and lethal hits (postHealth == 0) trigger death.
        const float preHitHealth =
            (newDamageTaken || postHealth > 0.0f)
                ? (postHealth + (hitDamage / kPlayerDamageDivisor))
                : 0.0f;
        const auto hitRes = session_->applyPlayerProjectileHit(
            preHitHealth,
            false,
            hitDamage,
            0,
            true,
            0,
            0);
        if (!hitRes.soundEvents.empty()) {
            skipHurtCueThisFrame = true;
            skipDeathCueThisFrame = hitRes.damage.triggeredDeath;
            triggers.suppressHealthDropCues = true;
        } else if (hitRes.damage.triggeredDeath) {
            // Never play a co-emitted pain cue on a lethal hit even if the
            // session's death slot had no bound WAV clip; let the sim death
            // cue try to play instead.
            skipHurtCueThisFrame = true;
            triggers.suppressHealthDropCues = true;
        }
    }
    prevHurtFlashActive_ =
        (tick.mission.status == pp::MissionStatus::Active) && playerHealthPositive && fieldHurtNow;

    const double dtSec = (std::isfinite(inputs.dtSec) && inputs.dtSec >= 0.0)
                             ? inputs.dtSec
                             : (1.0 / 60.0);

    elapsedAudioTimeSec_ += dtSec;

    // Decay transient mission-outcome banner timer before checking new events.
    combatBannerRemainingSec_ = std::max(0.0, combatBannerRemainingSec_ - dtSec);
    if (combatBannerRemainingSec_ <= 0.0) {
        combatBannerText_.clear();
    }
    reticleHitConfirmRemainingSec_ = std::max(0.0, reticleHitConfirmRemainingSec_ - dtSec);

    auto formatActorLabel = [](const pp::FieldActorSyncState* actor) -> std::string {
        if (actor == nullptr) {
            return {};
        }
        const std::string& raw = !actor->speciesName.empty() ? actor->speciesName : actor->actorName;
        std::string out;
        out.reserve(raw.size());
        for (unsigned char ch : raw) {
            if (ch >= 'a' && ch <= 'z') {
                out.push_back(static_cast<char>(ch - ('a' - 'A')));
            } else {
                out.push_back(static_cast<char>(ch));
            }
        }
        return out;
    };

    const pp::FieldActorSyncState* downedActor = nullptr;
    const pp::FieldActorSyncState* hitActor = nullptr;
    for (const pp::FieldActorSyncState& actor : actors) {
        if (actor.incapacitatedThisTick && downedActor == nullptr) {
            downedActor = &actor;
        }
        if (actor.hitThisTick && hitActor == nullptr) {
            hitActor = &actor;
        }
        if (tick.sim.hitAnimalId != pp::kInvalidActorId && actor.actorId == tick.sim.hitAnimalId) {
            if (actor.incapacitatedThisTick) {
                downedActor = &actor;
            } else if (tick.sim.shotHitAnimal || actor.hitThisTick) {
                hitActor = &actor;
            }
        }
    }

    bool missionOutcomeTriggered = false;
    bool playMissionFailedCue = false;
    if (tick.mission.status != prevMissionStatus_) {
        if (tick.mission.status == pp::MissionStatus::Succeeded) {
            combatBannerText_ = "HUNT COMPLETE";
            combatBannerRemainingSec_ = 4.0;
            missionOutcomeTriggered = true;
            triggers.vortexClaim = true;
            prevInputScopeActive_ = false;
            prevInputBinocActive_ = false;
            prevInputNightVisionActive_ = false;
            if (session_) {
                session_->clearPlayerHurtFlash();
                session_->resetDeployables();
                session_->hud().optics().clearOptics();
                session_->hud().clearPendingEquipmentEvents();
                session_->hud().callBox().unequip(&session_->hud().screens());
                (void)session_->hud().callBox().drainAudioEvents();
                session_->sound().scheduler().clear();
                session_->sound().stopCallBoxLoop();
                session_->sound().stopWeaponLoop();
            }
        } else if (tick.mission.status == pp::MissionStatus::Failed) {
            combatBannerText_ = tick.mission.failureDetail.empty()
                                    ? std::string("MISSION FAILED")
                                    : ("MISSION FAILED: " + tick.mission.failureDetail);
            combatBannerRemainingSec_ = 4.0;
            missionOutcomeTriggered = true;
            playMissionFailedCue = true;
            prevHurtFlashActive_ = false;
            prevInputScopeActive_ = false;
            prevInputBinocActive_ = false;
            prevInputNightVisionActive_ = false;
            if (session_) {
                session_->clearPlayerHurtFlash();
                session_->resetDeployables();
                session_->hud().optics().clearOptics();
                session_->hud().clearPendingEquipmentEvents();
                session_->hud().callBox().unequip(&session_->hud().screens());
                (void)session_->hud().callBox().drainAudioEvents();
                session_->sound().scheduler().clear();
                session_->sound().stopCallBoxLoop();
                session_->sound().stopWeaponLoop();
            }
        } else if (tick.mission.status == pp::MissionStatus::Active) {
            combatBannerText_.clear();
            combatBannerRemainingSec_ = 0.0;
            reticleHitConfirmRemainingSec_ = 0.0;
            globalDinoVocalCooldownUntilSec_ = 0.0;
            dinoVocalCooldownUntilSec_.clear();
            prevHurtFlashActive_ = false;
            prevInputScopeActive_ = false;
            prevInputBinocActive_ = false;
            prevInputNightVisionActive_ = false;
            if (session_) {
                session_->resetPlayerLifeState();
                session_->resetDeployables();
                session_->hud().optics().clearOptics();
                session_->hud().clearPendingEquipmentEvents();
                session_->hud().callBox().unequip(&session_->hud().screens());
                (void)session_->hud().callBox().drainAudioEvents();
                session_->sound().resetHudDispatcher();
                session_->sound().scheduler().clear();
                session_->sound().stopCallBoxLoop();
                session_->sound().stopWeaponLoop();
                if (activeBackend_) {
                    const VoiceHandle keepAmbient = ambientLoopVoice_;
    const VoiceHandle keepLava = lavaLoopVoice_;
                    const VoiceHandle keepWeather = session_->sound().weather().loopVoice();
                    const auto& emitters = session_->sound().emitters();
                    const auto snapshots = activeBackend_->activeVoiceSnapshots();
                    for (const auto& snap : snapshots) {
                        if (snap.handle == kInvalidVoice ||
                            snap.handle == keepAmbient ||
            snap.handle == keepLava ||
                            snap.handle == keepWeather) {
                            continue;
                        }
                        bool keepEmitter = false;
                        for (const auto& em : emitters) {
                            if (em.activeVoice == snap.handle) {
                                keepEmitter = true;
                                break;
                            }
                        }
                        if (!keepEmitter) {
                            activeBackend_->stop(snap.handle);
                        }
                    }
                }
            }
        }
        prevMissionStatus_ = tick.mission.status;
    }

    triggers.weaponFired = tick.sim.weapon.fired;
    // Note: spatial claimvortex SFX is dispatched once via playTeleportPortalWhoosh() in main.cpp
    // on animalClaimedThisTick; avoid double-stacking a second non-positional claimvortex here.
    if (tick.sim.animalClaimedThisTick || tick.sim.inspectingDownedAnimal || tick.sim.extractionReady) {
        // The live overlay uses the original trophy and mission dialogs.
        combatBannerText_.clear();
        combatBannerRemainingSec_ = 0.0;
    }

    // Authentic Primal Prey has NO wound, hit-confirm, or target-down HUD popups
    // and NO reticle hit-confirm flash (crosshair stays red for lethal / green for non-lethal).
    (void)formatActorLabel;
    (void)downedActor;
    (void)hitActor;
    if (!inputs.callboxActive && combatBannerRemainingSec_ > 0.0 && !combatBannerText_.empty()) {
        out.snapshot.callboxActive = true;
        out.snapshot.callboxText = combatBannerText_;
        triggers.suppressCallboxClickCue = true;
    }

    // Sync live input optics toggles (RMB scope / binoculars / night vision) into
    // HudRuntime's OpticsState on edge transitions so applyToSnapshot() preserves
    // the active reticle/overlay mode without clobbering console-driven optics commands.
    // While dead (playerHealth <= 0) or outside Active mission state, clear
    // tracked input edges instead of re-enabling optics that HudRuntime/outcome
    // transitions cancel.
    if (!(tick.sim.playerHealth > 0.0f) || tick.mission.status != pp::MissionStatus::Active) {
        prevInputScopeActive_ = false;
        prevInputBinocActive_ = false;
        prevInputNightVisionActive_ = false;
    } else if (inputs.scopeActive != prevInputScopeActive_ ||
               inputs.binocularsActive != prevInputBinocActive_ ||
               inputs.nightVisionActive != prevInputNightVisionActive_) {
        auto& optics = session_->hud().optics();
        if (inputs.binocularsActive) {
            optics.setBinoc(true, inputs.nightVisionActive);
        } else if (inputs.scopeActive) {
            optics.setScope(true);
        } else if (prevInputScopeActive_ || prevInputBinocActive_) {
            optics.clearOptics();
        }
        prevInputScopeActive_ = inputs.scopeActive;
        prevInputBinocActive_ = inputs.binocularsActive;
        prevInputNightVisionActive_ = inputs.nightVisionActive;
    }

    out.sessionStep = session_->step(
        out.snapshot,
        dtSec,
        inputs.hudInputs,
        triggers,
        tick.walk.cameraPose.eye.y - tick.walk.footPosition.y,
        activeBackend_);

    if (missionOutcomeTriggered && session_) {
        // session_->step() invokes WeaponLoopController::update() and may
        // forward a queued CallBox LoopStart, which would otherwise restart
        // continuous weapon/callbox loops on a mission-outcome transition.
        session_->sound().stopCallBoxLoop();
        session_->sound().stopWeaponLoop();
        session_->sound().scheduler().clear();
    }

    out.fieldSoundEvents = dispatchFieldAudioCues(
        tick.sim.audioCues,
        tick,
        out.listener,
        out.stoppedLoopCount,
        skipHurtCueThisFrame,
        skipDeathCueThisFrame,
        &actors,
        missionOutcomeTriggered);

    // Sync ambient loop toggle and drive ambient wildlife bed + weather loop / thunder.
    SoundRuntime& sr = session_->sound();

    if (playMissionFailedCue && activeBackend_ && sr.soundEnabled()) {
        SpatialSoundParams failParams{};
        failParams.positional = false;
        failParams.loop = false;
        failParams.baseGain = 0.85f;
        failParams.position = out.listener.position;
        failParams = sr.buses().applyBusGain(AudioBus::Ui, failParams);
        const CuePlayResult failRes = playCueAt(
            *activeBackend_, sr.bank(), sr.cues(), kUiCueTransitionOut,
            out.listener, failParams);
        if (failRes.handle != kInvalidVoice) {
            out.fieldSoundEvents.push_back(failRes);
            ++stats_.fieldAudioCuesDispatched;
        }
    }

    // Dispatch spatial dino pain / death audio (+ delayed death-drop thud) when
    // FieldRuntime reports a hit or incapacitation, since FieldSession::step()
    // only emits idle vocal calls and footsteps.
    if (sr.soundEnabled()) {
        if (activeBackend_) { activeBackend_->setListener(out.listener); }
        std::size_t dispatchedActors = 0u;
        for (const pp::FieldActorSyncState& actor : actors) {
            const bool isHitTarget =
                actor.hitThisTick ||
                (tick.sim.shotHitAnimal &&
                 tick.sim.hitAnimalId != pp::kInvalidActorId &&
                 actor.actorId == tick.sim.hitAnimalId);
            // Match PrimalPrey.exe: shot reaction/pain audio ONLY fires when a shot
            // actually hits or incapacitates the dinosaur (never on missed shots or
            // alert/flee/charge transitions; ambient roars come from FieldSession::step).
            if (!actor.incapacitatedThisTick && !isHitTarget) {
                continue;
            }
            // Exact PrimalPrey.exe SDinosaur::PlaySound (0x0044E43C..0x0044E476):
            // already-incapacitated (Asleep/Defeated/laying down) dinos never play shot reaction/pain SFX.
            if (actor.incapacitated && !actor.incapacitatedThisTick) {
                continue;
            }
            const std::string_view speciesOrName =
                !actor.speciesName.empty()
                    ? std::string_view(actor.speciesName)
                    : std::string_view(actor.actorName);
            SpatialSoundParams dinoParams{};
            dinoParams.positional = true;
            dinoParams.loop = false;
            dinoParams.baseGain = 1.0f;
            // Shot-hit pain & death reactions must remain clearly audible at hunting ranges
            // (30-100m+) instead of rolling off to near-silence at defaultMinDistance (4m).
            dinoParams.minDistance = (isHitTarget || actor.incapacitatedThisTick)
                ? std::max(config_.defaultMinDistance, 36.0f)
                : std::max(config_.defaultMinDistance, 16.0f);
            dinoParams.maxDistance = config_.maxAudioDistance;
            dinoParams.position = Vec3{actor.position.x, actor.position.y, actor.position.z};
            const std::size_t variant = static_cast<std::size_t>(actor.actorId);
            if (actor.incapacitatedThisTick && actor.defeated) {
                const CuePlayResult res =
                    sr.playDinoCueAt(speciesOrName, DinoCueKind::Death, dinoParams, variant);
                if (!missionOutcomeTriggered) {
                    sr.scheduleDinoDeathDrop(speciesOrName, dinoParams, variant);
                }
                if (res.ok()) {
                    out.fieldSoundEvents.push_back(res);
                    ++stats_.fieldAudioCuesDispatched;
                }
            } else if (actor.incapacitatedThisTick || isHitTarget) {
                const CuePlayResult res =
                    sr.playDinoCueAt(speciesOrName, DinoCueKind::Pain, dinoParams, variant);
                if (res.ok()) {
                    out.fieldSoundEvents.push_back(res);
                    ++stats_.fieldAudioCuesDispatched;
                }
            }
            ++dispatchedActors;
        }
        if (dispatchedActors == 0u && tick.sim.shotHitAnimal &&
            tick.sim.hitAnimalId == pp::kInvalidActorId) {
            SpatialSoundParams dinoParams{};
            dinoParams.positional = true;
            dinoParams.loop = false;
            dinoParams.baseGain = 1.0f;
            dinoParams.minDistance = config_.defaultMinDistance;
            dinoParams.maxDistance = config_.maxAudioDistance;
            dinoParams.position = out.listener.position;
            const CuePlayResult res =
                sr.playDinoCueAt({}, DinoCueKind::Pain, dinoParams, 0u);
            if (res.ok()) {
                out.fieldSoundEvents.push_back(res);
                ++stats_.fieldAudioCuesDispatched;
            }
        }
    }
    if (sr.ambientSoundsEnabled() != config_.enableAmbientLoop) {
        sr.setAmbientSoundsEnabled(config_.enableAmbientLoop);
    }
    if (activeBackend_) {
        const float rawBus = sr.buses().effectiveGain(AudioBus::Ambient);
        const float safeBus = (std::isfinite(rawBus) && rawBus > 0.0f) ? rawBus : 0.0f;
        const float areaScale = sr.areaLimitations().valid
            ? (std::isfinite(sr.areaLimitations().soundPct)
                   ? std::clamp(sr.areaLimitations().soundPct / 100.0f, 0.0f, 1.0f)
                   : 0.0f)
            : 1.0f;
        const float ambientGain = 0.15f * std::clamp(areaScale * safeBus, 0.0f, 1.0f);
        const bool wantAmbientBed = config_.enableAmbientLoop &&
                                    sr.soundEnabled() &&
                                    sr.emitters().empty() &&
                                    ambientGain > 0.0f;
        if (!wantAmbientBed) {
            if (ambientLoopVoice_ != kInvalidVoice) {
                activeBackend_->stop(ambientLoopVoice_);
                ambientLoopVoice_ = kInvalidVoice;
                ambientLoopGain_ = -1.0f;
            }
        } else if (missionOutcomeTriggered) {
            // Do not start a new ambient wildlife bed on a mission-outcome transition frame.
        } else if (ambientLoopVoice_ == kInvalidVoice ||
                   !activeBackend_->isPlaying(ambientLoopVoice_)) {
            SpatialSoundParams ambParams{};
            ambParams.positional = false;
            ambParams.loop = true;
            ambParams.baseGain = ambientGain;
            ambParams.position = out.listener.position;
            CuePlayResult ambRes = playCueAt(
                *activeBackend_, sr.bank(), sr.cues(), kAmbientCueWildlifeLoop,
                out.listener, ambParams);
            if (ambRes.handle != kInvalidVoice) {
                ambientLoopVoice_ = ambRes.handle;
                ambientLoopGain_ = ambientGain;
            } else {
                ambientLoopVoice_ = kInvalidVoice;
                ambientLoopGain_ = -1.0f;
            }
        } else if (std::fabs(ambientGain - ambientLoopGain_) > 0.001f) {
            activeBackend_->setVoiceGain(ambientLoopVoice_, ambientGain);
            ambientLoopGain_ = ambientGain;
        }
        // Proximity ambient lava.wav loop (Home/sound/lava.wav; PrimalPrey.exe SSoundEmitterInfo::Init 0x00593690:
        // minDistance=5.0f, maxDistance=200.0f, rolloff=1.0f; note IsLava 0x004A53E2 passes 200.0f damage to 0x004A5159).
        {
            float lavaAtten = 0.0f;
            if (nearestLavaDistMeters_ <= kSoundEmitterMinDistance) {
                lavaAtten = 1.0f;
            } else if (nearestLavaDistMeters_ < kSoundEmitterMaxDistance) {
                const float overMin = nearestLavaDistMeters_ - kSoundEmitterMinDistance;
                const float inv = kSoundEmitterMinDistance / (kSoundEmitterMinDistance + kSoundEmitterRolloffFactor * overMin);
                const float window = 1.0f - (overMin / (kSoundEmitterMaxDistance - kSoundEmitterMinDistance));
                lavaAtten = std::clamp(inv * window, 0.0f, 1.0f);
            }
            const float lavaGain = 0.45f * lavaAtten * std::clamp(areaScale * safeBus, 0.0f, 1.0f);
            const bool wantLava = wantAmbientBed && lavaGain > 0.005f;
            if (!wantLava) {
                if (lavaLoopVoice_ != kInvalidVoice) {
                    activeBackend_->stop(lavaLoopVoice_);
                    lavaLoopVoice_ = kInvalidVoice;
                    lavaLoopGain_ = -1.0f;
                }
            } else if (lavaLoopVoice_ == kInvalidVoice || !activeBackend_->isPlaying(lavaLoopVoice_)) {
                SpatialSoundParams lp{};
            lp.positional = false;
            lp.loop = true;
            lp.baseGain = lavaGain;
            lp.position = out.listener.position;
            CuePlayResult lr = playCueAt(
                *activeBackend_, sr.bank(), sr.cues(), kAmbientCueLava,
                out.listener, lp);
                if (lr.handle != kInvalidVoice) {
                    lavaLoopVoice_ = lr.handle;
                    lavaLoopGain_ = lavaGain;
                }
            } else if (std::fabs(lavaGain - lavaLoopGain_) > 0.005f) {
                activeBackend_->setVoiceGain(lavaLoopVoice_, lavaGain);
                lavaLoopGain_ = lavaGain;
            }
        }
        out.ambientLoopActive =
            (ambientLoopVoice_ != kInvalidVoice && activeBackend_->isPlaying(ambientLoopVoice_));
        stats_.ambientLoopActive = out.ambientLoopActive;

        // Exact PrimalPrey.exe STimePortal (0x004CD639..0x004CD6FE): 3D looping "vortex2" at portal pos.
        const bool hasPortalPos =
            std::isfinite(tick.sim.spawnPortalPosition.x) &&
            std::isfinite(tick.sim.spawnPortalPosition.y) &&
            std::isfinite(tick.sim.spawnPortalPosition.z) &&
            (tick.sim.spawnPortalPosition.x != 0.0f ||
             tick.sim.spawnPortalPosition.y != 0.0f ||
             tick.sim.spawnPortalPosition.z != 0.0f);
        if (tick.sim.extractedAtSpawnPortal && sr.soundEnabled() && hasPortalPos) {
            // Play authentic portal entry/extraction whoosh when walking into the Time Portal.
            (void)playTeleportPortalWhoosh(
                true,
                Vec3{tick.sim.spawnPortalPosition.x, tick.sim.spawnPortalPosition.y, tick.sim.spawnPortalPosition.z},
                out.listener);
        }
        const bool wantPortalLoop = sr.soundEnabled() &&
                                    (tick.mission.status == pp::MissionStatus::Active || tick.sim.extractionReady) &&
                                    !missionOutcomeTriggered &&
                                    hasPortalPos;
        if (!wantPortalLoop) {
            if (portalLoopVoice_ != kInvalidVoice) {
                activeBackend_->stop(portalLoopVoice_);
                portalLoopVoice_ = kInvalidVoice;
            }
        } else if (portalLoopVoice_ == kInvalidVoice || !activeBackend_->isPlaying(portalLoopVoice_)) {
            const Vec3 portalPos{
                tick.sim.spawnPortalPosition.x,
                tick.sim.spawnPortalPosition.y,
                tick.sim.spawnPortalPosition.z};
            if (!spawnPortalArrivalPlayed_) {
                spawnPortalArrivalPlayed_ = true;
                SpatialSoundParams arrivalParams{};
                arrivalParams.positional = true;
                arrivalParams.loop = false;
                arrivalParams.baseGain = kSpawnPortalArrivalBurstGain;
                arrivalParams.minDistance = kSpawnPortalHumMinDist;
                arrivalParams.maxDistance = kSpawnPortalHumMaxDist;
                arrivalParams.position = portalPos;
                arrivalParams = sr.buses().applyBusGain(AudioBus::Sfx, arrivalParams);
                if (const AudioClip* arrivalClip = sr.bank().findClip("vortex1")) {
                    activeBackend_->setListener(out.listener);
                    (void)activeBackend_->play(*arrivalClip, arrivalParams);
                }
            }
            SpatialSoundParams portalParams{};
            portalParams.positional = true;
            portalParams.loop = true;
            portalParams.baseGain = kSpawnPortalHumBaseGain;
            portalParams.minDistance = kSpawnPortalHumMinDist;
            portalParams.maxDistance = kSpawnPortalHumMaxDist;
            portalParams.position = portalPos;
            portalParams = sr.buses().applyBusGain(AudioBus::Sfx, portalParams);
            if (const AudioClip* clip = sr.bank().findClip("vortex2")) {
                activeBackend_->setListener(out.listener);
                portalLoopVoice_ = activeBackend_->play(*clip, portalParams);
            } else {
                CuePlayResult pRes = playCueAt(
                    *activeBackend_, sr.bank(), sr.cues(), kWorldCueVortex, out.listener, portalParams);
                portalLoopVoice_ = pRes.handle;
            }
        } else {
            activeBackend_->setVoicePosition(portalLoopVoice_, Vec3{
                tick.sim.spawnPortalPosition.x,
                tick.sim.spawnPortalPosition.y,
                tick.sim.spawnPortalPosition.z});
        }

        WeatherAudioController& weather = sr.weather();
        if (!config_.enableWeatherAudio || !config_.enableAmbientLoop || !sr.soundEnabled()) {
            if (weather.loopVoice() != kInvalidVoice) {
                sr.stopWeather();
            }
        } else {
            const float intensity = std::isfinite(inputs.weatherIntensity)
                                        ? std::max(0.0f, inputs.weatherIntensity)
                                        : 0.0f;
            const WeatherElementAudio* weatherElem =
                !inputs.weatherElement.empty()
                    ? weather.config().findElement(inputs.weatherElement)
                    : nullptr;
            // LiveAudioHudFrameInputs::weatherIntensity accepts either normalized [0, 1]
            // or a raw element count (> 1). Scale normalized values against maxElements so
            // e.g. weatherIntensity = 0.6f produces 60% intensity instead of 0.6 drops.
            const float elementCount =
                (weatherElem != nullptr && weatherElem->maxElements > 1 &&
                 intensity > 0.0f && intensity <= 1.0f)
                    ? intensity * static_cast<float>(weatherElem->maxElements)
                    : intensity;
            if (!inputs.weatherElement.empty() && !missionOutcomeTriggered) {
                if (weather.activeElementName() != inputs.weatherElement ||
                    weather.loopVoice() == kInvalidVoice) {
                    sr.setWeather(inputs.weatherElement, elementCount);
                } else {
                    sr.updateWeatherIntensity(elementCount, activeBackend_);
                }
            } else if (inputs.weatherElement.empty() && weather.loopVoice() != kInvalidVoice) {
                sr.stopWeather();
            }

            if (inputs.thunderTrigger && !missionOutcomeTriggered) {
                const float precip =
                    (intensity > 1.0f && weatherElem != nullptr && weatherElem->maxElements > 0)
                        ? std::clamp(intensity / static_cast<float>(weatherElem->maxElements), 0.0f, 1.0f)
                        : std::clamp(intensity, 0.0f, 1.0f);
                const CuePlayResult thunder = sr.triggerThunder(precip);
                if (thunder.handle != kInvalidVoice) {
                    out.thunderPlayed = true;
                    ++stats_.thunderEventsDispatched;
                }
            }
        }
        out.weatherLoopActive = (weather.loopVoice() != kInvalidVoice);
        stats_.weatherLoopActive = out.weatherLoopActive;
    }

    out.nightVisionActive = out.sessionStep.playerAlive &&
                            tick.mission.status == pp::MissionStatus::Active &&
                            (inputs.nightVisionActive || tick.sim.nightVisionActive);
    out.hurtFlashActive = out.sessionStep.playerAlive &&
                          (tick.mission.status == pp::MissionStatus::Active) &&
                          (out.sessionStep.hasHurtFlashOverlay || tick.sim.hurtFlash.active);
    if (out.nightVisionActive) {
        ++stats_.nightVisionFrames;
    }
    if (out.hurtFlashActive) {
        ++stats_.hurtFlashFrames;
    }

    if (config_.emitOverlayDrawList) {
        const float hurtAlpha = (out.sessionStep.playerAlive &&
                                 tick.mission.status == pp::MissionStatus::Active)
                                    ? (out.sessionStep.hasHurtFlashOverlay
                                           ? out.sessionStep.hurtFlashAlpha
                                           : (tick.sim.hurtFlash.active ? tick.sim.hurtFlash.alpha : 0.0f))
                                    : 0.0f;
        out.overlay = pp::hud::buildHudOverlayDrawList(
            out.sessionStep.hudFrame,
            config_.viewportWidth,
            config_.viewportHeight,
            out.nightVisionActive,
            hurtAlpha,
            out.sessionStep.hasHurtFlashOverlay ? &out.sessionStep.hurtFlashOverlay : nullptr,
            config_.overlayOptions);
        stats_.overlayQuadsEmitted += out.overlay.quads.size();
    }

    ++stats_.framesProcessed;
    return out;
}

void LiveAudioHudIntegration::setViewportSize(float width, float height) noexcept {
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0f || height <= 0.0f) {
        return;
    }
    config_.viewportWidth = width;
    config_.viewportHeight = height;
    if (session_) {
        session_->hud().config().viewportWidth = width;
        session_->hud().config().viewportHeight = height;
    }
}

void LiveAudioHudIntegration::reset() {
    if (ambientLoopVoice_ != kInvalidVoice && activeBackend_) {
        activeBackend_->stop(ambientLoopVoice_);
    }
    ambientLoopVoice_ = kInvalidVoice;
    ambientLoopGain_ = -1.0f;
    if (portalLoopVoice_ != kInvalidVoice && activeBackend_) {
        activeBackend_->stop(portalLoopVoice_);
    }
    portalLoopVoice_ = kInvalidVoice;
    spawnPortalArrivalPlayed_ = false;
    if (activeBackend_) {
        if (menuMusicVoice_ != kInvalidVoice) {
            activeBackend_->stop(menuMusicVoice_);
        }
        if (loadingSfxVoice_ != kInvalidVoice) {
            activeBackend_->stop(loadingSfxVoice_);
        }
    }
    menuMusicVoice_ = kInvalidVoice;
    menuMusicIntroStarted_ = false;
    menuMusicLoopStarted_ = false;
    menuMusicGain_ = -1.0f;
    loadingSfxVoice_ = kInvalidVoice;
    inMenuAudioPhase_ = false;
    inLoadingAudioPhase_ = false;
    if (session_) {
        session_->reset();
    }
    const bool keepFallback = stats_.usingSoftwareFallback;
    stats_ = LiveAudioHudStats{};
    stats_.wasapiInitialized = isWasapiActive();
    stats_.usingSoftwareFallback = keepFallback;
    prevHurtFlashActive_ = false;
    prevInputScopeActive_ = false;
    prevInputBinocActive_ = false;
    prevInputNightVisionActive_ = false;
    combatBannerText_.clear();
    combatBannerRemainingSec_ = 0.0;
    reticleHitConfirmRemainingSec_ = 0.0;
    prevMissionStatus_ = pp::MissionStatus::Active;
}

bool LiveAudioHudIntegration::isMenuMusicPlaying() const noexcept {
    return activeBackend_ != nullptr &&
           menuMusicVoice_ != kInvalidVoice &&
           activeBackend_->isPlaying(menuMusicVoice_);
}

bool LiveAudioHudIntegration::isLoadingSfxPlaying() const noexcept {
    return activeBackend_ != nullptr &&
           loadingSfxVoice_ != kInvalidVoice &&
           activeBackend_->isPlaying(loadingSfxVoice_);
}

bool LiveAudioHudIntegration::playMenuHoverSfx(float volume01) {
    if (!activeBackend_ || !session_) {
        return false;
    }
    SoundRuntime& sr = session_->sound();
    if (!sr.soundEnabled()) {
        return false;
    }
    const float vol = std::isfinite(volume01) ? std::clamp(volume01, 0.0f, 1.0f) : 1.0f;
    SpatialSoundParams p{};
    p.positional = false;
    p.loop = false;
    p.baseGain = 0.70f * vol;
    p.position = Vec3{0.0f, 0.0f, 0.0f};
    p = sr.buses().applyBusGain(AudioBus::Ui, p);
    ListenerState listener{};
    const CuePlayResult res = playCueAt(
        *activeBackend_, sr.bank(), sr.cues(), kUiCueMouseOver, listener, p);
    if (res.handle == kInvalidVoice) {
        return false;
    }
    ++menuHoverSfxCount_;
    return true;
}

bool LiveAudioHudIntegration::playMenuClickSfx(float volume01) {
    if (!activeBackend_ || !session_) {
        return false;
    }
    SoundRuntime& sr = session_->sound();
    if (!sr.soundEnabled()) {
        return false;
    }
    const float vol = std::isfinite(volume01) ? std::clamp(volume01, 0.0f, 1.0f) : 1.0f;
    SpatialSoundParams p{};
    p.positional = false;
    p.loop = false;
    p.baseGain = 0.80f * vol;
    p.position = Vec3{0.0f, 0.0f, 0.0f};
    p = sr.buses().applyBusGain(AudioBus::Ui, p);
    ListenerState listener{};
    if (const AudioClip* clip = sr.bank().findClip("ms-mouseclick")) {
        return activeBackend_->play(*clip, p) != kInvalidVoice;
    }
    const CuePlayResult res = playCueAt(
        *activeBackend_, sr.bank(), sr.cues(), kUiCueMouseOver, listener, p);
    return res.handle != kInvalidVoice;
}

bool LiveAudioHudIntegration::playTeleportPortalWhoosh(
    bool isClose, Vec3 position, const ListenerState& listener) {
    if (!activeBackend_ || !session_ || !session_->sound().soundEnabled()) {
        return false;
    }
    auto& sr = session_->sound();
    SpatialSoundParams p{};
    p.positional = true;
    p.loop = false;
    p.baseGain = isClose ? 0.50f : 0.65f;
    p.playbackRate = isClose ? 1.35f : 1.0f;
    p.minDistance = 4.0f;
    p.maxDistance = 40.0f;
    p.position = position;
    p = sr.buses().applyBusGain(AudioBus::Sfx, p);
    activeBackend_->setListener(listener);
    const char* preferred = isClose ? "vortex1" : "claimvortex";
    if (const AudioClip* clip = sr.bank().findClip(preferred)) {
        return activeBackend_->play(*clip, p) != kInvalidVoice;
    }
    if (const AudioClip* fallback = sr.bank().findClip("vortex1")) {
        return activeBackend_->play(*fallback, p) != kInvalidVoice;
    }
    const CuePlayResult res = playCueAt(
        *activeBackend_, sr.bank(), sr.cues(),
        isClose ? kWorldCueVortex : kWorldCueVortexClaim, listener, p);
    return res.handle != kInvalidVoice;
}

bool LiveAudioHudIntegration::playTsuToggleSfx(bool open, float volume01) {
    if (!activeBackend_ || !session_) {
        return false;
    }
    SoundRuntime& sr = session_->sound();
    if (!sr.soundEnabled()) {
        return false;
    }
    const float vol = std::isfinite(volume01) ? std::clamp(volume01, 0.0f, 1.0f) : 1.0f;
    SpatialSoundParams p{};
    p.positional = false;
    p.loop = false;
    p.baseGain = 0.85f * vol;
    p.position = Vec3{0.0f, 0.0f, 0.0f};
    p = sr.buses().applyBusGain(AudioBus::Ui, p);
    ListenerState listener{};
    const std::string_view cueId = open ? kUiCueTsuOn : kUiCueTsuOff;
    const CuePlayResult res = playCueAt(*activeBackend_, sr.bank(), sr.cues(), cueId, listener, p);
    return res.handle != kInvalidVoice;
}

void LiveAudioHudIntegration::syncPhaseAudio(bool inMenu,
                                             bool inLoading,
                                             bool musicEnabled,
                                             float musicVolume01) {
    if (!activeBackend_ || !session_) {
        return;
    }
    SoundRuntime& sr = session_->sound();
    const float clampedVol =
        std::isfinite(musicVolume01) ? std::clamp(musicVolume01, 0.0f, 1.0f) : 1.0f;

    auto stopMenuMusic = [&]() {
        if (menuMusicVoice_ != kInvalidVoice) {
            activeBackend_->stop(menuMusicVoice_);
            menuMusicVoice_ = kInvalidVoice;
        }
        menuMusicIntroStarted_ = false;
        menuMusicLoopStarted_ = false;
        menuMusicGain_ = -1.0f;
    };

    auto stopLoadingSfx = [&]() {
        if (loadingSfxVoice_ != kInvalidVoice) {
            activeBackend_->stop(loadingSfxVoice_);
            loadingSfxVoice_ = kInvalidVoice;
        }
    };

    auto stopHuntLoops = [&]() {
        if (ambientLoopVoice_ != kInvalidVoice) {
            activeBackend_->stop(ambientLoopVoice_);
            ambientLoopVoice_ = kInvalidVoice;
            ambientLoopGain_ = -1.0f;
        }
        if (portalLoopVoice_ != kInvalidVoice) {
            activeBackend_->stop(portalLoopVoice_);
            portalLoopVoice_ = kInvalidVoice;
        }
        sr.stopWeather();
        sr.stopCallBoxLoop();
        sr.stopWeaponLoop();
        sr.scheduler().clear();
    };

    if (inMenu) {
        // Never allow loading/electrical SFX or hunt ambient loops on Main Menu.
        stopLoadingSfx();
        stopHuntLoops();
        inLoadingAudioPhase_ = false;
        inMenuAudioPhase_ = true;

        const bool allowMusic = musicEnabled && sr.soundEnabled() && sr.buses().isMusicEnabled();
        const float busGain = sr.buses().effectiveGain(AudioBus::Music);
        const float targetGain =
            allowMusic ? std::clamp(0.55f * clampedVol * (std::isfinite(busGain) ? busGain : 1.0f), 0.0f, 1.0f)
                       : 0.0f;
        if (!allowMusic || targetGain <= 0.0005f) {
            stopMenuMusic();
            return;
        }

        const bool playing = (menuMusicVoice_ != kInvalidVoice &&
                              activeBackend_->isPlaying(menuMusicVoice_));
        if (!playing) {
            menuMusicVoice_ = kInvalidVoice;
            menuMusicGain_ = -1.0f;
            SpatialSoundParams p{};
            p.positional = false;
            p.baseGain = targetGain;
            p.position = Vec3{0.0f, 0.0f, 0.0f};
            ListenerState listener{};
            if (!menuMusicIntroStarted_ && sr.bank().findClip("dynointro") != nullptr) {
                p.loop = false;
                const CuePlayResult res = playCueAt(
                    *activeBackend_, sr.bank(), sr.cues(), kUiCueIntro, listener, p);
                if (res.handle != kInvalidVoice) {
                    menuMusicVoice_ = res.handle;
                    menuMusicIntroStarted_ = true;
                    menuMusicLoopStarted_ = false;
                    menuMusicGain_ = targetGain;
                    ++menuMusicStartCount_;
                    return;
                }
            }
            if (sr.bank().findClip("dyno") != nullptr) {
                p.loop = true;
                const CuePlayResult res = playCueAt(
                    *activeBackend_, sr.bank(), sr.cues(), kUiCueDyno, listener, p);
                if (res.handle != kInvalidVoice) {
                    menuMusicVoice_ = res.handle;
                    menuMusicIntroStarted_ = true;
                    menuMusicLoopStarted_ = true;
                    menuMusicGain_ = targetGain;
                    ++menuMusicStartCount_;
                }
            }
        } else {
            activeBackend_->setVoicePaused(menuMusicVoice_, false);
            if (std::fabs(targetGain - menuMusicGain_) > 0.005f) {
                activeBackend_->setVoiceGain(menuMusicVoice_, targetGain);
                menuMusicGain_ = targetGain;
            }
        }
        return;
    }

    if (inLoading) {
        // Stop menu music and play loading/portal transition sound ONLY during Loading.
        stopMenuMusic();
        stopHuntLoops();
        const bool enteringLoading = !inLoadingAudioPhase_;
        inMenuAudioPhase_ = false;
        inLoadingAudioPhase_ = true;

        if (enteringLoading && sr.soundEnabled()) {
            SpatialSoundParams p{};
            p.positional = false;
            p.loop = false;
            p.baseGain = 0.65f * clampedVol;
            p.position = Vec3{0.0f, 0.0f, 0.0f};
            p = sr.buses().applyBusGain(AudioBus::Ui, p);
            ListenerState listener{};
            CuePlayResult res = playCueAt(
                *activeBackend_, sr.bank(), sr.cues(), kUiCueTransitionIn, listener, p);
            if (res.handle == kInvalidVoice) {
                res = playCueAt(
                    *activeBackend_, sr.bank(), sr.cues(), kWorldCueVortex, listener, p);
            }
            loadingSfxVoice_ = res.handle;
        } else if (loadingSfxVoice_ != kInvalidVoice &&
                   !activeBackend_->isPlaying(loadingSfxVoice_)) {
            loadingSfxVoice_ = kInvalidVoice;
        }
        return;
    }

    // Active hunt / summary: ensure menu music and loading SFX are stopped.
    if (inMenuAudioPhase_ || menuMusicVoice_ != kInvalidVoice) {
        stopMenuMusic();
    }
    if (inLoadingAudioPhase_ || loadingSfxVoice_ != kInvalidVoice) {
        stopLoadingSfx();
    }
    inMenuAudioPhase_ = false;
    inLoadingAudioPhase_ = false;
}

} // namespace pp::audio
