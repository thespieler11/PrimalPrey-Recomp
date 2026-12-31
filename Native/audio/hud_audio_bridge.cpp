#include "audio/hud_audio_bridge.hpp"

#include <cmath>
#include <limits>

namespace pp::audio {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

SpatialSoundParams makeNonPositionalParams(const Vec3& pos, float gain = 1.0f) noexcept {
    SpatialSoundParams p{};
    p.position = pos;
    p.positional = false;
    p.loop = false;
    p.baseGain = gain;
    return p;
}

bool containsCaseInsensitive(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    const std::size_t limit = haystack.size() - needle.size();
    for (std::size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            const unsigned char b = static_cast<unsigned char>(needle[j]);
            const unsigned char la = (a >= 'A' && a <= 'Z') ? static_cast<unsigned char>(a - 'A' + 'a') : a;
            const unsigned char lb = (b >= 'A' && b <= 'Z') ? static_cast<unsigned char>(b - 'A' + 'a') : b;
            if (la != lb) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

} // namespace

const char* footstepSurfaceCueId(FootstepSurface surface) noexcept {
    switch (surface) {
    case FootstepSurface::Dirt:  return "player:foot:dirt";
    case FootstepSurface::Water: return "player:foot:water";
    case FootstepSurface::Mud:   return "player:foot:mud";
    case FootstepSurface::Stone: return "player:foot:stone";
    }
    return "player:foot:dirt";
}

std::size_t bindPlayerSoundCues(AudioCueTable& cues, const AudioBank& bank) {
    struct Binding {
        std::string_view cueId;
        std::string_view wavStem;
    };
    // Exact PlayerSounds table from PrimalPrey.exe strings_gameplay.txt
    // (VAs 0x005FAC64..0x005FAE10).
    static constexpr Binding kBindings[] = {
        {kPlayerCueFootDirt,   "footstep01"},       // 0x005FAC64
        {kPlayerCueFootDirt,   "footstep02"},       // 0x005FAC80
        {kPlayerCueFootWater,  "footstep-water01"}, // 0x005FAC9C
        {kPlayerCueFootWater,  "footstep-water02"}, // 0x005FACC0
        {kPlayerCueFootMud,    "footstep-mud01"},   // 0x005FACE4
        {kPlayerCueFootMud,    "footstep-mud02"},   // 0x005FAD04
        {kPlayerCueFootStone,  "footstep-stone01"}, // 0x005FAD24
        {kPlayerCueFootStone,  "footstep-stone02"}, // 0x005FAD48
        {kPlayerCuePain,       "player-pain01"},    // 0x005FAD90
        {kPlayerCuePain,       "player-pain02"},    // 0x005FADB0
        {kPlayerCuePain,       "player-pain03"},    // 0x005FADD0
        {kPlayerCueBoneCrunch, "bone crunch"},      // 0x005FAE10
    };
    std::size_t bound = 0;
    for (const auto& b : kBindings) {
        if (bank.findClip(b.wavStem) != nullptr) {
            cues.bind(b.cueId, b.wavStem);
            ++bound;
        }
    }
    return bound;
}

std::size_t bindWeaponSoundCues(AudioCueTable& cues, const AudioBank& bank) {
    struct Binding {
        std::string_view cueId;
        std::string_view wavStem;
    };
    // Grounded in PrimalPrey.exe strings_gameplay.txt (VAs noted inline) and
    // companion ws-*.wav stems in the 118-file corpus.
    static constexpr Binding kBindings[] = {
        {kWeaponCueElectronRodFire, "ws-electron-rod"},         // 0x005F3B8C
        {kWeaponCueElectronRodLoop, "ws-electron-rod-humloop"}, // corpus companion
        {kWeaponCueMineBeep,        "ws-mine-beep"},            // 0x005F21A8
        {kWeaponCueMineExplosion,   "ws-mine-explosion"},       // corpus companion
        {kWeaponCueRailgunFire,     "ws-railgun-fire"},         // corpus companion
        {kWeaponCueRailgunLoop,     "ws-railgun-loop"},         // 0x005F3E08
        {kWeaponCueRailgunPowerup,  "ws-railgun-powerup"},      // 0x005F3DEC
        {kWeaponCueRifleFire,       "ws-rifle-fire01"},         // corpus companion
        {kWeaponCueRifleLoad,       "ws-rifle-load"},           // 0x005F40D4
        {kWeaponCueRifleCock,       "ws-rifle-cock"},           // corpus companion
        {kWeaponCueShotgunFire,     "ws-shotgun-fire"},         // corpus companion
        {kWeaponCueShotgunLoad,     "ws-shotgun-load"},         // 0x005F41E4
        {kWeaponCueShotgunCock,     "ws-shotgun-cock"},         // corpus companion
        {kWeaponCueShrinkrayFire,   "ws-shrinkray-fire"},       // corpus companion
        {kWeaponCueShrinkrayLoop,   "ws-shrinkray-hum-loop"},   // 0x005F4354
        {kWeaponCueSonicFire,       "ws-sonic-fire"},           // 0x005F4408
        {kWeaponCueStasisMine,      "ws-stasis-mine"},          // corpus companion
        {kWeaponCueStasisPowerup,   "ws-stasis-powerup"},       // 0x005F44D0
        {kWeaponCueTrankFire,       "ws-trank-fire"},           // Tranq Pistol only
        {kWeaponCueTrankRifleFire,  "ws-trank_rifle-fire"},     // Tranq Rifle only
        {kWeaponCueTrankLoad,       "ws-trank-load"},           // 0x005F4590 / 0x005F464C
        {kWeaponCueFoamgunLoad,     "ws-foamgun-load"},         // 0x005F3CCC (not in 118-file corpus)
    };
    std::size_t bound = 0;
    for (const auto& b : kBindings) {
        if (bank.findClip(b.wavStem) != nullptr) {
            cues.bind(b.cueId, b.wavStem);
            ++bound;
        }
    }
    return bound;
}

std::size_t bindWorldAndUiSoundCues(AudioCueTable& cues, const AudioBank& bank) {
    struct Binding {
        std::string_view cueId;
        std::string_view wavStem;
    };
    static constexpr Binding kBindings[] = {
        {kPlayerCueDeath,          "player-death"},
        {kPlayerCueQuicksand,      "player-in-quicksand"},
        {kAmbientCueWaterLoop,     "as-water-loop"},
        {kAmbientCueSwamp,         "swamp"},
        {kAmbientCueLava,          "lava"},
        {kAmbientCueWildlifeLoop,  "wildlifeloop"},
        {kAmbientCueDragonfly,     "an-dragonfly"},
        {kAmbientCueAmphibian,     "anphibian"},
        {kAmbientCueAmphibian,     "anphibian02"},
        {kAmbientCueAmphibian,     "anphibian03"},
        {kAmbientCueInsect,        "as-insect-01"},
        {kAmbientCueInsect,        "as-insect-02"},
        {kAmbientCueSmallDino,     "as-smalldino01"},
        {kAmbientCueSmallDino,     "as-smalldino02"},
        {kAmbientCueSmallDino,     "as-smalldino03"},
        {kAmbientCueBird,          "bird-call01"},
        {kAmbientCueBird,          "bird-call02"},
        {kAmbientCueBird,          "bird-call03"},
        {kAmbientCueFrogs,         "frogs01"},
        {kAmbientCueFrogs,         "frogs02"},
        {kAmbientCueFrogs,         "frogs03"},
        {kAmbientCueJungleAnimal,  "jungle-animal01"},
        {kAmbientCueJungleAnimal,  "jungle-animal02"},
        {kWorldCueVortex,          "vortex1"},
        {kWorldCueVortex,          "vortex2"},
        {kWorldCueVortexClaim,     "claimvortex"},
        {kUiCueClick,              "ms-mouseclick"},
        {kUiCueMouseOver,          "ms-mouseover"},
        {kUiCueTsuOn,              "tsu-on"},
        {kUiCueTsuOff,             "tsu-off"},
        {kUiCueTransitionIn,       "transition-in"},
        {kUiCueTransitionOut,      "transition-out"},
        {kUiCueIntro,              "dynointro"},
        {kUiCueDyno,               "dyno"},
    };
    std::size_t bound = 0;
    for (const auto& b : kBindings) {
        if (bank.findClip(b.wavStem) != nullptr) {
            cues.bind(b.cueId, b.wavStem);
            ++bound;
        }
    }
    return bound;
}

std::size_t bindCorpusResidualSoundCues(AudioCueTable& cues, const AudioBank& bank) {
    struct Binding {
        std::string_view cueId;
        std::string_view wavStem;
    };
    static constexpr Binding kBindings[] = {
        {kCallBoxCueSwitch,      "callbox-changecall-switch"}, // 0x005F178C
        {kCallBoxCueLoop,        "callbox-loop"},              // 0x005F17B4
        {kWeatherCueRain,        "rain"},                      // weather.sss WeatherElementRain
        {kWeatherCueThunder,     "thunder01"},                 // weather.sss Thunder00
        {kWeatherCueThunder,     "thunder02"},                 // weather.sss Thunder01
        {kDinoCueDeathDrop,      "dyno-death-drop"},           // corpus dino death drop
        {kDinoCueQuetzalLegacy,  "as-quetzalcoatlus-roar3old"},// legacy corpus variant
    };
    std::size_t bound = 0;
    for (const auto& b : kBindings) {
        if (bank.findClip(b.wavStem) != nullptr) {
            cues.bind(b.cueId, b.wavStem);
            ++bound;
        }
    }
    return bound;
}

ListenerState computeListenerFromHud(const pp::hud::HudSnapshot& snapshot,
                                     float eyeHeight) noexcept {
    const float safeYaw = std::isfinite(snapshot.viewerYawDeg) ? snapshot.viewerYawDeg : 0.0f;
    const float safeX = std::isfinite(snapshot.viewerX) ? snapshot.viewerX : 0.0f;
    const float safeY = std::isfinite(eyeHeight) ? eyeHeight : 0.0f;
    const float safeZ = std::isfinite(snapshot.viewerZ) ? snapshot.viewerZ : 0.0f;
    const float yawRad = pp::hud::normalizeAngleDeg(safeYaw) * kDegToRad;
    const float sinY = std::sin(yawRad);
    const float cosY = std::cos(yawRad);

    ListenerState listener{};
    listener.position = Vec3{safeX, safeY, safeZ};
    // +Z = North (0 deg), +X = East (90 deg), clockwise.
    listener.forward = Vec3{sinY, 0.0f, cosY};
    listener.right = Vec3{cosY, 0.0f, -sinY};
    listener.up = Vec3{0.0f, 1.0f, 0.0f};
    return listener;
}

void HudAudioDispatcher::reset() noexcept {
    hasPrevious_ = false;
    previous_ = pp::hud::HudSnapshot{};
}

std::vector<HudAudioEvent> HudAudioDispatcher::diff(const pp::hud::HudSnapshot& current,
                                                    const HudAudioTriggers& triggers) {
    std::vector<HudAudioEvent> events;
    const Vec3 pos{
        std::isfinite(current.viewerX) ? current.viewerX : 0.0f,
        0.0f,
        std::isfinite(current.viewerZ) ? current.viewerZ : 0.0f,
    };
    const bool isDead = !(current.vitals.health > 0.0f);

    if (hasPrevious_) {
        const bool wasAlive = (previous_.vitals.health > 0.0f);
        if (!isDead && wasAlive) {
            const bool sameSlot = (current.weapon.slotIndex == previous_.weapon.slotIndex) &&
                                  (current.weapon.name == previous_.weapon.name);
            const bool ammoDropped = sameSlot && !previous_.weapon.reloading &&
                                     current.weapon.ammoInMag < previous_.weapon.ammoInMag;
            if (triggers.weaponFired || ammoDropped) {
                const std::string_view fireCue = weaponFireCueForName(current.weapon.name);
                const AudioCueCategory fireCat = (fireCue == kWeaponCueMineBeep)
                    ? AudioCueCategory::UiClick
                    : AudioCueCategory::WeaponFire;
                events.push_back(HudAudioEvent{
                    fireCat,
                    fireCue.empty() ? audioCueCategoryName(AudioCueCategory::WeaponFire) : std::string(fireCue),
                    makeNonPositionalParams(pos, 1.0f),
                });
            }
            if (current.weapon.reloading && !previous_.weapon.reloading) {
                const std::string_view reloadCue = weaponReloadCueForName(current.weapon.name);
                events.push_back(HudAudioEvent{
                    AudioCueCategory::WeaponReload,
                    reloadCue.empty() ? audioCueCategoryName(AudioCueCategory::WeaponReload) : std::string(reloadCue),
                    makeNonPositionalParams(pos, 0.9f),
                });
            }
            if (sameSlot && previous_.weapon.reloading && !current.weapon.reloading &&
                current.weapon.ammoInMag > previous_.weapon.ammoInMag) {
                const std::string_view cockCue = weaponCockCueForName(current.weapon.name);
                if (!cockCue.empty()) {
                    events.push_back(HudAudioEvent{
                        AudioCueCategory::WeaponReload,
                        std::string(cockCue),
                        makeNonPositionalParams(pos, 0.85f),
                    });
                }
            }
            if (!sameSlot) {
                const std::string_view powerupCue = weaponPowerupCueForName(current.weapon.name);
                if (!powerupCue.empty()) {
                    events.push_back(HudAudioEvent{
                        AudioCueCategory::WeaponReload,
                        std::string(powerupCue),
                        makeNonPositionalParams(pos, 0.8f),
                    });
                }
            }
            if (!triggers.suppressCallboxClickCue &&
                current.callboxActive && !previous_.callboxActive) {
                events.push_back(HudAudioEvent{
                    AudioCueCategory::UiClick,
                    audioCueCategoryName(AudioCueCategory::UiClick),
                    makeNonPositionalParams(pos, 0.7f),
                });
            }
        }
        if (!triggers.suppressHealthDropCues && wasAlive &&
            current.vitals.health < previous_.vitals.health) {
            const bool lethal = !(current.vitals.health > 0.0f);
            events.push_back(HudAudioEvent{
                lethal ? AudioCueCategory::PlayerDeath : AudioCueCategory::PlayerPain,
                std::string(lethal ? kPlayerCueDeath : kPlayerCuePain),
                makeNonPositionalParams(pos, lethal ? 1.0f : 0.9f),
            });
        }
    }

    if (!isDead) {
        if (triggers.dryFireAttempt) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::WeaponNoAmmo,
                audioCueCategoryName(AudioCueCategory::WeaponNoAmmo),
                makeNonPositionalParams(pos, 0.85f),
            });
        }
        if (triggers.footstep) {
            const FootstepSurface surface = triggers.footstepInWater
                ? FootstepSurface::Water
                : triggers.footstepSurface;
            const AudioCueCategory cat = (surface == FootstepSurface::Water)
                ? AudioCueCategory::FootstepWater
                : AudioCueCategory::FootstepDirt;
            events.push_back(HudAudioEvent{
                cat,
                footstepSurfaceCueId(surface),
                makeNonPositionalParams(pos, 0.65f),
            });
        }
    }
    if (triggers.boneCrunch) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::PlayerPain,
            std::string(kPlayerCueBoneCrunch),
            makeNonPositionalParams(pos, 0.95f),
        });
    }
    if (triggers.quicksand) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::AmbientLoop,
            std::string(kPlayerCueQuicksand),
            makeNonPositionalParams(pos, 0.7f),
        });
    }
    if (triggers.mineBeep) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::UiClick,
            std::string(kWeaponCueMineBeep),
            makeNonPositionalParams(pos, 0.85f),
        });
    }
    if (triggers.mineExplosion) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::WeaponFire,
            std::string(kWeaponCueMineExplosion),
            makeNonPositionalParams(pos, 1.0f),
        });
    }
    if (triggers.vortexClaim) {
        events.push_back(HudAudioEvent{
            AudioCueCategory::AmbientLoop,
            std::string(kWorldCueVortexClaim),
            makeNonPositionalParams(pos, 0.9f),
        });
    }
    if (!isDead) {
        if (triggers.tsuOn) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::UiClick,
                std::string(kUiCueTsuOn),
                makeNonPositionalParams(pos, 0.7f),
            });
        }
        if (triggers.tsuOff) {
            events.push_back(HudAudioEvent{
                AudioCueCategory::UiClick,
                std::string(kUiCueTsuOff),
                makeNonPositionalParams(pos, 0.7f),
            });
        }
    }

    previous_ = current;
    hasPrevious_ = true;
    return events;
}

