#pragma once

// Single IGameLoopHooks adapter for W3 (menus, career/trophy UI, sandbox saves).
//
// Integration contract for W1 (Native/main.cpp):
//   pp::ui::MenusSavesGameLoopHook menusHook(liveMenuIntegration);
//   stepper.hooks().menusSaves = &menusHook;
//
// Responsibilities:
//   - Drains queued keyboard/mouse/gamepad LiveMenuInputEvents in onBeforeStep().
//   - Drives ctx.phase / ctx.paused from LiveMenuIntegration state and clears
//     FieldTickInput whenever the game is not actively in LiveHunt so menu keys
//     cannot move or fire in the background.
//   - Captures HuntLaunchDescriptor + FieldRuntimeConfig when the player enters
//     Loading so W1 can create/swap the live FieldRuntime and call markHuntStarted().
//   - Detects mission completion in onAfterStep() and persists trophies, credits,
//     and episode progress strictly into the sandbox store, routing to PostHuntSummary.
//   - Rebuilds the renderer-agnostic UiDrawList in onRenderOverlay() whenever not in
//     LiveHunt, forwards it to an optional DrawListCallback, and on Win64 D3D11
//     automatically renders it onto ctx.backBufferRtv via MenuD3D11Rasterizer
//     (disable with setAutoRenderD3D11(false) if the host renders externally).

#include "renderer/game_loop.hpp"
#include "ui/live_menu_integration.hpp"
#include "ui/menu_d3d11_rasterizer.hpp"

#include <chrono>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace pp::ui {

class MenusSavesGameLoopHook final : public pp::IGameLoopHooks {
public:
    using DrawListCallback =
        std::function<void(const UiDrawList&, const pp::GameLoopFrameContext&)>;
    using HuntLaunchCallback =
        std::function<void(const HuntLaunchDescriptor&, const pp::FieldRuntimeConfig&)>;
    using HuntCompleteCallback =
        std::function<void(const LiveMenuStepResult&, const pp::GameLoopFrameContext&)>;
    using SettingsAppliedCallback =
        std::function<void(const SettingsSnapshot&, const pp::GameLoopFrameContext&)>;

    // Owning mode for drop-in host usage (e.g. Native/main.cpp):
    //   pp::ui::MenusSavesGameLoopHook menusHook;
    //   menusHook.setCatalog(realCatalog);
    //   stepper.hooks().menusSaves = &menusHook;
    MenusSavesGameLoopHook() noexcept = default;

    // Non-owning mode wrapping a caller-managed LiveMenuIntegration.
    explicit MenusSavesGameLoopHook(LiveMenuIntegration& integration) noexcept
        : integration_(&integration) {}

    ~MenusSavesGameLoopHook() override { onShutdown(); }

    MenusSavesGameLoopHook(const MenusSavesGameLoopHook&) = delete;
    MenusSavesGameLoopHook& operator=(const MenusSavesGameLoopHook&) = delete;

    // Optional caller-supplied sandbox directory (owning mode only).
    // If empty, a unique directory under std::filesystem::temp_directory_path()
    // is created in onInit() and cleaned up in onShutdown().
    void setSandboxDirectory(std::filesystem::path dir) {
        customSandboxDir_ = std::move(dir);
    }

    // Optional caller-supplied career catalog (owning mode only; call before onInit()).
    // When unset, makeDefaultSyntheticCatalog() is used so drop-in host smoke runs
    // and standalone menu boots always have a valid playable contract.
    void setCatalog(CareerCatalog catalog) {
        customCatalog_ = std::move(catalog);
        hasCustomCatalog_ = true;
    }

    // Optional caller-supplied Dinopedia catalog (owning mode only; call before onInit()).
    void setDinopedia(DinopediaCatalog dinopedia) {
        customDinopedia_ = std::move(dinopedia);
        hasCustomDinopedia_ = true;
    }

