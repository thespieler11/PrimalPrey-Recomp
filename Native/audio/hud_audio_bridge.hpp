#pragma once

#include "audio/audio_mixer.hpp"
#include "hud/hud_callbox.hpp"
#include "hud/hud_layout.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// Authentic PlayerSounds surface footstep variants cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
// - footstep01 (0x005FAC64), footstep02 (0x005FAC80)
// - footstep-water01 (0x005FAC9C), footstep-water02 (0x005FACC0)
// - footstep-mud01 (0x005FACE4), footstep-mud02 (0x005FAD04)
// - footstep-stone01 (0x005FAD24), footstep-stone02 (0x005FAD48)
// - player-pain01 (0x005FAD90), player-pain02 (0x005FADB0), player-pain03 (0x005FADD0)
// - bone crunch (0x005FAE10)
enum class FootstepSurface {
    Dirt = 0,
    Water,
    Mud,
    Stone,
};

inline constexpr std::string_view kPlayerCueFootDirt = "player:foot:dirt";
inline constexpr std::string_view kPlayerCueFootWater = "player:foot:water";
inline constexpr std::string_view kPlayerCueFootMud = "player:foot:mud";
inline constexpr std::string_view kPlayerCueFootStone = "player:foot:stone";
inline constexpr std::string_view kPlayerCuePain = "player:pain";
inline constexpr std::string_view kPlayerCueBoneCrunch = "player:bone_crunch";

const char* footstepSurfaceCueId(FootstepSurface surface) noexcept;

// Bind authentic PrimalPrey.exe PlayerSounds WAV stems present in `bank` into
// `cues` under the `player:*` cue identifiers. Returns number of bound stems.
std::size_t bindPlayerSoundCues(AudioCueTable& cues, const AudioBank& bank);

// Authentic WeaponSounds cue IDs grounded in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt (VAs 0x005F21A8..0x005F464C)
// and matching corpus ws-*.wav stems.
inline constexpr std::string_view kWeaponCueElectronRodFire = "weapon:electronrod:fire";
inline constexpr std::string_view kWeaponCueElectronRodLoop = "weapon:electronrod:loop";
inline constexpr std::string_view kWeaponCueMineBeep = "weapon:mine:beep";
inline constexpr std::string_view kWeaponCueMineExplosion = "weapon:mine:explosion";
inline constexpr std::string_view kWeaponCueRailgunFire = "weapon:railgun:fire";
inline constexpr std::string_view kWeaponCueRailgunLoop = "weapon:railgun:loop";
inline constexpr std::string_view kWeaponCueRailgunPowerup = "weapon:railgun:powerup";
inline constexpr std::string_view kWeaponCueRifleFire = "weapon:rifle:fire";
inline constexpr std::string_view kWeaponCueRifleLoad = "weapon:rifle:load";
inline constexpr std::string_view kWeaponCueRifleCock = "weapon:rifle:cock";
inline constexpr std::string_view kWeaponCueShotgunFire = "weapon:shotgun:fire";
inline constexpr std::string_view kWeaponCueShotgunLoad = "weapon:shotgun:load";
inline constexpr std::string_view kWeaponCueShotgunCock = "weapon:shotgun:cock";
inline constexpr std::string_view kWeaponCueShrinkrayFire = "weapon:shrinkray:fire";
inline constexpr std::string_view kWeaponCueShrinkrayLoop = "weapon:shrinkray:loop";
inline constexpr std::string_view kWeaponCueSonicFire = "weapon:sonic:fire";
inline constexpr std::string_view kWeaponCueStasisMine = "weapon:stasis:mine";
inline constexpr std::string_view kWeaponCueStasisPowerup = "weapon:stasis:powerup";
inline constexpr std::string_view kWeaponCueTrankFire = "weapon:trank:fire";
inline constexpr std::string_view kWeaponCueTrankLoad = "weapon:trank:load";
inline constexpr std::string_view kWeaponCueFoamgunLoad = "weapon:foamgun:load";

// Bind authentic PrimalPrey.exe weapon WAV stems present in `bank` into
// `cues` under the `weapon:*` cue identifiers. Returns number of bound stems.
std::size_t bindWeaponSoundCues(AudioCueTable& cues, const AudioBank& bank);