std::vector<CuePlayResult> HudAudioDispatcher::dispatch(IAudioBackend& backend,
                                                        const AudioBank& bank,
                                                        AudioCueTable& cues,
                                                        const pp::hud::HudSnapshot& current,
                                                        const HudAudioTriggers& triggers,
                                                        float eyeHeight) {
    const ListenerState listener = computeListenerFromHud(current, eyeHeight);
    const std::vector<HudAudioEvent> events = diff(current, triggers);
    std::vector<CuePlayResult> results;
    results.reserve(events.size());

    for (const auto& ev : events) {
        CuePlayResult res = playCueAt(backend, bank, cues, ev.cueId, listener, ev.params);
        if (!res.ok() && ev.category != AudioCueCategory::Unknown) {
            res = playCategoryAt(backend, bank, ev.category, 0, listener, ev.params);
        }
        results.push_back(std::move(res));
    }
    return results;
}

namespace {

CuePlayResult playCueOrStem(IAudioBackend& backend,
                            const AudioBank& bank,
                            AudioCueTable& cues,
                            const std::string& stem,
                            AudioCueCategory fallbackCategory,
                            const ListenerState& listener,
                            const SpatialSoundParams& params) {
    CuePlayResult res;
    if (!stem.empty()) {
        res = playCueAt(backend, bank, cues, stem, listener, params);
        if (!res.ok()) {
            if (const AudioClip* clip = bank.findClip(stem)) {
                res.gains = computeSpatialGains(listener, params);
                res.handle = backend.play(*clip, params);
                if (res.ok()) {
                    res.stem = clip->stem;
                }
            }
        }
    }
    if (!res.ok() && fallbackCategory != AudioCueCategory::Unknown) {
        res = playCategoryAt(backend, bank, fallbackCategory, 0, listener, params);
    }
    return res;
}

} // namespace