    static CareerCatalog makeDefaultSyntheticCatalog() {
        pp::MissionScript ms{};
        pp::MissionSpec m{};
        m.objectName = "Hunt_TRex_01";
        m.displayName = "Tyrannosaur Hunt";
        m.mapName = "cretaceous13.zon";
        m.missionRank = 1;
        m.resolvedFields["episode"] = "1";
        m.resolvedFields["pay"] = "5000";
        m.resolvedFields["name"] = "Tyrannosaur Hunt";
        ms.missions.push_back(std::move(m));

        pp::ProjectileScript ps{};
        {
            pp::ProjectileSpec w1{};
            w1.id = "TrankProj";
            w1.ui.hasUiMetadata = true;
            w1.ui.displayName = "Tranquilizer Dart";
            w1.ui.description = "Standard tranquilizer dart rifle.";
            w1.ui.price = 0;
            w1.ui.baseEpisode = 1;
            w1.ui.subEpisode = 1;
            ps.projectiles.push_back(std::move(w1));

            pp::ProjectileSpec w2{};
            w2.id = "HeavyRifle";
            w2.ui.hasUiMetadata = true;
            w2.ui.displayName = "Heavy Rifle";
            w2.ui.description = "High-caliber hunting rifle.";
            w2.ui.price = 250;
            w2.ui.baseEpisode = 1;
            w2.ui.subEpisode = 1;
            ps.projectiles.push_back(std::move(w2));
        }
        pp::EquipmentScript es{};
        {
            pp::EquipmentSpec e1{};
            e1.id = "CoverScent";
            e1.ui.displayName = "Cover Scent";
            e1.ui.description = "Masks hunter scent.";
            e1.ui.price = 0;
            e1.ui.baseEpisode = 1;
            e1.ui.subEpisode = 1;
            es.items.push_back(std::move(e1));

            pp::EquipmentSpec e2{};
            e2.id = "DinoCall";
            e2.ui.displayName = "Dino Call";
            e2.ui.description = "Attracts nearby dinosaurs.";
            e2.ui.price = 150;
            e2.ui.baseEpisode = 1;
            e2.ui.subEpisode = 1;
            es.items.push_back(std::move(e2));
        }
        return CareerCatalog::build(ms, ps, es, nullptr);
    }

    LiveMenuIntegration& integration() noexcept { return *integration_; }
    const LiveMenuIntegration& integration() const noexcept { return *integration_; }
    // Convenience aliases matching the host contract in Native/main.cpp.
    LiveMenuIntegration* menu() noexcept { return integration_; }
    const LiveMenuIntegration* menu() const noexcept { return integration_; }
    ScreenId currentScreen() const noexcept {
        return integration_ ? integration_->currentScreen() : ScreenId::MainMenu;
    }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::filesystem::path& sandboxDir() const noexcept { return ownedSandboxDir_; }

    // When true (e.g. bare --headless-frames starting directly in Playing),
    // do not force Menu phase or draw un-entered menu chrome over an active Playing frame.
    void setSuppressMenuWhenDirectPlay(bool suppress) noexcept {
        suppressMenuWhenDirectPlay_ = suppress;
    }
    bool suppressMenuWhenDirectPlay() const noexcept { return suppressMenuWhenDirectPlay_; }

    // Explicit host-driven phase sync (e.g. XInput Start or Escape pause/resume).
    void syncPhaseToMenu(pp::GameLoopPhase phase) {
        if (!integration_ || integration_->isSettingsOpen()) {
            return;
        }
        if (phase == pp::GameLoopPhase::Paused) {
            if (!integration_->isPauseMenuOpen()) {
                if (integration_->currentScreen() == ScreenId::InHunt) {
                    directPlayPaused_ = false;
                    (void)integration_->openPauseMenu();
                } else if (suppressMenuWhenDirectPlay_) {
                    directPlayPaused_ = true;
                }
            }
        } else if (phase == pp::GameLoopPhase::Playing) {
            directPlayPaused_ = false;
            if (integration_->isPauseMenuOpen()) {
                (void)integration_->resumeHunt();
            }
            if (isDirectPlaySuppressed(phase)) {
                desiredPhase_ = pp::GameLoopPhase::Playing;
                lastEmittedPhase_ = pp::GameLoopPhase::Playing;
                return;
            }
        } else {
            directPlayPaused_ = false;
        }
        desiredPhase_ = computeDesiredPhase();
        lastEmittedPhase_ = desiredPhase_;
    }

    // Input queueing (called by W5/Win32 host before runFrame).
    void enqueueInput(const LiveMenuInputEvent& ev) { pendingInputs_.push_back(ev); }

    void enqueueMenuNav(const pp::app::MenuNavInput& nav) {
        enqueueInput(LiveMenuInputEvent::fromMenuNavInput(nav));
    }

