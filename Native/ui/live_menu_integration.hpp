#pragma once

#include "app/app_shell.hpp"
#include "app/game_state_router.hpp"
#include "app/input_controls.hpp"
#include "app/menu_nav.hpp"
#include "core/field_objectives.hpp"
#include "profile/profile_adapter.hpp"
#include "profile/sandbox_io.hpp"
#include "renderer/field_runtime.hpp"
#include "ui/career_flow.hpp"
#include "ui/dinopedia.hpp"
#include "ui/flow_trace.hpp"
#include "ui/menu_controller.hpp"
#include "ui/screen_models.hpp"
#include "ui/session_bridge.hpp"
#include "ui/store_assets.hpp"
#include "ui/trophy_room.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp::ui {

// ============================================================================
// Concrete 2D UI Draw-List Primitives (renderer-agnostic for D3D11/Win32 host)
// ============================================================================

struct UiColor {
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;
};

struct UiRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const noexcept {
        return w > 0.0f && h > 0.0f && px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

enum class UiPrimitiveKind : std::uint8_t {
    FilledRect = 0,
    StrokedRect = 1,
    Text = 2,
    SliderBar = 3,
    Badge = 4,
    ImageQuad = 5,
};

struct UiDrawPrimitive {
    UiPrimitiveKind kind = UiPrimitiveKind::FilledRect;
    UiRect rect{};
    UiColor color{};
    UiColor borderColor{};
    std::string text;
    std::string assetKey;
    std::string fontAlias; // Optional screens.scr font alias, e.g. "font:f_25", "font:f_info_14"
    float fontSize = 14.0f;
    float progress = 0.0f; // [0..1] for SliderBar / loading progress
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    bool centerHoriz = false;
    bool centerVert = false;
    bool focused = false;
    bool hovered = false;
    bool selected = false;
    bool disabled = false;
    std::string itemId;
    int itemIndex = -1;
};

struct UiHitRegion {
    UiRect rect{};
    std::string itemId;
    int itemIndex = -1;
    bool isSlider = false;
    bool enabled = true;
};

struct UiDrawList {
    float viewportW = 1280.0f;
    float viewportH = 720.0f;
    ScreenId screenId = ScreenId::MainMenu;
    pp::app::AppState appState = pp::app::AppState::MainMenu;
    bool pauseMenuOpen = false;
    bool settingsOpen = false;
    std::string title;
    std::string creditsBadge;
    std::string statusLine;
    std::string activeTooltip;
    std::vector<UiDrawPrimitive> primitives;
    std::vector<UiHitRegion> hitRegions;

    const UiHitRegion* hitTest(float x, float y) const noexcept;
    const UiHitRegion* findHitById(std::string_view id) const noexcept;
    std::size_t countKind(UiPrimitiveKind kind) const noexcept;
};

// Unified keyboard / mouse / gamepad navigation event for LiveMenuIntegration.
struct LiveMenuInputEvent {
    bool moveUp = false;
    bool moveDown = false;
    bool moveLeft = false;
    bool moveRight = false;
    bool confirm = false;
    bool cancel = false;
    bool pause = false;
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    bool hasMousePos = false;
    bool mouseClick = false;
    float sliderDelta = 0.0f; // Normalized delta for settings sliders

    static LiveMenuInputEvent fromMenuNavInput(const pp::app::MenuNavInput& nav) noexcept;
    static LiveMenuInputEvent fromRawFrameInput(const pp::app::RawFrameInput& raw,
                                                  const pp::app::ActionBindingTable& bindings,
                                                  float mouseX = 0.0f,
                                                  float mouseY = 0.0f,
                                                  bool hasMousePos = false,
                                                  bool mouseClick = false) noexcept;
};

struct LiveMenuStepResult {
    bool handled = false;
    bool stateChanged = false;
    bool launchedHunt = false;
    bool returnedToMenu = false;
    bool exitedApp = false;
    bool settingsApplied = false;
    std::string activatedId;
    std::string message;
};

// ============================================================================
// LiveMenuIntegration — unified bridge connecting MenuController, CareerFlow,
// TrophyRoom, Dinopedia, StoreAssets, ProfileAdapter, AppShell/GameStateRouter,
// and FieldRuntime.
// ============================================================================
class LiveMenuIntegration {
public:
    LiveMenuIntegration(const pp::profile::SandboxProfileStore& store,
                        const CareerCatalog& catalog,
                        const DinopediaCatalog* dinopedia = nullptr,
                        const StoreAssetReport* storeAssets = nullptr,
                        pp::app::AppShell* externalShell = nullptr,
                        bool enforceEpisodeGate = true);

