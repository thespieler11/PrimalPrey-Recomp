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
inline constexpr std::string_view kWeaponCueTrankRifleFire = "weapon:trank_rifle:fire";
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
    bool weaponFired = false;
    bool dryFireAttempt = false;
    bool footstep = false;
    bool footstepInWater = false; // legacy shorthand: overrides footstepSurface to Water
    FootstepSurface footstepSurface = FootstepSurface::Dirt;
    bool boneCrunch = false;
    bool quicksand = false;
    bool mineBeep = false;
    bool mineExplosion = false;
    bool vortexClaim = false;
    bool tsuOn = false;
    bool tsuOff = false;
    bool suppressHealthDropCues = false;
    bool suppressCallboxClickCue = false;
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

// Base gain for equipped-weapon idle hum loops (Railgun / ShrinkRay / ElectronRod).
inline constexpr float kWeaponLoopBaseGain = 0.55f; // PLACEHOLDER: pending PrimalPrey.exe parity

// Map an equipped weapon name/class to its authentic fire, reload, cock, or
// equip power-up cue ID, or empty if no specific binding exists (callers fall
// back to generic category for fire/reload, or emit nothing for cock/power-up).
// Disassembly references (PrimalPrey.exe, SHA-256 4FE6AEB8...B6278, strings_gameplay.txt):
// - "ws-mine-beep"       (0x005F21A8)
// - "ws-railgun-powerup" (0x005F3DEC)
// - "ws-stasis-powerup"  (0x005F44D0)
std::string_view weaponFireCueForName(std::string_view weaponName) noexcept;
std::string_view weaponReloadCueForName(std::string_view weaponName) noexcept;
std::string_view weaponCockCueForName(std::string_view weaponName) noexcept;
std::string_view weaponPowerupCueForName(std::string_view weaponName) noexcept;

// Map an equipped weapon name/class (e.g. "Railgun", "SDWRail", "Shrink Ray",
// "SDWShrink", "ElectronRod") to its authentic looping hum cue ID, or empty
// if the weapon has no equip/unequip loop.
// Disassembly references (PrimalPrey.exe, SHA-256 4FE6AEB8...B6278):
// - SDWRail::vtable[1]  (0x00463D3B, vt=0x005C2254): loads "ws-railgun-loop" (0x005F3E08) into [this+0x1a4]
// - SDWRail::vtable[17] (0x00464086): starts [this+0x1a4] looping (arg=1)
// - SDWRail::vtable[18] (0x004640C8): stops  [this+0x1a4]
// - SDWShrink::vtable[17] (0x00465EE3, vt=0x005C2350): starts [this+0x198] looping (arg=1)
// - SDWShrink::vtable[18] (0x00465F25): stops  [this+0x198]
// - "ws-shrinkray-hum-loop" (0x005F4354)
// - "ws-electron-rod-humloop" (corpus companion)
std::string_view weaponIdleLoopCueForName(std::string_view weaponName) noexcept;

// Stateful equip/unequip loop controller mirroring SDWRail/SDWShrink vtable[17]/[18].
// Keeps a single active weapon loop voice handle, stops it when switching away or
// unequipping, prunes stale handles, and live-scales gain via updateVoiceParams().
class WeaponLoopController {
public:
    // Update the active weapon loop to match `activeWeaponName`.
    // If `liveTarget` is non-null, live gain updates for an already-playing loop
    // are sent through it; start/stop always go through `backend`.
    // Returns true if a new loop voice was started.
    bool update(IAudioBackend& backend,
                const AudioBank& bank,
                AudioCueTable& cues,
                std::string_view activeWeaponName,
                const ListenerState& listener,
                float gainScale = 1.0f,
                IAudioBackend* liveTarget = nullptr);

    // Live-scale the currently active loop voice without restarting it.
    // Returns true if an active voice was updated.
    bool updateGain(IAudioBackend& backend,
                    const ListenerState& listener,
                    float gainScale = 1.0f) noexcept;

    // Stop the active loop voice (if any) and clear state.
    void stop(IAudioBackend& backend) noexcept;

    // Clear tracked state without calling into a backend.
    void reset() noexcept;