// Explicit World / Ambient / Vortex / UI / Player-Hazard cue IDs covering the
// remaining non-dinosaur stems in the 118-file Primal Prey audio corpus.
inline constexpr std::string_view kPlayerCueDeath = "player:death";
inline constexpr std::string_view kPlayerCueQuicksand = "player:quicksand";
inline constexpr std::string_view kAmbientCueWaterLoop = "ambient:water_loop";
inline constexpr std::string_view kAmbientCueSwamp = "ambient:swamp";
inline constexpr std::string_view kAmbientCueLava = "ambient:lava";
inline constexpr std::string_view kAmbientCueWildlifeLoop = "ambient:wildlife_loop";
inline constexpr std::string_view kAmbientCueDragonfly = "ambient:dragonfly";
inline constexpr std::string_view kAmbientCueAmphibian = "ambient:amphibian";
inline constexpr std::string_view kAmbientCueInsect = "ambient:insect";
inline constexpr std::string_view kAmbientCueSmallDino = "ambient:smalldino";
inline constexpr std::string_view kAmbientCueBird = "ambient:bird";
inline constexpr std::string_view kAmbientCueFrogs = "ambient:frogs";
inline constexpr std::string_view kAmbientCueJungleAnimal = "ambient:jungle_animal";
inline constexpr std::string_view kWorldCueVortex = "world:vortex";
inline constexpr std::string_view kWorldCueVortexClaim = "world:vortex_claim";
inline constexpr std::string_view kUiCueClick = "ui:click";
inline constexpr std::string_view kUiCueMouseOver = "ui:mouseover";
inline constexpr std::string_view kUiCueTsuOn = "ui:tsu_on";
inline constexpr std::string_view kUiCueTsuOff = "ui:tsu_off";
inline constexpr std::string_view kUiCueTransitionIn = "ui:transition_in";
inline constexpr std::string_view kUiCueTransitionOut = "ui:transition_out";
inline constexpr std::string_view kUiCueIntro = "ui:intro";
inline constexpr std::string_view kUiCueDyno = "ui:dyno";

// Bind World / Ambient / Vortex / UI / Player-Hazard WAV stems present in
// `bank` into `cues`. Returns number of bound stems.
std::size_t bindWorldAndUiSoundCues(AudioCueTable& cues, const AudioBank& bank);

// Explicit cue IDs for CallBox, Weather, Dino death-drop, and legacy vocal
// stems present in the 118-file Primal Prey corpus.
inline constexpr std::string_view kCallBoxCueSwitch = "callbox:switch";
inline constexpr std::string_view kCallBoxCueLoop = "callbox:loop";
inline constexpr std::string_view kWeatherCueRain = "weather:rain";
inline constexpr std::string_view kWeatherCueThunder = "weather:thunder";
inline constexpr std::string_view kDinoCueDeathDrop = "dino:death_drop";
inline constexpr std::string_view kDinoCueQuetzalLegacy = "dino:quetzalcoatlus:legacy";

// Bind CallBox, Weather, Dino death-drop, and legacy vocal WAV stems present
// in `bank` into `cues`. Returns number of bound stems.
std::size_t bindCorpusResidualSoundCues(AudioCueTable& cues, const AudioBank& bank);

// Explicit edge/action triggers that are not derivable purely by diffing
// two HudSnapshot values (e.g. a dry-fire click or a footstep contact).
struct HudAudioTriggers {
    bool dryFireAttempt = false;
    bool footstep = false;
    bool footstepInWater = false; // legacy shorthand: overrides footstepSurface to Water
    FootstepSurface footstepSurface = FootstepSurface::Dirt;
    bool boneCrunch = false;
};

struct HudAudioEvent {
    AudioCueCategory category = AudioCueCategory::Unknown;
    std::string cueId;
    SpatialSoundParams params{};
};

// Build a ListenerState from a HudSnapshot using the same world convention
// as pp::hud::computeBearingDegrees (+Z = North / 0 deg, +X = East / 90 deg, clockwise).
ListenerState computeListenerFromHud(const pp::hud::HudSnapshot& snapshot,
                                     float eyeHeight = 0.0f) noexcept;

// Stateful edge-detector that diffs consecutive HudSnapshot frames and emits
// deterministic audio cue events for weapon fire/reload, dry-fire, footsteps,
// and UI callbox activation.
class HudAudioDispatcher {
public:
    void reset() noexcept;

    // Diff `current` against the previously observed snapshot and update state.
    // The very first call after construction/reset establishes the baseline
    // and only emits explicit trigger events (dryFireAttempt, footstep).
    std::vector<HudAudioEvent> diff(const pp::hud::HudSnapshot& current,
                                    const HudAudioTriggers& triggers = {});

    // Diff and immediately play all resulting events on `backend`.
    // Tries playCueAt() first, then falls back to playCategoryAt() if the
    // cue id is not explicitly bound in `cues`.
    std::vector<CuePlayResult> dispatch(IAudioBackend& backend,
                                        const AudioBank& bank,
                                        AudioCueTable& cues,
                                        const pp::hud::HudSnapshot& current,
                                        const HudAudioTriggers& triggers = {},
                                        float eyeHeight = 0.0f);

private:
    bool hasPrevious_ = false;
    pp::hud::HudSnapshot previous_{};
};

inline constexpr float kCallBoxLoopBaseGain = 0.6f;

// Dispatch queued CallBoxAudioEvent entries (Switch / LoopStart / LoopStop / Roar)
// through an IAudioBackend using cue lookup with AudioBank stem fallback.
// Tracks the active callbox loop voice handle in `activeLoopVoice` so LoopStop
// (and repeated LoopStart) cleanly stops the previous looping voice.
// `gainScale` allows callers (such as SoundRuntime) to apply AreaLimitations scaling.
std::vector<CuePlayResult> dispatchCallBoxEvents(
    IAudioBackend& backend,
    const AudioBank& bank,
    AudioCueTable& cues,
    const std::vector<pp::hud::CallBoxAudioEvent>& events,
    const ListenerState& listener,
    VoiceHandle& activeLoopVoice,
    float gainScale = 1.0f);

} // namespace pp::audio
