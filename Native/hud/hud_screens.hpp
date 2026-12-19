#pragma once

#include "hud/hud_layout.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Authentic screens.scr layout slots referenced in PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
// - HudWeapon:             "layout h/s hudweapon screens.scr:hudweapon"            (0x005F1030, 0x005F10E4)
// - HudCallbox:            "layout s/h hudcallbox screens.scr:hudcallbox"          (0x005F18E4, 0x005F1A00)
// - HudTime:               "layout h/s hud screens.scr:hudtime"                    (0x005F5418, 0x005F563C, 0x005F6098)
// - BinocInfoHiRes:        "layout s binocinfo screens.scr:hiresbinoc"             (0x005F16B8)
// - BinocInfoLowRes:       "layout s binocinfo screens.scr:lowresbinoc"            (0x005F16E4)
// - MissionDialog:         "layout s/h gameinfo screens.scr:missiondialog"         (0x005F14E0, 0x005F150C)
// - MissionStartDialog:    "gameinfo screens.scr:missionstartdialog"               (0x005F5EE4)
// - MissionCompleteDialog: "layout s gameinfo screens.scr:missioncompletedialog"   (0x005F543C)
// - WinDialog:             "layout s gameinfo screens.scr:windialog"               (0x005F1250, 0x005FC414)
// - TrophyDialog:          "layout s/h gameinfo screens.scr:trophydialog"          (0x005F108C, 0x005F10B8)
// - DescribeDino:          "layout s/h gameinfo screens.scr:describedino"          (0x005FB014, 0x005FB040, 0x005FB06C, 0x005FB3F8)
// - PrizeDialog:           "gameinfo screens.scr:prizedialog"                      (0x005F5EA0, TrophyRoomMapBehavior::vtable[3] 0x00479A31)
// - ItemUsedDialog:        "screens.scr:itemuseddialog"                            (0x005F21C0, SDEStasisMine::vtable[13] 0x00442D12, 5000 ms)
// - OutOfBounds:           "screens.scr:outofbounds"                               (0x005FB3A0, SPlayer::vtable[26] 0x004B6BD5, 5000 ms)
enum class ScreenLayoutSlot {
    HudWeapon = 0,
    HudCallbox,
    HudTime,
    BinocInfoHiRes,
    BinocInfoLowRes,
    MissionDialog,
    MissionStartDialog,
    MissionCompleteDialog,
    WinDialog,
    TrophyDialog,
    DescribeDino,
    PrizeDialog,
    ItemUsedDialog,
    OutOfBounds,
};

// Shared toast dialog duration in ms (push 0x1388) used by both:
// - SDEStasisMine::vtable[13] (0x00442D0D -> 0x473694, "screens.scr:itemuseddialog")
// - SPlayer::vtable[26]       (0x004B6BD0 -> 0x473694, "screens.scr:outofbounds")
inline constexpr std::uint32_t kHudToastDefaultDurationMs = 5000u;

// Disassembly-grounded SPlayer::vtable[26] (0x004B6AED..0x004B6C39, vt=0x005C43A0)
// collision bitmask flags & out-of-bounds HUD toast guard:
// - 0x0010 -> "Collided with static actor"   (0x005FB338)
// - 0x0002 -> "Collided with a tree pixel"   (0x005FB354)
// - 0x0001 -> "Collided with a tree"         (0x005FB370)
// - 0x0100 -> "Collided with terrain"        (0x005FB388); if byte [collision+0x8D] != 0
//             and !outOfBoundsActive, displays "screens.scr:outofbounds" (0x005FB3A0)
//             for 5000 ms (0x1388).
// - 0x0400 -> "Collided with water"          (0x005FB3B8)
// - 0x0020 -> "Collided with another actor"  (0x005FB3CC)
inline constexpr std::uint32_t kPlayerCollisionStaticActor = 0x0010u;
inline constexpr std::uint32_t kPlayerCollisionTreePixel   = 0x0002u;
inline constexpr std::uint32_t kPlayerCollisionTree        = 0x0001u;
inline constexpr std::uint32_t kPlayerCollisionTerrain     = 0x0100u;
inline constexpr std::uint32_t kPlayerCollisionWater       = 0x0400u;
inline constexpr std::uint32_t kPlayerCollisionOtherActor  = 0x0020u;
inline constexpr std::size_t kPlayerCollisionOutOfBoundsOffset = 0x8Du;

struct PlayerCollisionToastPlan {
    std::uint32_t matchedFlag = 0;
    const char* debugLabel = nullptr;
    bool showOutOfBoundsToast = false;
    const char* toastTarget = nullptr;
    std::uint32_t toastDurationMs = 0;
};

PlayerCollisionToastPlan planPlayerCollisionToast(std::uint32_t collisionFlags,
                                                  bool terrainOutOfBounds,
                                                  bool outOfBoundsActive) noexcept;