    VoiceHandle activeVoice() const noexcept { return activeVoice_; }
    const std::string& activeCueId() const noexcept { return activeCueId_; }
    float effectiveGain() const noexcept { return effectiveGain_; }
    bool isActive() const noexcept { return activeVoice_ != kInvalidVoice; }

private:
    VoiceHandle activeVoice_ = kInvalidVoice;
    std::string activeCueId_;
    float effectiveGain_ = 0.0f;
};

// ---------------------------------------------------------------------------
// Disassembly-grounded SPlayer damage / hurt / death reaction & sound slots
// Source: _local_disasm/disasm_gameplay.txt (original 1.0.0.1 binary,
// SHA-256 4FE6AEB8...B6278, vt=0x005C43A0):
// - SPlayer::vtable[27] (0x004B5FE6): projectile damage / stun / death trigger
// - SPlayer::vtable[35] (0x004B687E): isDead()  ([this+0x250] in {7, 8, 9})
// - SPlayer::vtable[36] (0x004B68D0): isHurt()  ([this+0x250] in {4, 5, 6} && active)
// - SPlayer::vtable[37] (0x004B669C): hurt reaction, camera flash, pain slots 11..13
// - SPlayer::vtable[38] (0x004B67EE): set state 1 if not dead
// - SPlayer::vtable[39] (0x004B6836): set state 2 if not dead
// - SPlayer::vtable[40] (0x004B6173): death reaction, bone crunch (10) + death (9)
// ---------------------------------------------------------------------------
enum class PlayerAnimState : int {
    Stand = 1,
    Crouch = 2,
    HurtHigh = 4,   // health >= 0.50 (0x5c18f0)
    HurtMid = 5,    // health >= 0.25 (0x5c4470)
    HurtLow = 6,    // health <  0.25
    DieDefault = 7, // attacker kind != 1 && != 2
    DieMaul = 8,    // attacker kind == 1 (plays slot 10 bone crunch then slot 9 death)
    DieOther = 9,   // attacker kind == 2
};

enum class PlayerSoundSlot : int {
    Death = 9,       // 0x09 (SPlayer::vtable[40] 0x004B6268 / 0x004B62A1)
    BoneCrunch = 10, // 0x0A ("bone crunch" 0x005FAE10, SPlayer::vtable[40] 0x004B6231)
    Pain1 = 11,      // 0x0B ("player-pain01" 0x005FAD90, SPlayer::vtable[37] 0x004B678B)
    Pain2 = 12,      // 0x0C ("player-pain02" 0x005FADB0, SPlayer::vtable[37] 0x004B6792)
    Pain3 = 13,      // 0x0D ("player-pain03" 0x005FADD0, SPlayer::vtable[37] 0x004B6799)
};

inline constexpr float kPlayerHurtThresholdHigh = 0.5f;   // 0x005C18F0 (f64=0.5)
inline constexpr float kPlayerHurtThresholdLow = 0.25f;   // 0x005C4470 (f64=0.25)
inline constexpr float kPlayerDamageDivisor = 2000.0f;    // 0x005C1FC4 (f32=2000.0)
inline constexpr int kPlayerStunDamageType = 3;           // 0x004B6070
inline constexpr float kPlayerStunTimerSec = 30.0f;       // 0x41F00000 at 0x004B6093 ([this+0x248])
inline constexpr float kPlayerHurtFlashDuration = 1.125f; // 0x3F900000 at 0x004B6762
inline constexpr float kPlayerHurtFlashR = 1.0f;          // 0x3F800000 at 0x004B675D
inline constexpr float kPlayerHurtFlashG = 0.0f;          // 0x004B675B
inline constexpr float kPlayerHurtFlashB = 0.0f;          // 0x004B6759
inline constexpr float kPlayerHurtFlashAlpha = 0.8f;      // 0x3F4CCCCD at 0x004B6754

bool isPlayerDeadState(int state) noexcept;
bool isPlayerHurtState(int state, bool hasActiveEquipment) noexcept;
std::string_view playerSoundSlotCueId(PlayerSoundSlot slot) noexcept;

struct PlayerPostureResult {
    bool applied = false;
    PlayerAnimState state = PlayerAnimState::Stand;
};

// SPlayer::vtable[38] (0x004B67EE) requests Stand (1) if not dead.
// SPlayer::vtable[39] (0x004B6836) requests Crouch (2) if not dead.
PlayerPostureResult planPlayerPostureTransition(int currentState,
                                                PlayerAnimState requestedState) noexcept;