std::vector<CuePlayResult> dispatchCallBoxEvents(
    IAudioBackend& backend,
    const AudioBank& bank,
    AudioCueTable& cues,
    const std::vector<pp::hud::CallBoxAudioEvent>& events,
    const ListenerState& listener,
    VoiceHandle& activeLoopVoice,
    float gainScale) {
    std::vector<CuePlayResult> results;
    results.reserve(events.size());
    const float clampedScale =
        (std::isfinite(gainScale) && gainScale > 0.0f)
            ? std::min(gainScale, 1.0f)
            : 0.0f;

    for (const auto& ev : events) {
        switch (ev.kind) {
            case pp::hud::CallBoxAudioEventKind::Switch: {
                SpatialSoundParams params = makeNonPositionalParams(listener.position, 0.75f * clampedScale);
                CuePlayResult res = playCueOrStem(
                    backend, bank, cues, ev.stem, AudioCueCategory::UiClick, listener, params);
                results.push_back(std::move(res));
                break;
            }
            case pp::hud::CallBoxAudioEventKind::LoopStart: {
                if (activeLoopVoice != kInvalidVoice) {
                    backend.stop(activeLoopVoice);
                    activeLoopVoice = kInvalidVoice;
                }
                SpatialSoundParams params = makeNonPositionalParams(listener.position, kCallBoxLoopBaseGain * clampedScale);
                params.loop = true;
                CuePlayResult res = playCueOrStem(
                    backend, bank, cues, ev.stem, AudioCueCategory::AmbientLoop, listener, params);
                if (res.ok()) {
                    activeLoopVoice = res.handle;
                }
                results.push_back(std::move(res));
                break;
            }
            case pp::hud::CallBoxAudioEventKind::LoopStop: {
                if (activeLoopVoice != kInvalidVoice) {
                    backend.stop(activeLoopVoice);
                    activeLoopVoice = kInvalidVoice;
                }
                break;
            }
            case pp::hud::CallBoxAudioEventKind::Roar: {
                SpatialSoundParams params = makeNonPositionalParams(listener.position, 1.0f * clampedScale);
                if (std::isfinite(ev.lureRangeMeters) && ev.lureRangeMeters > 0.0f) {
                    params.maxDistance = ev.lureRangeMeters;
                }
                CuePlayResult res = playCueOrStem(
                    backend, bank, cues, ev.stem, AudioCueCategory::DinoVocal, listener, params);
                results.push_back(std::move(res));
                break;
            }
        }
    }
    return results;
}