    MenuController& menu() noexcept { return menu_; }
    const MenuController& menu() const noexcept { return menu_; }

    CareerFlow& flow() noexcept { return menu_.flow(); }
    const CareerFlow& flow() const noexcept { return menu_.flow(); }

    pp::app::AppShell& shell() noexcept { return *shell_; }
    const pp::app::AppShell& shell() const noexcept { return *shell_; }

    pp::app::GameStateRouter& router() noexcept { return shell_->router(); }
    const pp::app::GameStateRouter& router() const noexcept { return shell_->router(); }

    const pp::profile::SandboxProfileStore& store() const noexcept { return store_; }

    bool isPauseMenuOpen() const noexcept { return pauseMenuOpen_; }
    bool isSettingsOpen() const noexcept { return settingsOpen_; }
    // Options tabs (Clint, Dec 22): GRAPHICS / AUDIO / CONTROLS / KEYS keep the
    // crowded single-column Options list readable while keeping the authentic look.
    enum class SettingsTab : std::uint8_t { Graphics = 0, Audio = 1, Controls = 2, Keys = 3 };
    SettingsTab settingsTab() const noexcept { return settingsTab_; }
    void setSettingsTab(SettingsTab tab) {
        if (settingsTab_ != tab) {
            settingsTab_ = tab;
            syncNavigation(false);
        }
    }
    static int settingsTabForItem(std::string_view id) noexcept;
    enum class LoadoutTab : std::uint8_t { Weapons = 0, Equipment = 1 };
    LoadoutTab loadoutTab() const noexcept { return loadoutTab_; }
    void setLoadoutTab(LoadoutTab tab) {
        if (loadoutTab_ != tab) {
            loadoutTab_ = tab;
            syncNavigation(false);
        }
    }
    bool isInLiveHunt() const noexcept {
        return !pauseMenuOpen_ && !settingsOpen_ &&
               (menu_.currentScreen() == ScreenId::InHunt ||
                shell_->router().state() == pp::app::AppState::LiveHunt);
    }
    ScreenId currentScreen() const noexcept { return menu_.currentScreen(); }
    pp::app::AppState currentAppState() const noexcept { return shell_->router().state(); }

    int focusedIndex() const noexcept { return nav_.selectedIndex(); }
    int hoveredIndex() const noexcept { return hoveredIndex_; }
    const pp::app::MenuNavigator& navigator() const noexcept { return nav_; }

    const SettingsSnapshot& workingSettings() const noexcept { return workingSettings_; }
    SettingsSnapshot& workingSettingsMut() noexcept { return workingSettings_; }

    const std::optional<HuntLaunchDescriptor>& pendingLaunch() const noexcept {
        return pendingLaunch_;
    }
    const std::optional<pp::FieldRuntimeConfig>& lastFieldConfig() const noexcept {
        return lastFieldConfig_;
    }
    const std::optional<TrophyRoomInfoCard>& inspectedTrophy() const noexcept {
        return inspectedTrophy_;
    }
    const std::optional<DinopediaCard>& inspectedSpecies() const noexcept {
        return inspectedSpecies_;
    }

    void setFlowTrace(ScreenFlowTrace* trace) noexcept { menu_.setFlowTrace(trace); }

    // Synchronize GameStateRouter and MenuNavigator with current screen/overlay state.
    void syncNavigation(bool preserveFocus = false);