struct PlayerDamageResult {
    bool applied = false;
    float normalizedDamage = 0.0f;
    float newHealth = 0.0f;
    bool halvedAndStunned = false;
    float stunTimerSec = 0.0f;
    bool triggeredDeath = false;
    int damageType = 0;
};

PlayerDamageResult evaluatePlayerProjectileDamage(float currentHealth,
                                                  int currentState,
                                                  bool invulnerable,
                                                  float rawProjectileDamage,
                                                  int damageType) noexcept;

struct PlayerHurtFlashParams {
    float durationOrScale = kPlayerHurtFlashDuration;
    float r = kPlayerHurtFlashR;
    float g = kPlayerHurtFlashG;
    float b = kPlayerHurtFlashB;
    float alpha = kPlayerHurtFlashAlpha;
};

struct PlayerHurtPlan {
    bool applied = false;
    PlayerAnimState state = PlayerAnimState::Stand;
    bool triggerFlashAndPain = false;
    PlayerHurtFlashParams flash{};
    PlayerSoundSlot painSlot = PlayerSoundSlot::Pain1;
    std::string_view cueId{};
};

PlayerHurtPlan planPlayerHurtReaction(float health,
                                      int currentState,
                                      bool hasActiveEquipment,
                                      int randomValue) noexcept;

struct PlayerDeathPlan {
    bool applied = false;
    PlayerAnimState state = PlayerAnimState::DieDefault;
    bool clearActiveTimer = false;
    std::vector<PlayerSoundSlot> soundSlots;
    std::vector<std::string_view> cueIds;
};

PlayerDeathPlan planPlayerDeathReaction(int currentState, int attackerKind) noexcept;

std::vector<CuePlayResult> dispatchPlayerSoundSlots(
    IAudioBackend& backend,
    const AudioBank& bank,
    AudioCueTable& cues,
    const std::vector<PlayerSoundSlot>& slots,
    const ListenerState& listener,
    float gain = 1.0f);

// ---------------------------------------------------------------------------
// Disassembly-grounded SPlayer message dispatch & camera/attachment transforms
// Source: _local_disasm/disasm_gameplay.txt (original 1.0.0.1 binary,
// SHA-256 4FE6AEB8...B6278, vt=0x005C43A0):
// - SPlayer::vtable[8]  (0x004B0A8F..0x004B0B2A): dead guard via vtable[35],
//                       msgKind==1 -> primary (0x4b3d51),
//                       msgKind==3 -> tertiary (0x4b5123),
//                       else / unhandled -> base (0x40ebd0).
// - SPlayer::vtable[11] (0x004B5223..0x004B5342): basePos + attachOffset with
//                       y += height * scale (0x004B52CB..0x004B5324).
// - SPlayer::vtable[12] (0x004B5345..0x004B5469): baseDeg + attachRad * 57.2958
//                       (qword ptr [0x5c4458] = 180 / pi).
// - SPlayer::vtable[34] (0x004B546C..0x004B556F): active equip index >= 0 check,
//                       flags & 1 loop bit, frame wrap (next == count ? 0 : next).
// ---------------------------------------------------------------------------
inline constexpr double kPlayerRadToDeg = 57.29577951308232; // qword ptr [0x5c4458]

enum class PlayerMessageRoute {
    IgnoredDead = 0,
    HandledPrimary = 1,
    HandledTertiary = 2,
    FallbackBase = 3,
};

PlayerMessageRoute routePlayerMessage(int currentState,
                                      int msgKind,
                                      bool handlerHandled) noexcept;

struct PlayerAttachmentPose {
    Vec3 worldPosition{};
    Vec3 rotationDeg{};
};

PlayerAttachmentPose computePlayerAttachmentPose(const Vec3& basePosition,
                                                 const Vec3& baseRotationDeg,
                                                 const Vec3& attachOffset,
                                                 const Vec3& attachRotationRad,
                                                 float height,
                                                 float scale) noexcept;

struct PlayerEquipFrameStep {
    bool valid = false;
    int nextFrame = 0;
    bool wrapped = false;
};

PlayerEquipFrameStep stepPlayerEquipAnimationFrame(int activeEquipIndex,
                                                   bool loopEnabled,
                                                   int currentFrame,
                                                   int frameCount) noexcept;

} // namespace pp::audio