    void enqueueRawFrameInput(const pp::app::RawFrameInput& raw,
                              const pp::app::ActionBindingTable& bindings,
                              float mouseX = 0.0f,
                              float mouseY = 0.0f,
                              bool hasMousePos = false,
                              bool mouseClick = false) {
        const LiveMenuInputEvent cur = LiveMenuInputEvent::fromRawFrameInput(
            raw, bindings, mouseX, mouseY, hasMousePos, mouseClick);
        LiveMenuInputEvent ev{};
        // Edge-trigger digital/stick actions so polling RawFrameInput at 60 Hz
        // does not spam confirm/pause/navigation across multiple screens while held.
        ev.moveUp = cur.moveUp && !prevRawNav_.moveUp;
        ev.moveDown = cur.moveDown && !prevRawNav_.moveDown;
        ev.moveLeft = cur.moveLeft && !prevRawNav_.moveLeft;
        ev.moveRight = cur.moveRight && !prevRawNav_.moveRight;
        ev.confirm = cur.confirm && !prevRawNav_.confirm;
        ev.cancel = cur.cancel && !prevRawNav_.cancel;
        ev.pause = cur.pause && !prevRawNav_.pause;
        ev.mouseX = cur.mouseX;
        ev.mouseY = cur.mouseY;
        ev.mouseClick = cur.mouseClick && !prevRawNav_.mouseClick;
        const bool mouseMoved =
            cur.hasMousePos &&
            (!prevRawNav_.hasMousePos || cur.mouseX != prevRawNav_.mouseX ||
             cur.mouseY != prevRawNav_.mouseY);
        ev.hasMousePos = cur.hasMousePos && (mouseMoved || ev.mouseClick);
        ev.sliderDelta = cur.sliderDelta;

        prevRawNav_.moveUp = cur.moveUp;
        prevRawNav_.moveDown = cur.moveDown;
        prevRawNav_.moveLeft = cur.moveLeft;
        prevRawNav_.moveRight = cur.moveRight;
        prevRawNav_.confirm = cur.confirm;
        prevRawNav_.cancel = cur.cancel;
        prevRawNav_.pause = cur.pause;
        prevRawNav_.hasMousePos = cur.hasMousePos;
        prevRawNav_.mouseX = cur.mouseX;
        prevRawNav_.mouseY = cur.mouseY;
        prevRawNav_.mouseClick = cur.mouseClick;

        if (ev.moveUp || ev.moveDown || ev.moveLeft || ev.moveRight || ev.confirm ||
            ev.cancel || ev.pause || ev.hasMousePos || ev.mouseClick ||
            ev.sliderDelta != 0.0f) {
            pendingInputs_.push_back(ev);
        }
    }

    void enqueuePauseToggle() {
        LiveMenuInputEvent ev{};
        ev.pause = true;
        pendingInputs_.push_back(ev);
    }

    // Optional host callbacks.
    void setDrawListCallback(DrawListCallback cb) { onDrawList_ = std::move(cb); }
    void setHuntLaunchCallback(HuntLaunchCallback cb) { onHuntLaunch_ = std::move(cb); }
    void setHuntCompleteCallback(HuntCompleteCallback cb) { onHuntComplete_ = std::move(cb); }
    void setSettingsAppliedCallback(SettingsAppliedCallback cb) { onSettingsApplied_ = std::move(cb); }
    // When false, onAfterStep() will not auto-call completeHuntFromFieldRuntime()
    // without a TrophyRecord, allowing hosts (e.g. Native/main.cpp) to call
    // completeHuntFromFieldRuntime(fieldRuntime, buildHuntTrophyRecord(...)) once.
    void setAutoCompleteHunt(bool enabled) noexcept { autoCompleteHunt_ = enabled; }
    bool autoCompleteHunt() const noexcept { return autoCompleteHunt_; }
    void setAutoRenderD3D11(bool enabled) noexcept { autoRenderD3D11_ = enabled; }
    bool autoRenderD3D11() const noexcept { return autoRenderD3D11_; }
    void setInterfaceRoot(std::filesystem::path root) {
#if defined(_WIN32) && defined(_WIN64)
        menuRasterizer_.setInterfaceRoot(std::move(root));
#else
        (void)root;
#endif
    }
    bool hasAuthenticAssets() const noexcept {
#if defined(_WIN32) && defined(_WIN64)
        return menuRasterizer_.hasAuthenticAssets();
#else
        return false;
#endif
    }
    bool isRasterizerInitialized() const noexcept {
#if defined(_WIN32) && defined(_WIN64)
        return menuRasterizer_.isInitialized();
#else
        return false;
#endif
    }
    std::size_t lastRasterDrawCallCount() const noexcept { return lastRasterDrawCallCount_; }
    std::uint64_t rasterFramesSubmitted() const noexcept { return rasterFramesSubmitted_; }
    // Host-contract aliases matching Native/main.cpp diagnostics.
    std::size_t lastPrimitiveCount() const noexcept { return lastDrawList_.primitives.size(); }
    std::uint64_t menuDrawsSubmitted() const noexcept { return rasterFramesSubmitted_; }
    const std::string& lastRasterError() const noexcept { return lastRasterError_; }
#if defined(_WIN32) && defined(_WIN64)
    MenuD3D11Rasterizer& menuRasterizer() noexcept { return menuRasterizer_; }
    const MenuD3D11Rasterizer& menuRasterizer() const noexcept { return menuRasterizer_; }
#endif

    // Active loadout helpers for W1 (Native/main.cpp) so the chosen weapon carries
    // straight into the live FieldRuntime / weapon model / HUD.
    std::string activeWeaponId() const {
        if (pendingLaunchDescriptor_.has_value() && !pendingLaunchDescriptor_->weaponId.empty()) {
            return pendingLaunchDescriptor_->weaponId;
        }
        if (!integration_) {
            return {};
        }
        if (const auto& p = integration_->flow().activeProfile(); p.has_value()) {
            if (!p->equippedWeaponId.empty()) {
                return p->equippedWeaponId;
            }
            if (!p->equippedWeaponIds.empty()) {
                return p->equippedWeaponIds.front();
            }
        }
        return {};
    }