std::string_view weaponFireCueForName(std::string_view weaponName) noexcept {
    if (weaponName.empty()) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "rail")) {
        return kWeaponCueRailgunFire;
    }
    if (containsCaseInsensitive(weaponName, "shot")) {
        return kWeaponCueShotgunFire;
    }
    if (containsCaseInsensitive(weaponName, "shrink")) {
        return kWeaponCueShrinkrayFire;
    }
    if (containsCaseInsensitive(weaponName, "sonic")) {
        return kWeaponCueSonicFire;
    }
    if (containsCaseInsensitive(weaponName, "trank") ||
        containsCaseInsensitive(weaponName, "tranq")) {
        if (containsCaseInsensitive(weaponName, "rifle")) {
            return kWeaponCueTrankRifleFire;
        }
        return kWeaponCueTrankFire;
    }
    if (containsCaseInsensitive(weaponName, "electro")) {
        return kWeaponCueElectronRodFire;
    }
    if (containsCaseInsensitive(weaponName, "stasis")) {
        if (containsCaseInsensitive(weaponName, "gun")) {
            return kWeaponCueStasisPowerup;
        }
        return kWeaponCueStasisMine;
    }
    if (containsCaseInsensitive(weaponName, "mine")) {
        return kWeaponCueMineBeep;
    }
    if (containsCaseInsensitive(weaponName, "rifle")) {
        return kWeaponCueRifleFire;
    }
    return {};
}

