#pragma once

#include "hud/hud_callbox.hpp"
#include "hud/hud_font.hpp"
#include "hud/hud_layout.hpp"
#include "hud/hud_optics.hpp"
#include "hud/hud_screens.hpp"

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pp::hud {

// Authentic HUD console cvar names cited from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
inline constexpr std::string_view kCvarClHud = "cl_hud";               // 0x005EECFC
inline constexpr std::string_view kCvarClAmmoString = "cl_ammostring"; // 0x005EED28
inline constexpr std::string_view kCvarClHudDepth = "cl_huddepth";     // 0x005EED4C
inline constexpr std::string_view kCvarClShowWind = "cl_showwind";     // 0x005EEE04
inline constexpr std::string_view kCvarClLgunImage = "cl_lgunimage";   // 0x005EEE24
inline constexpr std::string_view kCvarClFov = "cl_fov";               // 0x005EEE5C

// Remaining equipment use commands cited from PrimalPrey.exe strings_gameplay.txt:
inline constexpr std::string_view kCmdUseStasisMine = "usestasismine"; // 0x005EF5D4, 0x005FB1B4
inline constexpr std::string_view kCmdUseBait = "usebait";             // 0x005EF5E4, 0x005FB184

enum class EquipmentUseKind {
    StasisMine = 0, // SDEStasisMine (vt=0x005C1C78)
    Bait,           // SDEDinoBait   (vt=0x005C1B94)
};

const char* equipmentUseKindName(EquipmentUseKind kind) noexcept;

struct HudRuntimeStats {
    std::size_t updateCalls = 0;
    std::size_t mergedSpriteCount = 0;
    std::size_t mergedTextCount = 0;
    std::size_t drainedCallBoxEvents = 0;
    std::size_t drainedEquipmentEvents = 0;
    std::size_t consoleCommands = 0;
};

struct HudRuntimeInputs {
    bool showTsuKeyLegend = false;
    bool showGameInfoDialog = false;
    ScreenLayoutSlot dialogSlot = ScreenLayoutSlot::MissionDialog;
    HudDialogContent dialogContent{};
    float dialogElapsedSeconds = 0.0f;
};

struct HudFrameOutput {
    HudLayout baseLayout{};
    OpticsOverlayLayout opticsLayout{};
    CallBoxLayout callBoxLayout{};
    TsuKeyLegendLayout tsuKeyLegend{};
    HudPanelLayout dialogPanel{};
    bool hasDialogPanel = false;
    std::vector<CallBoxAudioEvent> callBoxAudioEvents;
    std::vector<EquipmentUseKind> equipmentUseEvents;
    std::vector<HudSpriteCommand> mergedSprites;
    std::vector<HudTextCommand> mergedTexts;
    float activeFovDeg = 65.0f;
    float hudDepth = 0.0f;
};

// Unified headless HUD runtime coordinator composing:
//   - HudConfig & HudSpriteCatalog (verify-1215/stx metadata)
//   - BitmapFontAtlas (large f_16 and small f_11 fonts)
//   - HudScreenState (screens.scr slot visibility & modal tracking)
//   - OpticsState (binoculars, night-vision, scope overlays & FOV)
//   - CallBoxState (SDECallBox target cycling, stand/call phases, audio events)
//   - TsuKeyLegendLayout & GameInfo dialog panels
class HudRuntime {
public:
    HudRuntime();

    // Scan STX texture metadata from `stxDir`, derive digit font metrics into
    // `largeFont_` and `config_.font`, and initialize default callbox targets.
    bool loadCatalog(const std::filesystem::path& stxDir,
                     std::vector<std::string>* errors = nullptr);

    // Advance HUD state by `dtSec` and produce a deterministic, layer-sorted
    // frame output ready for rendering or headless test inspection.
    HudFrameOutput update(const HudSnapshot& snapshot,
                          double dtSec,
                          const HudRuntimeInputs& inputs = {});

    // Unified HUD console command dispatcher handling:
    //   "hud <help|status|stats|cvars|audit|anchors|fonts|screens|optics|callbox|crosshair|radar|equipment|sprite <stem>|sprites [prefix]>"
    //   "layout s|h|sm <layer> [target]"     -> HudScreenState
    //   "[set] cl_hud <0|1|on|off>"
    //   "[set] cl_ammostring <0|1|on|off>"
    //   "[set] cl_showwind <0|1|on|off>"
    //   "[set] cl_lgunimage <0|1|on|off>"
    //   "[set] cl_huddepth <float>"
    //   "[set] cl_fov <deg>"
    //   "[set] tsu_key <0|1|on|off>"
    //   "setbinoc" / "setscope" / "setscopefov" / "usebinoculars" / "usenightvision" / "usethermal" / "loadscope" / "usescope" / "unusescope" / "cl_scopeindex" -> OpticsState
    //   "callbox <next|prev|use|stop|on|off>" / "usecallbox [0|1|on|off]" -> CallBoxState
    //   "usestasismine" / "usebait" -> queued EquipmentUseKind drained in update()
    bool executeConsoleCommand(std::string_view command, std::string* outMessage = nullptr);

    void setHudDepth(float depth) noexcept { clHudDepth_ = std::isfinite(depth) ? depth : 0.0f; }
    float hudDepth() const noexcept { return clHudDepth_; }

    void setShowTsuKeyLegend(bool show) noexcept { showTsuKeyLegend_ = show; }
    bool showTsuKeyLegend() const noexcept { return showTsuKeyLegend_; }

    void clearPendingEquipmentEvents() noexcept { pendingEquipmentEvents_.clear(); }

    std::string formatStatus() const;
    std::string formatHelp() const;
    std::string formatStats() const;
    std::string formatCvars() const;
    std::string formatAudit() const;
    std::string formatAnchors() const;
    std::string formatFonts() const;
    std::string formatScreens() const;
    std::string formatOptics() const;
    std::string formatCallBox() const;
    std::string formatCrosshair() const;
    std::string formatRadar() const;
    std::string formatEquipment() const;
    bool formatSpriteInfo(std::string_view stem, std::string& outMessage) const;
    std::string formatSprites(std::string_view prefix = {}) const;

    void reset();

    HudConfig& config() noexcept { return config_; }
    const HudConfig& config() const noexcept { return config_; }
    HudSpriteCatalog& catalog() noexcept { return catalog_; }
    const HudSpriteCatalog& catalog() const noexcept { return catalog_; }
    BitmapFontAtlas& largeFont() noexcept { return largeFont_; }
    const BitmapFontAtlas& largeFont() const noexcept { return largeFont_; }
    BitmapFontAtlas& smallFont() noexcept { return smallFont_; }
    const BitmapFontAtlas& smallFont() const noexcept { return smallFont_; }
    HudScreenState& screens() noexcept { return screens_; }
    const HudScreenState& screens() const noexcept { return screens_; }
    OpticsState& optics() noexcept { return optics_; }
    const OpticsState& optics() const noexcept { return optics_; }
    CallBoxState& callBox() noexcept { return callBox_; }
    const CallBoxState& callBox() const noexcept { return callBox_; }
    const HudRuntimeStats& stats() const noexcept { return stats_; }

private:
    HudConfig config_{};
    HudSpriteCatalog catalog_{};
    BitmapFontAtlas largeFont_;
    BitmapFontAtlas smallFont_;
    HudScreenState screens_{};
    OpticsState optics_{};
    CallBoxState callBox_{};
    std::vector<EquipmentUseKind> pendingEquipmentEvents_;
    float clHudDepth_ = 0.0f; // PLACEHOLDER: pending PrimalPrey.exe parity
    bool showTsuKeyLegend_ = false;
    HudRuntimeStats stats_{};
};

} // namespace pp::hud