    std::vector<std::string> equippedWeaponIds() const {
        if (pendingLaunchDescriptor_.has_value() &&
            !pendingLaunchDescriptor_->equippedWeaponIds.empty()) {
            return pendingLaunchDescriptor_->equippedWeaponIds;
        }
        if (!integration_) {
            return {};
        }
        if (const auto& p = integration_->flow().activeProfile(); p.has_value()) {
            return p->equippedWeaponIds;
        }
        return {};
    }

    std::vector<std::string> equippedEquipmentIds() const {
        if (pendingLaunchDescriptor_.has_value() &&
            !pendingLaunchDescriptor_->equippedEquipmentIds.empty()) {
            return pendingLaunchDescriptor_->equippedEquipmentIds;
        }
        if (!integration_) {
            return {};
        }
        if (const auto& p = integration_->flow().activeProfile(); p.has_value()) {
            return std::vector<std::string>(p->equippedEquipmentIds.begin(),
                                            p->equippedEquipmentIds.end());
        }
        return {};
    }

    // Launch handoff helpers for W1 (Native/main.cpp).
    bool hasPendingHuntLaunch() const noexcept { return huntLaunchRequested_; }

    std::optional<std::pair<HuntLaunchDescriptor, pp::FieldRuntimeConfig>>
    consumePendingHuntLaunch() {
        if (!huntLaunchRequested_ || !integration_) {
            return std::nullopt;
        }
        huntLaunchRequested_ = false;
        if (!pendingLaunchDescriptor_.has_value()) {
            pendingLaunchDescriptor_ = integration_->pendingLaunch();
        }
        if (!pendingLaunchDescriptor_.has_value()) {
            pendingLaunchDescriptor_ = integration_->menu().buildLaunchDescriptor();
        }
        if (!pendingLaunchDescriptor_.has_value()) {
            pendingFieldConfig_.reset();
            return std::nullopt;
        }
        pp::FieldRuntimeConfig cfg = pendingFieldConfig_.has_value()
                                         ? *pendingFieldConfig_
                                         : integration_->buildFieldRuntimeConfig().value_or(
                                               pp::FieldRuntimeConfig{});
        auto result = std::make_pair(*pendingLaunchDescriptor_, cfg);
        pendingLaunchDescriptor_.reset();
        pendingFieldConfig_.reset();
        return result;
    }

    // Called by W1 after constructing/swapping the live FieldRuntime for a hunt.
    void markHuntStarted() {
        activeHuntCompleted_ = false;
        huntLaunchRequested_ = false;
        pendingLaunchDescriptor_.reset();
        pendingFieldConfig_.reset();
        if (!integration_) {
            return;
        }
        if (integration_->currentScreen() == ScreenId::Loading) {
            integration_->finishHuntLoad();
        }
        lastHuntStartCount_ = integration_->huntStartCount();
        desiredPhase_ = computeDesiredPhase();
        lastEmittedPhase_ = desiredPhase_;
    }

    // Latest renderer-agnostic UI draw list (valid when hasDrawList() is true).
    bool hasDrawList() const noexcept { return hasDrawList_; }
    const UiDrawList& lastDrawList() const noexcept { return lastDrawList_; }

    // Phase and diagnostics for W1 (e.g. stepper.setPhase(hook.desiredPhase())).
    // Computed live when attached so direct menu()->... calls (such as host-driven
    // completeHuntFromFieldRuntime()) are reflected immediately before the next step.
    pp::GameLoopPhase desiredPhase() const noexcept {
        if (!integration_) {
            return desiredPhase_;
        }
        if (!directPlayPaused_ && isDirectPlaySuppressed(lastEmittedPhase_)) {
            return pp::GameLoopPhase::Playing;
        }
        return computeDesiredPhase();
    }
    bool isInitialized() const noexcept { return initialized_; }
    std::uint32_t viewportWidth() const noexcept { return viewportWidth_; }
    std::uint32_t viewportHeight() const noexcept { return viewportHeight_; }
    std::uint64_t overlayBuildCount() const noexcept { return overlayBuildCount_; }
    std::uint64_t inputEventsProcessed() const noexcept { return inputEventsProcessed_; }

