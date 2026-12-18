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
};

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

    bool executeCommand(std::string_view command);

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