std::string_view weaponReloadCueForName(std::string_view weaponName) noexcept {
    if (weaponName.empty()) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "shot")) {
        return kWeaponCueShotgunLoad;
    }
    if (containsCaseInsensitive(weaponName, "trank") ||
        containsCaseInsensitive(weaponName, "tranq")) {
        return kWeaponCueTrankLoad;
    }
    if (containsCaseInsensitive(weaponName, "foam")) {
        return kWeaponCueFoamgunLoad;
    }
    if (containsCaseInsensitive(weaponName, "rifle")) {
        return kWeaponCueRifleLoad;
    }
    return {};
}

std::string_view weaponCockCueForName(std::string_view weaponName) noexcept {
    if (weaponName.empty()) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "shot")) {
        return kWeaponCueShotgunCock;
    }
    if (containsCaseInsensitive(weaponName, "trank") ||
        containsCaseInsensitive(weaponName, "tranq")) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "rifle")) {
        return kWeaponCueRifleCock;
    }
    return {};
}

std::string_view weaponPowerupCueForName(std::string_view weaponName) noexcept {
    if (weaponName.empty()) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "rail")) {
        return kWeaponCueRailgunPowerup;
    }
    if (containsCaseInsensitive(weaponName, "stasis")) {
        return kWeaponCueStasisPowerup;
    }
    return {};
}

std::string_view weaponIdleLoopCueForName(std::string_view weaponName) noexcept {
    if (weaponName.empty()) {
        return {};
    }
    if (containsCaseInsensitive(weaponName, "rail")) {
        return kWeaponCueRailgunLoop;
    }
    if (containsCaseInsensitive(weaponName, "shrink")) {
        return kWeaponCueShrinkrayLoop;
    }
    if (containsCaseInsensitive(weaponName, "electro")) {
        return kWeaponCueElectronRodLoop;
    }
    return {};
}