    // Direct screen/workflow helpers.
    bool openProfileSelect();
    bool createAndSelectProfile(std::string_view hunterName);
    bool selectProfile(std::string_view hunterName);
    bool openContractSelect();
    bool selectContract(std::string_view contractObjectName);
    int selectedEpisodeTab() const noexcept { return selectedEpisodeTab_; }
    bool setSelectedEpisodeTab(int episode);
    bool openLoadoutStore();
    bool openHuntBriefing();
    bool beginHuntLoad();
    bool setLoadProgress(float progress);
    bool finishHuntLoad();
    bool openPauseMenu();
    bool resumeHunt();
    bool openSettings();
    bool closeSettings(bool applyChanges);
    bool adjustFov(int deltaDegrees);
    bool cycleDisplayMode(int delta = 1);
    bool cycleResolution(int delta);
    bool cycleFpsCap(int delta = 1);
    void setNativeDesktopResolution(int width, int height) noexcept;
    bool adjustVolume(int deltaPercent);
    bool adjustSensitivity(int deltaPercent);
    bool toggleSetting(std::string_view settingKey);
    bool applyWorkingSettings();
    LiveMenuStepResult activateSettingsVisibleRow(int visibleRow, float sliderNormalized = -1.0f);
    void applySettingsToShell(const SettingsSnapshot& s) noexcept;
    std::uint64_t settingsApplyCount() const noexcept { return settingsApplyCount_; }
    std::uint64_t huntStartCount() const noexcept { return huntStartCount_; }
    bool openTrophyRoom();
    bool openDinopedia();
    bool openCredits();
    bool returnToMainMenu();

    // Safe read-only import of an external/real profile directory into the sandbox store.
    // Never writes to sourceDir.
    pp::profile::ImportProfileResult importProfileReadOnly(
        const std::filesystem::path& sourceDir,
        std::string_view destHunterName,
        bool importConfig = false,
        bool selectAfterImport = true);

    // Build a concrete pp::FieldRuntimeConfig from the current HuntLaunchDescriptor /
    // active contract, loadout, and settings snapshot.
    std::optional<pp::FieldRuntimeConfig> buildFieldRuntimeConfig(
        std::uint32_t fallbackSeed = 1337u) const;

    // Convenience helper wiring HuntLaunchDescriptor -> AppShell Loading/LiveHunt -> FieldRuntime.
    pp::FieldRuntime startFieldRuntimeHunt(
        const pp::ZoneWalkSampler& walkSampler,
        const pp::HuntSpawnResult* huntResult = nullptr,
        const pp::MissionSpec* missionSpec = nullptr,
        const pp::DinosaurScript* dinosaurs = nullptr,
        const std::vector<pp::FieldLoadedActor>* loadedActorsOverride = nullptr,
        const pp::ZoneWalkFrame* initialWalkFrame = nullptr);

    // Synthesize a TrophyRecord from a completed FieldRuntime's recorded takes
    // (preferring the heaviest taken target) or incapacitated actors.
    static std::optional<TrophyRecord> buildTrophyRecordFromFieldRuntime(
        const pp::FieldRuntime& runtime,
        std::string_view fallbackMapName = {});

    // Completes the active hunt using a live FieldRuntime's summary & status,
    // persists profile/trophies/episode marker strictly into the sandbox store,
    // and routes AppShell -> TrophySummary and MenuController -> PostHuntSummary.
    // When trophy is omitted on a succeeded hunt, one is synthesized automatically
    // via buildTrophyRecordFromFieldRuntime().
    LiveMenuStepResult completeHuntFromFieldRuntime(const pp::FieldRuntime& runtime,
                                                    std::optional<TrophyRecord> trophy = std::nullopt,
                                                    bool persistEpisodeMarker = true,
                                                    std::string_view episodeToken = "ABCDE");