    // IGameLoopHooks implementation.
    bool onInit(const pp::GameLoopFrameContext& ctx) override {
        lastError_.clear();
        if (ctx.viewportWidth > 0u) {
            viewportWidth_ = ctx.viewportWidth;
        }
        if (ctx.viewportHeight > 0u) {
            viewportHeight_ = ctx.viewportHeight;
        }
        if (!integration_) {
            try {
                if (!customSandboxDir_.empty()) {
                    ownedSandboxDir_ = customSandboxDir_;
                    ownsTempSandbox_ = false;
                } else {
                    const auto stamp =
                        std::chrono::steady_clock::now().time_since_epoch().count();
                    ownedSandboxDir_ = std::filesystem::temp_directory_path() /
                                       ("pp_native_menus_sandbox_" + std::to_string(stamp));
                    ownsTempSandbox_ = true;
                }
                const pp::profile::SandboxRoot root =
                    pp::profile::SandboxRoot::fromPath(ownedSandboxDir_);
                std::filesystem::create_directories(root.path());
                ownedStore_ = std::make_unique<pp::profile::SandboxProfileStore>(root);
                ownedCatalog_ = hasCustomCatalog_
                                    ? customCatalog_
                                    : makeDefaultSyntheticCatalog();
                if (hasCustomDinopedia_) {
                    ownedDinopedia_ = customDinopedia_;
                }
                ownedIntegration_ = std::make_unique<LiveMenuIntegration>(
                    *ownedStore_,
                    ownedCatalog_,
                    hasCustomDinopedia_ ? &ownedDinopedia_ : nullptr,
                    nullptr,
                    nullptr,
                    false);
                integration_ = ownedIntegration_.get();
            } catch (const std::exception& e) {
                lastError_ = e.what();
                ownedIntegration_.reset();
                ownedStore_.reset();
                if (ownsTempSandbox_ && !ownedSandboxDir_.empty()) {
                    std::error_code ec;
                    std::filesystem::remove_all(ownedSandboxDir_, ec);
                }
                ownedSandboxDir_.clear();
                ownsTempSandbox_ = false;
                initialized_ = false;
                return false;
            }
        }
        initialized_ = true;
        activeHuntCompleted_ = false;
        huntLaunchRequested_ = false;
        pendingInputs_.clear();
        prevRawNav_ = RawNavState{};
        integration_->syncNavigation();
        lastObservedScreen_ = integration_->currentScreen();
        desiredPhase_ = computeDesiredPhase();
        lastEmittedPhase_ = desiredPhase_;
        pauseOpenedByInput_ = false;
        directPlayPaused_ = false;
        hasDrawList_ = false;
        lastDrawList_ = UiDrawList{};
        rasterizerInitAttempted_ = false;
        lastRasterDrawCallCount_ = 0u;
        rasterFramesSubmitted_ = 0u;
        lastRasterError_.clear();
        lastSettingsApplyCount_ = integration_->settingsApplyCount();
        lastHuntStartCount_ = integration_->huntStartCount();
#if defined(_WIN32) && defined(_WIN64)
        if (autoRenderD3D11_ && ctx.d3dDevice != nullptr) {
            rasterizerInitAttempted_ = true;
            const HRESULT hr = menuRasterizer_.initialize(
                static_cast<ID3D11Device*>(ctx.d3dDevice));
            if (FAILED(hr)) {
                lastRasterError_ = menuRasterizer_.lastError();
            }
        }
#endif
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (width == 0u || height == 0u) {
            return;
        }
        viewportWidth_ = width;
        viewportHeight_ = height;
        if (hasDrawList_ && integration_ && !integration_->isInLiveHunt()) {
            lastDrawList_ = integration_->buildDrawList(
                static_cast<float>(viewportWidth_), static_cast<float>(viewportHeight_));
        }
    }