struct ScreenSlotDescriptor {
    ScreenLayoutSlot slot = ScreenLayoutSlot::HudWeapon;
    const char* layer = "";
    const char* target = "";
};

ScreenSlotDescriptor screenSlotDescriptor(ScreenLayoutSlot slot) noexcept;
const char* screenSlotLayer(ScreenLayoutSlot slot) noexcept;
const char* screenSlotTarget(ScreenLayoutSlot slot) noexcept;
std::optional<ScreenLayoutSlot> findScreenSlot(std::string_view layer,
                                               std::string_view target) noexcept;

enum class ScreenCommandOp {
    Show = 0,
    Hide,
    ShowModal, // "layout sm ..." (e.g. VA 0x005F7888)
};

struct ScreenLayoutCommand {
    ScreenCommandOp op = ScreenCommandOp::Show;
    std::string layer;
    std::string target;
    std::string raw;
};

// Format an engine-style console command, e.g. "layout s gameinfo screens.scr:missiondialog".
std::string formatLayoutCommand(ScreenCommandOp op, ScreenLayoutSlot slot);

// Parse "layout s <layer> <target>", "layout h <layer> [target]", or "layout sm <layer> <target>".
bool parseLayoutCommand(std::string_view command, ScreenLayoutCommand& out);

// Tracks active screens.scr layouts per engine layer (hudweapon, hudcallbox,
// hud, binocinfo, gameinfo), enforcing single active slot per layer.
class HudScreenState {
public:
    explicit HudScreenState(std::size_t maxLogEntries = 64) noexcept
        : maxLogEntries_(maxLogEntries) {}

    void show(ScreenLayoutSlot slot, bool modal = false);
    void hide(ScreenLayoutSlot slot);
    void hideLayer(std::string_view layer);
    void setBinocVisible(bool visible, float viewportW);

    bool executeCommand(std::string_view command, std::string* outMessage = nullptr);

    bool isVisible(ScreenLayoutSlot slot) const noexcept;
    std::optional<ScreenLayoutSlot> activeInLayer(std::string_view layer) const noexcept;
    bool hasModalDialog() const noexcept;

    void reset() noexcept;

    const std::vector<ScreenLayoutCommand>& commandLog() const noexcept { return log_; }
    void clearCommandLog() noexcept { log_.clear(); }

private:
    void recordCommand(ScreenCommandOp op, const std::string& layer, const std::string& target);

    std::map<std::string, ScreenLayoutSlot> activeByLayer_;
    std::map<std::string, bool> modalByLayer_;
    std::vector<ScreenLayoutCommand> log_;
    std::size_t maxLogEntries_ = 64;
};

// Word-wrap text into lines that fit within maxWidthPixels using BitmapFontMetrics.
std::vector<std::string> wrapHudText(std::string_view text,
                                     const BitmapFontMetrics& font,
                                     float maxWidthPixels,
                                     float scale = 1.0f);

struct HudDialogContent {
    std::string title;
    std::vector<std::string> bodyLines;
    std::string footerHint;
    bool showStats = false;
    float elapsedSeconds = 0.0f;
    float trophyWeightKg = 0.0f;
    int missionScore = 0;
    BitmapFontMetrics font{};
};

struct HudPanelLayout {
    ScreenLayoutSlot slot = ScreenLayoutSlot::MissionDialog;
    HudRect bounds{};
    std::vector<HudSpriteCommand> sprites;
    std::vector<HudTextCommand> texts;
};

// Build a deterministic centered gameinfo dialog panel (mission, win, trophy, describe dino).
// Exact pixel sizing/padding are provisional until screens.scr is extracted.
HudPanelLayout buildGameInfoPanel(float viewportW,
                                  float viewportH,
                                  ScreenLayoutSlot slot,
                                  const HudDialogContent& content);

// Grounded in STX asset 0191-tsu_key.stx and PrimalPrey.exe VA 0x005F2534
// ("TSUBlips-tsu_blip_dino--24-0").
inline constexpr const char* kTsuKeySpriteStem = "tsu_key";
inline constexpr int kTsuBlipNominalSizePx = 24;

struct TsuKeyLegendConfig {
    float x = 16.0f;
    float y = 180.0f;
    float width = 164.0f;   // PLACEHOLDER: pending PrimalPrey.exe parity
    float rowHeight = 20.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    float iconSize = 14.0f;  // PLACEHOLDER: pending PrimalPrey.exe parity
    BitmapFontMetrics font{};
};

struct TsuKeyLegendLayout {
    HudRect bounds{};
    std::vector<HudSpriteCommand> sprites;
    std::vector<HudTextCommand> texts;
};

TsuKeyLegendLayout computeTsuKeyLegend(const TsuKeyLegendConfig& config);

// Deterministically sort HUD sprite commands back-to-front by layer (stable).
void sortHudSpritesByLayer(std::vector<HudSpriteCommand>& sprites);

} // namespace pp::hud