bool WeaponLoopController::update(IAudioBackend& backend,
                                  const AudioBank& bank,
                                  AudioCueTable& cues,
                                  std::string_view activeWeaponName,
                                  const ListenerState& listener,
                                  float gainScale,
                                  IAudioBackend* liveTarget) {
    const std::string_view desiredCue = weaponIdleLoopCueForName(activeWeaponName);
    const float clampedScale =
        (std::isfinite(gainScale) && gainScale > 0.0f)
            ? std::min(gainScale, 1.0f)
            : 0.0f;

    if (activeVoice_ != kInvalidVoice && !backend.isPlaying(activeVoice_)) {
        activeVoice_ = kInvalidVoice;
        activeCueId_.clear();
        effectiveGain_ = 0.0f;
    }

    if (desiredCue.empty()) {
        stop(backend);
        return false;
    }

    if (activeVoice_ != kInvalidVoice && activeCueId_ == desiredCue) {
        if (liveTarget) {
            SpatialSoundParams params =
                makeNonPositionalParams(listener.position, kWeaponLoopBaseGain * clampedScale);
            params.loop = true;
            effectiveGain_ = params.baseGain;
            liveTarget->updateVoiceParams(activeVoice_, params);
        } else {
            updateGain(backend, listener, clampedScale);
        }
        return false;
    }

    stop(backend);

    SpatialSoundParams params = makeNonPositionalParams(listener.position, kWeaponLoopBaseGain * clampedScale);
    params.loop = true;
    const CuePlayResult res = playCueOrStem(
        backend, bank, cues, std::string(desiredCue), AudioCueCategory::AmbientLoop, listener, params);
    if (res.ok()) {
        activeVoice_ = res.handle;
        activeCueId_.assign(desiredCue);
        effectiveGain_ = params.baseGain;
        return true;
    }
    return false;
}

bool WeaponLoopController::updateGain(IAudioBackend& backend,
                                      const ListenerState& listener,
                                      float gainScale) noexcept {
    if (activeVoice_ == kInvalidVoice) {
        return false;
    }
    if (!backend.isPlaying(activeVoice_)) {
        activeVoice_ = kInvalidVoice;
        activeCueId_.clear();
        effectiveGain_ = 0.0f;
        return false;
    }
    const float clampedScale =
        (std::isfinite(gainScale) && gainScale > 0.0f)
            ? std::min(gainScale, 1.0f)
            : 0.0f;
    SpatialSoundParams params = makeNonPositionalParams(listener.position, kWeaponLoopBaseGain * clampedScale);
    params.loop = true;
    effectiveGain_ = params.baseGain;
    return backend.updateVoiceParams(activeVoice_, params);
}

void WeaponLoopController::stop(IAudioBackend& backend) noexcept {
    if (activeVoice_ != kInvalidVoice) {
        backend.stop(activeVoice_);
        activeVoice_ = kInvalidVoice;
    }
    activeCueId_.clear();
    effectiveGain_ = 0.0f;
}

void WeaponLoopController::reset() noexcept {
    activeVoice_ = kInvalidVoice;
    activeCueId_.clear();
    effectiveGain_ = 0.0f;
}

bool isPlayerDeadState(int state) noexcept {
    // SPlayer::vtable[35] (0x004B687E): [this+0x250] in {7, 8, 9}
    return state == static_cast<int>(PlayerAnimState::DieDefault) ||
           state == static_cast<int>(PlayerAnimState::DieMaul) ||
           state == static_cast<int>(PlayerAnimState::DieOther);
}

bool isPlayerHurtState(int state, bool hasActiveEquipment) noexcept {
    // SPlayer::vtable[36] (0x004B68D0): [this+0x250] in {4, 5, 6} && active
    if (!hasActiveEquipment) {
        return false;
    }
    return state == static_cast<int>(PlayerAnimState::HurtHigh) ||
           state == static_cast<int>(PlayerAnimState::HurtMid) ||
           state == static_cast<int>(PlayerAnimState::HurtLow);
}

std::string_view playerSoundSlotCueId(PlayerSoundSlot slot) noexcept {
    switch (slot) {
    case PlayerSoundSlot::Death:
        return kPlayerCueDeath;
    case PlayerSoundSlot::BoneCrunch:
        return kPlayerCueBoneCrunch;
    case PlayerSoundSlot::Pain1:
    case PlayerSoundSlot::Pain2:
    case PlayerSoundSlot::Pain3:
        return kPlayerCuePain;
    default:
        return {};
    }
}

PlayerPostureResult planPlayerPostureTransition(int currentState,
                                                PlayerAnimState requestedState) noexcept {
    PlayerPostureResult out{};
    out.state = static_cast<PlayerAnimState>(currentState);
    if (isPlayerDeadState(currentState)) {
        // SPlayer::vtable[38] (0x004B6807..0x004B6827) and
        // SPlayer::vtable[39] (0x004B684F..0x004B686F): no-op when dead.
        return out;
    }
    if (requestedState != PlayerAnimState::Stand &&
        requestedState != PlayerAnimState::Crouch) {
        return out;
    }
    out.applied = true;
    out.state = requestedState;
    return out;
}