    void onBeforeStep(pp::GameLoopFrameContext& ctx, pp::FieldTickInput& input) override {
        if (!integration_) {
            return;
        }
        if (ctx.viewportWidth > 0u) {
            viewportWidth_ = ctx.viewportWidth;
        }
        if (ctx.viewportHeight > 0u) {
            viewportHeight_ = ctx.viewportHeight;
        }

        const ScreenId prevScreen = lastObservedScreen_;
        const pp::GameLoopPhase incomingPhase = ctx.phase;
        bool inputChangedScreenOrOverlay = false;
        const float vw = static_cast<float>(viewportWidth_);
        const float vh = static_cast<float>(viewportHeight_);

        while (!pendingInputs_.empty()) {
            const LiveMenuInputEvent ev = pendingInputs_.front();
            pendingInputs_.pop_front();
            ++inputEventsProcessed_;

            const ScreenId beforeScreen = integration_->currentScreen();
            const bool beforePause = integration_->isPauseMenuOpen();
            const bool beforeSettings = integration_->isSettingsOpen();
            const LiveMenuStepResult res = integration_->handleInput(ev, vw, vh);
            const ScreenId afterScreen = integration_->currentScreen();
            if (afterScreen != beforeScreen ||
                integration_->isPauseMenuOpen() != beforePause ||
                integration_->isSettingsOpen() != beforeSettings) {
                inputChangedScreenOrOverlay = true;
                if (!beforePause && integration_->isPauseMenuOpen()) {
                    pauseOpenedByInput_ = true;
                } else if (!integration_->isPauseMenuOpen()) {
                    pauseOpenedByInput_ = false;
                }
            }

            if (res.launchedHunt ||
                (afterScreen == ScreenId::Loading && beforeScreen != ScreenId::Loading)) {
                captureLaunchRequest();
            }
            if (beforeScreen == ScreenId::Loading &&
                afterScreen != ScreenId::Loading &&
                afterScreen != ScreenId::InHunt) {
                clearPendingLaunchRequest();
            }
            if (afterScreen == ScreenId::InHunt && beforeScreen != ScreenId::InHunt) {
                activeHuntCompleted_ = false;
            }
            if (res.exitedApp) {
                break;
            }
        }

        // Also catch direct LiveMenuIntegration::beginHuntLoad() / cancel / startFieldRuntimeHunt()
        // calls from outside the input queue.
        if (!huntLaunchRequested_ &&
            prevScreen != ScreenId::Loading &&
            integration_->currentScreen() == ScreenId::Loading) {
            captureLaunchRequest();
        } else if (huntLaunchRequested_ &&
                   prevScreen == ScreenId::Loading &&
                   integration_->currentScreen() != ScreenId::Loading &&
                   integration_->currentScreen() != ScreenId::InHunt) {
            clearPendingLaunchRequest();
        }
        if (prevScreen != ScreenId::InHunt &&
            integration_->currentScreen() == ScreenId::InHunt) {
            activeHuntCompleted_ = false;
        }
        if (integration_->huntStartCount() != lastHuntStartCount_) {
            lastHuntStartCount_ = integration_->huntStartCount();
            activeHuntCompleted_ = false;
        }

        // Honor host-driven pause/resume transitions (e.g. stepper.setPaused(true/false))
        // when no queued input event already changed screen/overlay state this frame.
        // If PauseMenu was opened by queued input and the host has not yet synced
        // stepper.setPhase(desiredPhase()) to Paused, do not immediately undo it.
        // Note: queued resume relies on the host calling stepper.setPhase(desiredPhase())
        // after runFrame(), since GameLoopFrameContext::phase cannot distinguish a stale
        // Paused phase from a fresh setPhase(Playing); setPaused(true); transition.
        if (incomingPhase == pp::GameLoopPhase::Paused || !integration_->isPauseMenuOpen()) {
            pauseOpenedByInput_ = false;
        }
        if (integration_->currentScreen() == ScreenId::InHunt ||
            integration_->isPauseMenuOpen() ||
            integration_->isSettingsOpen()) {
            directPlayPaused_ = false;
        }
        if (!inputChangedScreenOrOverlay && incomingPhase != lastEmittedPhase_) {
            if (incomingPhase == pp::GameLoopPhase::Paused) {
                if (integration_->isInLiveHunt()) {
                    directPlayPaused_ = false;
                    (void)integration_->openPauseMenu();
                } else if (suppressMenuWhenDirectPlay_ &&
                           lastEmittedPhase_ == pp::GameLoopPhase::Playing) {
                    directPlayPaused_ = true;
                }
            } else if (incomingPhase == pp::GameLoopPhase::Playing &&
                       lastEmittedPhase_ == pp::GameLoopPhase::Paused) {
                if (directPlayPaused_) {
                    directPlayPaused_ = false;
                } else if (integration_->isPauseMenuOpen() &&
                           !integration_->isSettingsOpen() &&
                           !pauseOpenedByInput_) {
                    (void)integration_->resumeHunt();
                }
            }
        }

        // Catch Settings applications (queued input or direct applyWorkingSettings()).
        if (integration_->settingsApplyCount() != lastSettingsApplyCount_) {
            lastSettingsApplyCount_ = integration_->settingsApplyCount();
            if (onSettingsApplied_) {
                onSettingsApplied_(integration_->workingSettings(), ctx);
            }
        }

        desiredPhase_ = computeDesiredPhase();
        if (directPlayPaused_) {
            ctx.phase = pp::GameLoopPhase::Paused;
            ctx.paused = true;
            input = pp::FieldTickInput{};
            input.focused = false;
            lastEmittedPhase_ = pp::GameLoopPhase::Paused;
            lastObservedScreen_ = integration_->currentScreen();
            return;
        }
        if (isDirectPlaySuppressed(incomingPhase)) {
            ctx.phase = incomingPhase;
            ctx.paused = false;
            lastEmittedPhase_ = incomingPhase;
            lastObservedScreen_ = integration_->currentScreen();
            return;
        }
        ctx.phase = desiredPhase_;
        lastEmittedPhase_ = desiredPhase_;

        if (!integration_->isInLiveHunt()) {
            ctx.paused = true;
            input = pp::FieldTickInput{};
            input.focused = false;
        } else {
            ctx.paused = false;
        }
        lastObservedScreen_ = integration_->currentScreen();
    }

