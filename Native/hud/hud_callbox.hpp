#pragma once

#include "hud/hud_layout.hpp"
#include "hud/hud_screens.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Authentic SDECallBox / SCallBox constants cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
// - .?AVSDECallBox@@                              (VA 0x005F1730)
// - .?AVSCallBox@@                                (VA 0x005F1A38)
// - "callbox-changecall-switch"                   (VA 0x005F178C)
// - "callbox-loop"                                (VA 0x005F17B4)
// - "SDECallBox::Init : stand animation not found"(VA 0x005F17F4)
// - "SDECallBox::Init : call animation not found" (VA 0x005F1840)
// - "Normal_dinosaurs"                            (VAs 0x005F1898, 0x005F19E4)
// - "layout s hudcallbox screens.scr:hudcallbox"  (VA 0x005F18E4)
// - "layout h hudcallbox screens.scr:hudcallbox"  (VA 0x005F1A00)
// - "-roar"                                       (VA 0x005F19A0)
// - "Quetzalcoatlus"                              (VA 0x005F19D4)
inline constexpr const char* kCallBoxSwitchSoundStem = "callbox-changecall-switch";
inline constexpr const char* kCallBoxLoopSoundStem = "callbox-loop";
inline constexpr const char* kCallBoxRoarSuffix = "-roar";
inline constexpr const char* kCallBoxNormalDinosGroup = "Normal_dinosaurs";
inline constexpr const char* kCallBoxQuetzalcoatlus = "Quetzalcoatlus";

// Authentic CallBox lure range from corpus Equip.sss:
//   object CallBox { set Range 100 }
inline constexpr float kCallBoxDefaultRangeMeters = 100.0f;

// SDECallBox animation/equipment phase matching "stand" and "call" init checks.
enum class CallBoxPhase {
    Inactive = 0,
    Idle,
    Calling,
};

const char* callBoxPhaseName(CallBoxPhase phase) noexcept;

struct CallBoxTarget {
    std::string dinoName;
    std::string roarStem;
    float lureRangeMeters = kCallBoxDefaultRangeMeters;
    bool isSpecialGroup = false;    // e.g. Quetzalcoatlus vs Normal_dinosaurs
};

// Build canonical corpus roar stem ("As-<dinoName>-roar") matching WAV files
// such as As-TRex-roar.wav and As-Quetzalcoatlus-roar.wav.
std::string makeCallBoxRoarStem(std::string_view dinoName);

// Build default target list for all standard Primal Prey callbox species.
std::vector<CallBoxTarget> makeDefaultCallBoxTargets();

// Pending audio cue events emitted by CallBoxState transitions so the audio
// layer (or SoundRuntime) can trigger switch clicks, callbox loops, and roars
// without introducing a hud -> audio header dependency.
enum class CallBoxAudioEventKind {
    Switch = 0,
    LoopStart,
    LoopStop,
    Roar,
};

struct CallBoxAudioEvent {
    CallBoxAudioEventKind kind = CallBoxAudioEventKind::Switch;
    std::string stem;
    std::string dinoName;
    bool loop = false;
    float lureRangeMeters = 0.0f;
};

struct CallBoxLayout {
    bool visible = false;
    CallBoxPhase phase = CallBoxPhase::Inactive;
    HudRect anchorRect{};
    std::vector<HudSpriteCommand> sprites;
    std::vector<HudTextCommand> texts;
};

// Headless SDECallBox controller managing target selection, stand/call phases,
// screens.scr:hudcallbox visibility, audio event emission, and HUD layout.
class CallBoxState {
public:
    CallBoxState() = default;

    void setTargets(std::vector<CallBoxTarget> targets);
    void addTarget(CallBoxTarget target);
    void clearTargets() noexcept;

    void setCallDurationSec(double durationSec) noexcept;
    double callDurationSec() const noexcept { return callDurationSec_; }

    // Equip/unequip callbox; optionally syncs HudScreenState::HudCallbox.
    void equip(HudScreenState* screens = nullptr);
    void unequip(HudScreenState* screens = nullptr);

    // Selection controls (emit Switch event when equipped and index changes).
    bool selectIndex(std::size_t index);
    bool selectByName(std::string_view dinoName);
    bool cycleNext();
    bool cyclePrev();

    // Call activation controls.
    bool triggerCall();
    bool stopCall();

    // Advance active call timer. Returns true if the call auto-stopped this tick.
    bool update(double dtSec);

    // Drain queued audio events since the previous drain.
    std::vector<CallBoxAudioEvent> drainAudioEvents();
    std::size_t pendingAudioEventCount() const noexcept { return pendingEvents_.size(); }

    // Sync state into HudSnapshot (callboxActive / callboxText).
    void applyToSnapshot(HudSnapshot& snapshot) const;

    // Build deterministic HUD layout anchored to anchors.hudCallbox.
    CallBoxLayout buildLayout(const HudConfig& config,
                              const HudScreenAnchors& anchors) const;

    // Console command helper ("callbox <next|prev|use|stop|on|off|equip|unequip|select <dino>>"
    // or "usecallbox [0|1|on|off]", VA 0x005EF5C8).
    bool executeCommand(std::string_view command,
                        HudScreenState* screens = nullptr,
                        std::string* outMessage = nullptr);

    void reset() noexcept;

    CallBoxPhase phase() const noexcept { return phase_; }
    bool isEquipped() const noexcept { return phase_ != CallBoxPhase::Inactive; }
    bool isCalling() const noexcept { return phase_ == CallBoxPhase::Calling; }
    double elapsedCallSec() const noexcept { return elapsedCallSec_; }
    std::size_t selectedIndex() const noexcept { return selectedIndex_; }
    const std::vector<CallBoxTarget>& targets() const noexcept { return targets_; }
    const CallBoxTarget* selectedTarget() const noexcept;

private:
    std::vector<CallBoxTarget> targets_;
    std::size_t selectedIndex_ = 0;
    CallBoxPhase phase_ = CallBoxPhase::Inactive;
    double callDurationSec_ = 4.0; // PLACEHOLDER: pending PrimalPrey.exe parity
    double elapsedCallSec_ = 0.0;
    std::vector<CallBoxAudioEvent> pendingEvents_;
};

} // namespace pp::hud