    // Weapon in hand during the current hunt (lost on death). Set by the live host.
    void setWeaponUsedInHunt(std::string_view weaponId) { weaponUsedInHunt_ = std::string(weaponId); }
    const std::string& weaponUsedInHunt() const noexcept { return weaponUsedInHunt_; }

    // Process a single navigation event (keyboard, mouse, or gamepad) against
    // the active screen or overlay (PauseMenu / Settings).
    LiveMenuStepResult handleInput(const LiveMenuInputEvent& ev,
                                   float viewportW = 1280.0f,
                                   float viewportH = 720.0f);
    LiveMenuStepResult handleInputImpl(const LiveMenuInputEvent& ev,
                                   float viewportW = 1280.0f,
                                   float viewportH = 720.0f);

    // Activate a specific UI item id on the current screen or overlay.
    LiveMenuStepResult activateItem(std::string_view itemId);

    // Emit concrete 2D UI draw-list primitives for the active screen/overlay.
    UiDrawList buildDrawList(float viewportW = 1280.0f, float viewportH = 720.0f) const;

private:
    std::vector<pp::app::MenuNavItem> buildNavItemsForCurrentView() const;
    pp::app::ContractSelection makeContractSelection(const HuntLaunchDescriptor& desc) const;
    void syncRouterToScreen(ScreenId screen);
    std::string buildSettingsRowText(std::string_view id) const;
    std::string buildSettingsRowTooltip(std::string_view id) const;

    void emitChrome(UiDrawList& dl,
                    std::string_view headerTitle,
                    std::string_view backgroundAssetKey) const;
    void emitMainMenuPrimitives(UiDrawList& dl) const;
    void emitProfileSelectPrimitives(UiDrawList& dl) const;
    void emitContractSelectPrimitives(UiDrawList& dl) const;
    void emitLoadoutStorePrimitives(UiDrawList& dl) const;
    void emitHuntBriefingPrimitives(UiDrawList& dl) const;
    void emitLoadingPrimitives(UiDrawList& dl) const;
    void emitInHuntPrimitives(UiDrawList& dl) const;
    void emitPauseMenuPrimitives(UiDrawList& dl) const;
    void emitPostHuntSummaryPrimitives(UiDrawList& dl) const;
    void emitTrophyRoomPrimitives(UiDrawList& dl) const;
    void emitDinopediaPrimitives(UiDrawList& dl) const;
    void emitSettingsPrimitives(UiDrawList& dl) const;
    void emitCreditsPrimitives(UiDrawList& dl) const;
    bool isLoadoutRowOnActiveTab(std::string_view itemId) const noexcept;
    std::vector<ScreenRow> filterLoadoutRows(const std::vector<ScreenRow>& rows) const;

    pp::profile::SandboxProfileStore store_;
    const CareerCatalog& catalog_;
    const DinopediaCatalog* dinopedia_ = nullptr;
    MenuController menu_;
    std::unique_ptr<pp::app::AppShell> ownedShell_;
    pp::app::AppShell* shell_ = nullptr;
    pp::app::MenuNavigator nav_;

    bool pauseMenuOpen_ = false;
    bool settingsOpen_ = false;
    LoadoutTab loadoutTab_ = LoadoutTab::Weapons;
    SettingsTab settingsTab_ = SettingsTab::Graphics;
    int selectedEpisodeTab_ = 1;
    ScreenId settingsReturnScreen_ = ScreenId::MainMenu;
    bool settingsReturnToPause_ = false;
    int hoveredIndex_ = -1;
    SettingsSnapshot workingSettings_{};
    std::optional<HuntLaunchDescriptor> pendingLaunch_;
    std::optional<pp::FieldRuntimeConfig> lastFieldConfig_;
    std::optional<TrophyRoomInfoCard> inspectedTrophy_;
    std::optional<DinopediaCard> inspectedSpecies_;
    std::uint64_t settingsApplyCount_ = 0u;
    std::uint64_t huntStartCount_ = 0u;
    std::string lastStatus_;
    std::string weaponUsedInHunt_;
};

} // namespace pp::ui