PlayerDamageResult evaluatePlayerProjectileDamage(float currentHealth,
                                                  int currentState,
                                                  bool invulnerable,
                                                  float rawProjectileDamage,
                                                  int damageType) noexcept {
    PlayerDamageResult out{};
    out.newHealth = currentHealth;
    out.damageType = damageType;
    if (invulnerable) {
        // SPlayer::vtable[27] (0x004B6007..0x004B6029): early return when invulnerable.
        return out;
    }

    float dmg = rawProjectileDamage / kPlayerDamageDivisor;
    if (damageType == kPlayerStunDamageType) {
        // 0x004B6070..0x004B6093: halve damage, set stun timer [this+0x248] = 30.0f.
        dmg /= 2.0f;
        out.halvedAndStunned = true;
        out.stunTimerSec = kPlayerStunTimerSec;
    }

    out.applied = true;
    out.normalizedDamage = dmg;
    out.newHealth = currentHealth - dmg;
    // SPlayer::vtable[27] (0x004B60BA..0x004B60C5):
    //   fcomp dword ptr [0x5c0f10] (0.0f); fnstsw ax; test ah, 0x41; je -> skips death only when > 0.0f
    //   (<= 0.0f and NaN both trigger death when not already dead).
    out.triggeredDeath = !(out.newHealth > 0.0f) && !isPlayerDeadState(currentState);
    return out;
}

PlayerHurtPlan planPlayerHurtReaction(float health,
                                      int currentState,
                                      bool hasActiveEquipment,
                                      int randomValue) noexcept {
    PlayerHurtPlan plan{};
    if (isPlayerDeadState(currentState)) {
        // SPlayer::vtable[37] (0x004B66BD..0x004B66DB): ignore hurt when dead.
        return plan;
    }

    // SPlayer::vtable[37] (0x004B66EC..0x004B6729):
    //   fcomp [0x5c18f0] (0.5);  fnstsw ax; test ah, 0x41; jne -> <= 0.5 (or NaN) skips HurtHigh
    //   fcomp [0x5c4470] (0.25); fnstsw ax; test ah, 0x41; jne -> <= 0.25 (or NaN) skips HurtMid
    plan.applied = true;
    if (health > kPlayerHurtThresholdHigh) {
        plan.state = PlayerAnimState::HurtHigh;
    } else if (health > kPlayerHurtThresholdLow) {
        plan.state = PlayerAnimState::HurtMid;
    } else {
        plan.state = PlayerAnimState::HurtLow;
    }

    // 0x004B672E..0x004B67DA: only trigger camera flash + pain sound if not already hurt.
    if (!isPlayerHurtState(currentState, hasActiveEquipment)) {
        plan.triggerFlashAndPain = true;
        plan.flash = PlayerHurtFlashParams{};
        const int idx = ((randomValue % 3) + 3) % 3;
        plan.painSlot = static_cast<PlayerSoundSlot>(
            static_cast<int>(PlayerSoundSlot::Pain1) + idx);
        plan.cueId = playerSoundSlotCueId(plan.painSlot);
    }
    return plan;
}

PlayerDeathPlan planPlayerDeathReaction(int currentState, int attackerKind) noexcept {
    PlayerDeathPlan plan{};
    if (isPlayerDeadState(currentState)) {
        // SPlayer::vtable[40] (0x004B61AD..0x004B61D1): ignore if already dead.
        return plan;
    }

    plan.applied = true;
    plan.clearActiveTimer = true; // [this+0x27c] = 0 at 0x004B6221
    if (attackerKind == 1) {
        plan.state = PlayerAnimState::DieMaul;
        plan.soundSlots.push_back(PlayerSoundSlot::BoneCrunch);
        plan.soundSlots.push_back(PlayerSoundSlot::Death);
    } else if (attackerKind == 2) {
        plan.state = PlayerAnimState::DieOther;
        plan.soundSlots.push_back(PlayerSoundSlot::Death);
    } else {
        plan.state = PlayerAnimState::DieDefault;
        plan.soundSlots.push_back(PlayerSoundSlot::Death);
    }

    for (const PlayerSoundSlot slot : plan.soundSlots) {
        plan.cueIds.push_back(playerSoundSlotCueId(slot));
    }
    return plan;
}