    void onAfterStep(const pp::GameLoopFrameContext& ctx) override {
        if (!integration_) {
            return;
        }
        if (autoCompleteHunt_ &&
            integration_->isInLiveHunt() &&
            !activeHuntCompleted_ &&
            ctx.field != nullptr &&
            ctx.field->hasSession() &&
            ctx.field->missionStatus() != pp::MissionStatus::Active) {
            const LiveMenuStepResult res =
                integration_->completeHuntFromFieldRuntime(*ctx.field);
            activeHuntCompleted_ = true;
            desiredPhase_ = computeDesiredPhase();
            lastEmittedPhase_ = desiredPhase_;
            if (onHuntComplete_) {
                onHuntComplete_(res, ctx);
            }
            return;
        }
        desiredPhase_ = computeDesiredPhase();
        lastEmittedPhase_ = desiredPhase_;
    }

    void onRenderOverlay(const pp::GameLoopFrameContext& ctx) override {
        if (!integration_) {
            return;
        }
        if (ctx.viewportWidth > 0u) {
            viewportWidth_ = ctx.viewportWidth;
        }
        if (ctx.viewportHeight > 0u) {
            viewportHeight_ = ctx.viewportHeight;
        }

        if (!integration_->isInLiveHunt() &&
            !directPlayPaused_ &&
            !isDirectPlaySuppressed(ctx.phase)) {
            lastDrawList_ = integration_->buildDrawList(
                static_cast<float>(viewportWidth_), static_cast<float>(viewportHeight_));
            hasDrawList_ = true;
            ++overlayBuildCount_;
            if (onDrawList_) {
                onDrawList_(lastDrawList_, ctx);
            }
#if defined(_WIN32) && defined(_WIN64)
            if (autoRenderD3D11_ &&
                ctx.d3dDevice != nullptr &&
                ctx.d3dContext != nullptr &&
                ctx.backBufferRtv != nullptr) {
                if (!menuRasterizer_.isInitialized() && !rasterizerInitAttempted_) {
                    rasterizerInitAttempted_ = true;
                    const HRESULT initHr = menuRasterizer_.initialize(
                        static_cast<ID3D11Device*>(ctx.d3dDevice));
                    if (FAILED(initHr)) {
                        lastRasterError_ = menuRasterizer_.lastError();
                    }
                }
                if (menuRasterizer_.isInitialized()) {
                    const HRESULT hr = menuRasterizer_.render(
                        static_cast<ID3D11DeviceContext*>(ctx.d3dContext),
                        static_cast<ID3D11RenderTargetView*>(ctx.backBufferRtv),
                        static_cast<float>(viewportWidth_),
                        static_cast<float>(viewportHeight_),
                        lastDrawList_);
                    lastRasterDrawCallCount_ = menuRasterizer_.lastDrawCallCount();
                    if (SUCCEEDED(hr)) {
                        ++rasterFramesSubmitted_;
                        lastRasterError_.clear();
                    } else {
                        lastRasterError_ = menuRasterizer_.lastError();
                    }
                }
            } else {
                lastRasterDrawCallCount_ = 0u;
            }
#endif
        } else {
            hasDrawList_ = false;
            lastDrawList_ = UiDrawList{};
            lastRasterDrawCallCount_ = 0u;
        }
    }

    void onShutdown() override {
#if defined(_WIN32) && defined(_WIN64)
        menuRasterizer_.shutdown();
#endif
        pendingInputs_.clear();
        prevRawNav_ = RawNavState{};
        clearPendingLaunchRequest();
        activeHuntCompleted_ = false;
        pauseOpenedByInput_ = false;
        directPlayPaused_ = false;
        hasDrawList_ = false;
        lastDrawList_ = UiDrawList{};
        rasterizerInitAttempted_ = false;
        lastRasterDrawCallCount_ = 0u;
        rasterFramesSubmitted_ = 0u;
        lastRasterError_.clear();
        if (ownedIntegration_) {
            integration_ = nullptr;
            ownedIntegration_.reset();
            ownedStore_.reset();
            if (ownsTempSandbox_ && !ownedSandboxDir_.empty()) {
                std::error_code ec;
                std::filesystem::remove_all(ownedSandboxDir_, ec);
            }
            ownedSandboxDir_.clear();
            ownsTempSandbox_ = false;
        }
        initialized_ = false;
    }

private:
    bool isDirectPlaySuppressed(pp::GameLoopPhase phase) const noexcept {
        return suppressMenuWhenDirectPlay_ &&
               phase == pp::GameLoopPhase::Playing &&
               !huntLaunchRequested_ &&
               (!integration_ ||
                (!integration_->isPauseMenuOpen() &&
                 !integration_->isSettingsOpen() &&
                 integration_->currentScreen() != ScreenId::InHunt));
    }