std::vector<CuePlayResult> dispatchPlayerSoundSlots(
    IAudioBackend& backend,
    const AudioBank& bank,
    AudioCueTable& cues,
    const std::vector<PlayerSoundSlot>& slots,
    const ListenerState& listener,
    float gain) {
    std::vector<CuePlayResult> results;
    results.reserve(slots.size());
    const float clampedGain =
        (std::isfinite(gain) && gain > 0.0f)
            ? std::min(gain, 1.0f)
            : 0.0f;
    for (const PlayerSoundSlot slot : slots) {
        const std::string_view cueId = playerSoundSlotCueId(slot);
        if (cueId.empty()) {
            continue;
        }
        SpatialSoundParams params = makeNonPositionalParams(listener.position, clampedGain);
        const AudioCueCategory fallbackCat = (slot == PlayerSoundSlot::Death)
                                                 ? AudioCueCategory::PlayerDeath
                                                 : AudioCueCategory::PlayerPain;
        results.push_back(
            playCueOrStem(backend, bank, cues, std::string(cueId), fallbackCat, listener, params));
    }
    return results;
}

PlayerMessageRoute routePlayerMessage(int currentState,
                                      int msgKind,
                                      bool handlerHandled) noexcept {
    // SPlayer::vtable[8] (0x004B0A8F): dead check via vtable[35] (0x004B0AA8)
    if (isPlayerDeadState(currentState)) {
        return PlayerMessageRoute::IgnoredDead;
    }
    // 0x004B0AC2: msgKind == 1 -> primary handler 0x004B3D51
    if (msgKind == 1 && handlerHandled) {
        return PlayerMessageRoute::HandledPrimary;
    }
    // 0x004B0AE5: msgKind == 3 -> tertiary handler 0x004B5123
    if (msgKind == 3 && handlerHandled) {
        return PlayerMessageRoute::HandledTertiary;
    }
    // 0x004B0B08: fallback to base handler 0x0040EBD0
    return PlayerMessageRoute::FallbackBase;
}

PlayerAttachmentPose computePlayerAttachmentPose(const Vec3& basePosition,
                                                 const Vec3& baseRotationDeg,
                                                 const Vec3& attachOffset,
                                                 const Vec3& attachRotationRad,
                                                 float height,
                                                 float scale) noexcept {
    auto clampDoubleToFloat = [](double v) noexcept -> float {
        constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
        if (!std::isfinite(v)) {
            return 0.0f;
        }
        if (v > kMaxF) {
            return std::numeric_limits<float>::max();
        }
        if (v < -kMaxF) {
            return -std::numeric_limits<float>::max();
        }
        return static_cast<float>(v);
    };

    PlayerAttachmentPose pose;
    // SPlayer::vtable[11] (0x004B52CB..0x004B5324)
    pose.worldPosition.x = clampDoubleToFloat(
        static_cast<double>(basePosition.x) + static_cast<double>(attachOffset.x));
    pose.worldPosition.y = clampDoubleToFloat(
        static_cast<double>(basePosition.y) + static_cast<double>(attachOffset.y) +
        (static_cast<double>(height) * static_cast<double>(scale)));
    pose.worldPosition.z = clampDoubleToFloat(
        static_cast<double>(basePosition.z) + static_cast<double>(attachOffset.z));
    // SPlayer::vtable[12] (0x004B53F2..0x004B5448), qword ptr [0x5c4458]
    pose.rotationDeg.x = clampDoubleToFloat(
        static_cast<double>(baseRotationDeg.x) + (static_cast<double>(attachRotationRad.x) * kPlayerRadToDeg));
    pose.rotationDeg.y = clampDoubleToFloat(
        static_cast<double>(baseRotationDeg.y) + (static_cast<double>(attachRotationRad.y) * kPlayerRadToDeg));
    pose.rotationDeg.z = clampDoubleToFloat(
        static_cast<double>(baseRotationDeg.z) + (static_cast<double>(attachRotationRad.z) * kPlayerRadToDeg));
    return pose;
}

PlayerEquipFrameStep stepPlayerEquipAnimationFrame(int activeEquipIndex,
                                                   bool loopEnabled,
                                                   int currentFrame,
                                                   int frameCount) noexcept {
    PlayerEquipFrameStep step;
    // SPlayer::vtable[34] (0x004B54DE): cmp [ebp-0x14], 0; jl 0x4b5bcf
    if (activeEquipIndex < 0) {
        return step;
    }
    // 0x004B5540..0x004B5548: bit 0 of [equip+8] enables frame advancement
    if (!loopEnabled) {
        step.nextFrame = currentFrame;
        return step;
    }
    const long long candidate = static_cast<long long>(currentFrame) + 1;
    // 0x004B554A..0x004B556F: requires 0 < candidate <= frameCount; wraps at == frameCount
    if (candidate > 0 && candidate <= static_cast<long long>(frameCount)) {
        step.valid = true;
        if (candidate == static_cast<long long>(frameCount)) {
            step.nextFrame = 0;
            step.wrapped = true;
        } else {
            step.nextFrame = static_cast<int>(candidate);
            step.wrapped = false;
        }
    } else {
        step.nextFrame = currentFrame;
    }
    return step;
}

} // namespace pp::audio