    pp::GameLoopPhase computeDesiredPhase() const noexcept {
        if (!integration_) {
            return pp::GameLoopPhase::Menu;
        }
        if (directPlayPaused_) {
            return pp::GameLoopPhase::Paused;
        }
        if (integration_->router().isExiting()) {
            return pp::GameLoopPhase::Exiting;
        }
        if (integration_->isPauseMenuOpen() || integration_->isSettingsOpen()) {
            return (integration_->currentScreen() == ScreenId::InHunt)
                       ? pp::GameLoopPhase::Paused
                       : pp::GameLoopPhase::Menu;
        }
        switch (integration_->currentScreen()) {
            case ScreenId::Loading:
                return pp::GameLoopPhase::Loading;
            case ScreenId::InHunt:
                return pp::GameLoopPhase::Playing;
            case ScreenId::PostHuntSummary:
                return pp::GameLoopPhase::Summary;
            case ScreenId::MainMenu:
            case ScreenId::ProfileSelect:
            case ScreenId::ContractSelect:
            case ScreenId::LoadoutStore:
            case ScreenId::HuntBriefing:
            case ScreenId::TrophyRoom:
            case ScreenId::Dinopedia:
            case ScreenId::Credits:
                return pp::GameLoopPhase::Menu;
        }
        return pp::GameLoopPhase::Menu;
    }

    void clearPendingLaunchRequest() noexcept {
        huntLaunchRequested_ = false;
        pendingLaunchDescriptor_.reset();
        pendingFieldConfig_.reset();
    }

    void captureLaunchRequest() {
        if (!integration_) {
            return;
        }
        huntLaunchRequested_ = true;
        activeHuntCompleted_ = false;
        pendingLaunchDescriptor_ = integration_->pendingLaunch();
        if (!pendingLaunchDescriptor_.has_value()) {
            pendingLaunchDescriptor_ = integration_->menu().buildLaunchDescriptor();
        }
        pendingFieldConfig_ = integration_->buildFieldRuntimeConfig();
        if (onHuntLaunch_ && pendingLaunchDescriptor_.has_value()) {
            const pp::FieldRuntimeConfig cfg = pendingFieldConfig_.value_or(
                pp::FieldRuntimeConfig{});
            onHuntLaunch_(*pendingLaunchDescriptor_, cfg);
        }
    }

    struct RawNavState {
        bool moveUp = false;
        bool moveDown = false;
        bool moveLeft = false;
        bool moveRight = false;
        bool confirm = false;
        bool cancel = false;
        bool pause = false;
        bool hasMousePos = false;
        float mouseX = 0.0f;
        float mouseY = 0.0f;
        bool mouseClick = false;
    };

    LiveMenuIntegration* integration_ = nullptr;
    std::filesystem::path customSandboxDir_{};
    std::filesystem::path ownedSandboxDir_{};
    bool ownsTempSandbox_ = false;
    CareerCatalog customCatalog_{};
    CareerCatalog ownedCatalog_{};
    bool hasCustomCatalog_ = false;
    DinopediaCatalog customDinopedia_{};
    DinopediaCatalog ownedDinopedia_{};
    bool hasCustomDinopedia_ = false;
    std::unique_ptr<pp::profile::SandboxProfileStore> ownedStore_{};
    std::unique_ptr<LiveMenuIntegration> ownedIntegration_{};
    std::string lastError_{};
    std::deque<LiveMenuInputEvent> pendingInputs_;
    RawNavState prevRawNav_{};
    std::uint32_t viewportWidth_ = 1280u;
    std::uint32_t viewportHeight_ = 720u;
    bool initialized_ = false;
    ScreenId lastObservedScreen_ = ScreenId::MainMenu;
    bool huntLaunchRequested_ = false;
    bool activeHuntCompleted_ = false;
    std::optional<HuntLaunchDescriptor> pendingLaunchDescriptor_;
    std::optional<pp::FieldRuntimeConfig> pendingFieldConfig_;
    UiDrawList lastDrawList_{};
    bool hasDrawList_ = false;
    pp::GameLoopPhase desiredPhase_ = pp::GameLoopPhase::Menu;
    pp::GameLoopPhase lastEmittedPhase_ = pp::GameLoopPhase::Menu;
    bool pauseOpenedByInput_ = false;
    bool directPlayPaused_ = false;
    std::uint64_t overlayBuildCount_ = 0u;
    std::uint64_t inputEventsProcessed_ = 0u;
    std::uint64_t lastSettingsApplyCount_ = 0u;
    std::uint64_t lastHuntStartCount_ = 0u;
    bool suppressMenuWhenDirectPlay_ = false;
    bool autoCompleteHunt_ = true;
    bool autoRenderD3D11_ = true;
    bool rasterizerInitAttempted_ = false;
    std::size_t lastRasterDrawCallCount_ = 0u;
    std::uint64_t rasterFramesSubmitted_ = 0u;
    std::string lastRasterError_;
#if defined(_WIN32) && defined(_WIN64)
    MenuD3D11Rasterizer menuRasterizer_{};
#endif
    DrawListCallback onDrawList_;
    HuntLaunchCallback onHuntLaunch_;
    HuntCompleteCallback onHuntComplete_;
    SettingsAppliedCallback onSettingsApplied_;
};

} // namespace pp::ui
