#include "app/live_app_host.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <utility>

namespace pp::app {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;

double sanitizeFinitePositive(double v, double fallback) noexcept {
    return (std::isfinite(v) && v > 0.0) ? v : fallback;
}

std::vector<const char*> makeArgvPointers(const std::vector<std::string>& args) {
    std::vector<const char*> ptrs;
    ptrs.reserve(args.size());
    for (const std::string& s : args) {
        ptrs.push_back(s.c_str());
    }
    return ptrs;
}

struct FlatSmapBytes {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        raw(s.data(), s.size());
    }
};

ZoneWalkSampler makeFlatSyntheticSampler() {
    FlatSmapBytes b;
    b.raw("SMAP", 4u);
    b.u16(0x0202u);
    b.u32(1u);
    b.u32(1u);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14u);
    b.u32(0u);
    // Section 5: single PlayerStart at (128, 128, 0).
    b.u16(5u);
    b.u32(66u);
    b.u32(1u);
    b.str("PlayerStart");
    b.f32(128.0f);
    b.f32(128.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(29u);
    // Sections 7, 10, 12, 13, 15, 16, 18, 20, 21, 22, 23 (empty).
    b.u16(7u);  b.u32(4u); b.u32(0u);
    b.u16(10u); b.u32(4u); b.u32(0u);
    b.u16(12u); b.u32(8u); b.u32(0u); b.u32(0u);
    b.u16(13u); b.u32(4u); b.u32(0u);
    b.u16(15u); b.u32(4u); b.u16(0u);
    b.u16(16u); b.u32(4u); b.u32(0u);
    b.u16(18u); b.u32(6u); b.u32(1u); b.u16(0u);
    b.u16(20u); b.u32(1u); b.u8(0u);
    b.u16(21u); b.u32(1u); b.u8(0u);
    b.u16(22u); b.u32(0u); b.u32(0u);
    b.u16(23u); b.u32(4u); b.u32(0u);
    // Trailer byte.
    b.u8(2u);

    Reader reader(std::move(b.data));
    ZoneMap flat(reader);
    flat.textures = {"GroundTexture-grass--24-0"};
    const std::uint32_t v0 = static_cast<std::uint32_t>(flat.vertices.size());
    flat.vertices.push_back(ZoneMap::Vertex{Point{0.0f, 0.0f, 0.0f}, {}});
    flat.vertices.push_back(ZoneMap::Vertex{Point{256.0f, 0.0f, 0.0f}, {}});
    flat.vertices.push_back(ZoneMap::Vertex{Point{256.0f, 0.0f, 256.0f}, {}});
    flat.vertices.push_back(ZoneMap::Vertex{Point{0.0f, 0.0f, 256.0f}, {}});

    ZoneMap::Triangle t0{};
    t0.vertices = {v0, v0 + 1u, v0 + 2u};
    t0.code = 0x07u;
    t0.layers = {0u};
    flat.triangles.push_back(t0);

    ZoneMap::Triangle t1{};
    t1.vertices = {v0, v0 + 2u, v0 + 3u};
    t1.code = 0x07u;
    t1.layers = {0u};
    flat.triangles.push_back(t1);

    return ZoneWalkSampler::build(flat);
}

#ifdef _WIN32
void mapPadButton(RawFrameInput& out, AppPadBtn dst, bool pressed) noexcept {
    if (pressed) {
        out.setPad(dst, true);
    }
}
#endif

} // namespace

LiveGameHost::LiveGameHost()
    : audioHudSession_(std::make_unique<pp::audio::AudioHudSession>(audioBackend_)) {}

LiveGameHost::~LiveGameHost() {
    if (initialized_) {
        shutdown(false);
    } else {
#ifdef _WIN32
        unbindWin32Window();
#endif
    }
}

#ifdef _WIN32
void LiveGameHost::enableProcessDpiAwareness() noexcept {
    // Best-effort per-monitor DPI awareness v2 without requiring newer SDK link libs.
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
        const auto fn = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn != nullptr) {
            const HANDLE kPerMonitorAwareV2 = reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(-4));
            if (fn(kPerMonitorAwareV2) != FALSE) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

RawFrameInput LiveGameHost::pollWin32XInputSlot(std::uint32_t slot) noexcept {
    RawFrameInput out{};
    const auto maybePad = pp::input::readXInputSlot(static_cast<DWORD>(slot));
    if (!maybePad.has_value() || !maybePad->connected) {
        out.padConnected = false;
        return out;
    }
    const pp::input::Pad& pad = *maybePad;
    out.padConnected = true;
    out.moveStickX = pad.left.x;
    out.moveStickY = pad.left.y;
    out.lookStickX = pad.right.x;
    out.lookStickY = pad.right.y;

    using C = pp::input::Control;
    mapPadButton(out, AppPadBtn::South, pad.buttons.test(pp::input::index(C::South)));
    mapPadButton(out, AppPadBtn::East, pad.buttons.test(pp::input::index(C::East)));
    mapPadButton(out, AppPadBtn::West, pad.buttons.test(pp::input::index(C::West)));
    mapPadButton(out, AppPadBtn::North, pad.buttons.test(pp::input::index(C::North)));
    mapPadButton(out, AppPadBtn::LB, pad.buttons.test(pp::input::index(C::LB)));
    mapPadButton(out, AppPadBtn::RB, pad.buttons.test(pp::input::index(C::RB)));
    mapPadButton(out, AppPadBtn::L3, pad.buttons.test(pp::input::index(C::L3)));
    mapPadButton(out, AppPadBtn::R3, pad.buttons.test(pp::input::index(C::R3)));
    mapPadButton(out, AppPadBtn::Start, pad.buttons.test(pp::input::index(C::Start)));
    mapPadButton(out, AppPadBtn::Back, pad.buttons.test(pp::input::index(C::Back)));
    mapPadButton(out, AppPadBtn::DPadUp, pad.buttons.test(pp::input::index(C::Up)));
    mapPadButton(out, AppPadBtn::DPadDown, pad.buttons.test(pp::input::index(C::Down)));
    mapPadButton(out, AppPadBtn::DPadLeft, pad.buttons.test(pp::input::index(C::Left)));
    mapPadButton(out, AppPadBtn::DPadRight, pad.buttons.test(pp::input::index(C::Right)));
    mapPadButton(out, AppPadBtn::LT, pad.lt > 0.5f);
    mapPadButton(out, AppPadBtn::RT, pad.rt > 0.5f);
    return out;
}

bool LiveGameHost::bindWin32Window(HWND hwnd) noexcept {
    hwnd_ = hwnd;
    if (hwnd_ == nullptr) {
        return false;
    }
    const std::int32_t dpi = queryWindowDpi(hwnd_);
    if (dpi > 0) {
        dispatchWindowMessage(win32_window_msg::kDpiChanged,
                              static_cast<std::uintptr_t>((dpi << 16) | dpi),
                              0);
    }
    if (config_.enableRawMouse) {
        RawMouseRegistrationOptions opts{};
        opts.captureMouse = false;
        opts.inputSink = false;
        return host_.windowPump().attachRawMouse(hwnd_, opts);
    }
    return true;
}

void LiveGameHost::unbindWin32Window() noexcept {
    const HCURSOR prevCursor = authenticMenuCursor_;
    authenticMenuCursor_ = nullptr;
    const bool wasActiveMenuCursor = (prevCursor != nullptr && GetCursor() == prevCursor);
    if (cursorClipped_ || cursorHidden_ || wasActiveMenuCursor) {
        if (cursorClipped_) {
            ClipCursor(nullptr);
        }
        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        cursorClipped_ = false;
        cursorHidden_ = false;
    }
    prevAllowCustomCursor_ = false;
    if (hwnd_ != nullptr) {
        host_.windowPump().detachRawMouse();
        hwnd_ = nullptr;
    }
}
#endif

bool LiveGameHost::startup(const LiveGameHostConfig& config, std::string* outError) {
    if (initialized_) {
        shutdown(false);
    }

    config_ = config;
    warnings_.clear();
    lastFrame_ = LiveGameHostFrameResult{};
    framesExecuted_ = 0;
    exitEarly_ = false;
    startupSummary_.clear();
    prevSecondaryAim_ = false;
    prevToggleEquip_ = false;
    prevToggleRadar_ = false;
    clearCarriedInput();
    hasPrevToggleState_ = false;
    opticsBinocActive_ = false;
    opticsScopeActive_ = false;
    pendingCallBoxTrigger_ = false;
    cursorClipped_ = false;
    cursorHidden_ = false;
    modalLoopCursorReleased_ = false;
    prevAllowCustomCursor_ = false;
    hasExternalControllerInput_ = false;
    externalControllerInput_ = RawFrameInput{};
    windState_ = config_.initialWind.sanitized();
    todMinutesPerSecond_ = std::isfinite(config_.todMinutesPerSecond) ? config_.todMinutesPerSecond : 0.0f;
    lastVisualSubmission_.reset();
    visualSessionInitialized_ = false;

#ifdef _WIN32
    if (config_.enableDpiAwareness && !config_.headless) {
        enableProcessDpiAwareness();
    }
#endif

    std::vector<std::string> effectiveArgs = config_.cliArgs;
    if (effectiveArgs.empty()) {
        effectiveArgs.push_back("PreyNative");
    }
    if (config_.headless) {
        const bool hasHeadless = std::find(effectiveArgs.begin(), effectiveArgs.end(), "--headless") !=
                                 effectiveArgs.end();
        if (!hasHeadless) {
            effectiveArgs.push_back("--headless");
        }
    }

    const std::vector<const char*> argv = makeArgvPointers(effectiveArgs);
    const ShellHostStartupResult startRes =
        host_.startup(static_cast<int>(argv.size()), argv.data());
    if (!startRes.ok) {
        const std::string err = startRes.message.empty() ? "AppShellWin32Host startup failed" : startRes.message;
        if (outError != nullptr) {
            *outError = err;
        }
        return false;
    }
    if (startRes.exitEarly) {
        exitEarly_ = true;
        initialized_ = false;
        startupSummary_ = startRes.message;
        return true;
    }
    startupSummary_ = host_.startupSummary();

    if (config_.displayModeOverride.has_value() || config_.targetRefreshHz.has_value()) {
        DisplayConfig disp = host_.driver().controller().shell().display();
        if (config_.displayModeOverride.has_value()) {
            disp.mode = *config_.displayModeOverride;
        }
        if (config_.targetRefreshHz.has_value()) {
            disp.refreshHz = *config_.targetRefreshHz;
        }
        host_.driver().controller().shell().setDisplay(sanitizeDisplayConfig(disp));
        host_.syncFrameLimiterFromDisplay();
        startupSummary_ = formatShellStartupSummary(
            host_.hostSession().startup,
            host_.driver().controller().shell().display());
        host_.hostSession().startup.startupSummary = startupSummary_;
    }

    audioCueTracker_.setMaxHistory(config_.maxAudioCueHistory);
    audioCueTracker_.reset(host_.driver());
    audioHudSession_->reset();

    if (config_.loadAudioHudCorpus &&
        (!config_.audioDir.empty() || !config_.scriptsDir.empty() || !config_.texturesDir.empty())) {
        std::vector<std::string> audioErrors;
        if (!audioHudSession_->loadCorpus(config_.audioDir,
                                          config_.scriptsDir,
                                          config_.texturesDir,
                                          &audioErrors)) {
            for (auto& e : audioErrors) {
                warnings_.push_back("audio_hud: " + std::move(e));
            }
        }
    }

    if (config_.loadVisualAssetPack && !config_.scriptsDir.empty()) {
        visualPack_ = pp::visuals::loadVisualAssetPack(config_.scriptsDir, config_.texturesDir, true);
    }

    if (config_.enableZoneVisuals || !config_.zonePath.empty()) {
        std::string visErr;
        if (!initializeZoneVisuals(config_.zonePath,
                                   {},
                                   config_.fallbackStartMinuteOfDay,
                                   config_.preferSnowWeather,
                                   &visErr)) {
            warnings_.push_back("zone_visuals: " + visErr);
        }
    }

    if (config_.attachDefaultFlatField) {
        std::string fieldErr;
        if (!attachFlatSyntheticField(config_.fieldConfig, config_.loadedActors, &fieldErr)) {
            if (outError != nullptr) {
                *outError = fieldErr;
            }
            host_.shutdown(false);
            return false;
        }
    }

    initialized_ = true;
    return true;
}

bool LiveGameHost::attachFieldRuntime(const ZoneWalkSampler& sampler,
                                      const ZoneWalkFrame* initialWalkFrame,
                                      const HuntSpawnResult* huntResult,
                                      const MissionSpec* missionSpec,
                                      const DinosaurScript* dinosaurs,
                                      const FieldRuntimeConfig& fieldConfig,
                                      const std::vector<FieldLoadedActor>* loadedActorsOverride,
                                      std::string* outError) {
    try {
        ZoneWalkOptions walkOpts{};
        walkOpts.controller.ground.mouseSensitivity = 1.0f;
        ZonePlayerStartInfo startInfo{};
        startInfo.found = true;
        startInfo.x = 128.0f;
        startInfo.z = 128.0f;
        ZoneWalkSession session(sampler, startInfo, walkOpts);
        const ZoneWalkFrame initFrame =
            initialWalkFrame != nullptr ? *initialWalkFrame : session.currentFrame();

        FieldRuntimeConfig resolvedCfg = fieldConfig;
        if (config_.missionOverride.has_value() && !resolvedCfg.missionOverride.has_value()) {
            resolvedCfg.missionOverride = config_.missionOverride;
        }

        FieldRuntime rt = FieldRuntime::create(
            sampler,
            huntResult,
            missionSpec,
            dinosaurs,
            resolvedCfg,
            loadedActorsOverride,
            &initFrame);

        zoneWalk_ = std::make_unique<ZoneWalkSession>(std::move(session));
        fieldRuntime_ = std::make_unique<FieldRuntime>(std::move(rt));
        prevSecondaryAim_ = false;
        prevToggleEquip_ = false;
        prevToggleRadar_ = false;
        hasPrevToggleState_ = false;
        clearCarriedInput();
        return true;
    } catch (const std::exception& e) {
        if (outError != nullptr) {
            *outError = e.what();
        }
        return false;
    }
}

bool LiveGameHost::initializeZoneVisuals(const std::filesystem::path& zonePath,
                                         std::string_view missionObjectName,
                                         std::int32_t fallbackMinuteOfDay,
                                         bool preferSnow,
                                         std::string* outError) {
    try {
        if (!zonePath.empty()) {
            visualSession_ = pp::visuals::loadZoneVisualSessionFromFile(
                visualPack_, zonePath, missionObjectName, fallbackMinuteOfDay, preferSnow);
        } else {
            visualSession_ = pp::visuals::initializeZoneVisualSession(
                visualPack_, {}, {}, "synthetic_zone", missionObjectName, fallbackMinuteOfDay, preferSnow);
        }
        lastVisualSubmission_.reset();
        visualSessionInitialized_ = true;
        return true;
    } catch (const std::exception& e) {
        visualSessionInitialized_ = false;
        lastVisualSubmission_.reset();
        if (outError != nullptr) {
            *outError = e.what();
        }
        return false;
    }
}

bool LiveGameHost::attachFlatSyntheticField(const FieldRuntimeConfig& fieldConfig,
                                            const std::vector<FieldLoadedActor>& loadedActors,
                                            std::string* outError) {
    const ZoneWalkSampler sampler = makeFlatSyntheticSampler();
    FieldRuntimeConfig cfg = fieldConfig;
    if (!cfg.missionOverride.has_value() && config_.missionOverride.has_value()) {
        cfg.missionOverride = config_.missionOverride;
    }
    return attachFieldRuntime(
        sampler,
        config_.initialWalkFrame.has_value() ? &(*config_.initialWalkFrame) : nullptr,
        nullptr,
        nullptr,
        nullptr,
        cfg,
        loadedActors.empty() ? nullptr : &loadedActors,
        outError);
}

WindowPumpResult LiveGameHost::dispatchWindowMessage(std::uint32_t msg,
                                                     std::uintptr_t wParam,
                                                     std::intptr_t lParam) noexcept {
    const WindowPumpResult res = host_.dispatchWindowMessage(msg, wParam, lParam);
    if (res.modalLoopEntered) {
        modalLoopCursorReleased_ = true;
    } else if (res.modalLoopExited || res.closeRequested || res.destroyReceived) {
        modalLoopCursorReleased_ = false;
    }
    if (msg == win32_msg::kKillFocus || !host_.windowPump().accumulator().isFocused()) {
        clearCarriedInput();
        updateCursorClipState(false);
    }
    if (res.minimized || res.closeRequested || res.destroyReceived || res.modalLoopEntered) {
        clearCarriedInput();
        updateCursorClipState(false);
    } else if (res.modalLoopExited || res.sizeChanged || res.displayChanged) {
        enforceActiveCursor(host_.windowPump().accumulator().isFocused());
    } else if (msg == win32_msg::kSetFocus || msg == win32_window_msg::kActivate) {
        enforceActiveCursor(host_.windowPump().accumulator().isFocused());
    }
    return res;
}

bool LiveGameHost::triggerCallBox() noexcept {
    pendingCallBoxTrigger_ = true;
    if (visualSessionInitialized_) {
        pp::visuals::handleSessionEquipCommand(visualSession_, "usecallbox");
    }
    auto& cb = audioHudSession_->hud().callBox();
    cb.equip(&audioHudSession_->hud().screens());
    return cb.triggerCall();
}

void LiveGameHost::applyOpticsToHud(bool binocActive, bool scopeActive) noexcept {
    if (fieldRuntime_ != nullptr && fieldRuntime_->hasSession()) {
        fieldRuntime_->setBinocularsActive(binocActive);
    }
    if (visualSessionInitialized_) {
        visualSession_.equip.binoc.activeOptic =
            binocActive ? pp::visuals::OpticsOverlayKind::Binoculars
                        : pp::visuals::OpticsOverlayKind::None;
        visualSession_.equip.scope.zoomed = scopeActive;
        if (binocActive || scopeActive) {
            visualSession_.equip.callBox.stopCall();
        }
        visualSession_.equip.binoc.syncToCrosshair(visualSession_.equip.crosshair);
        visualSession_.equip.scope.syncToCrosshair(visualSession_.equip.crosshair);
    }
    std::string msg;
    if (binocActive) {
        audioHudSession_->hud().executeConsoleCommand("usebinoculars 1", &msg);
    } else if (scopeActive) {
        audioHudSession_->hud().executeConsoleCommand("usescope 1", &msg);
    } else {
        audioHudSession_->hud().executeConsoleCommand("unusescope", &msg);
        audioHudSession_->hud().executeConsoleCommand("usebinoculars 0", &msg);
    }
}

bool LiveGameHost::toggleOpticsBinoculars() noexcept {
    opticsBinocActive_ = !opticsBinocActive_;
    if (opticsBinocActive_) {
        opticsScopeActive_ = false;
    }
    applyOpticsToHud(opticsBinocActive_, opticsScopeActive_);
    return opticsBinocActive_;
}

bool LiveGameHost::toggleOpticsScope() noexcept {
    opticsScopeActive_ = !opticsScopeActive_;
    if (opticsScopeActive_) {
        opticsBinocActive_ = false;
    }
    applyOpticsToHud(opticsBinocActive_, opticsScopeActive_);
    return opticsScopeActive_;
}

bool LiveGameHost::shouldHideCursor(bool focused) const noexcept {
    if (!focused || host_.shouldQuit() || host_.isMinimized() || modalLoopCursorReleased_ ||
        !host_.windowPump().accumulator().isFocused()) {
        return false;
    }
    const AppState state = host_.driver().controller().shell().router().state();
    return state == AppState::LiveHunt && !host_.driver().controller().isSettingsOpen();
}

bool LiveGameHost::shouldCaptureCursor(bool focused) const noexcept {
    return config_.enableCursorClip && shouldHideCursor(focused);
}

void LiveGameHost::releaseCursorClipOnly() noexcept {
    cursorClipped_ = false;
#ifdef _WIN32
    ClipCursor(nullptr);
#endif
}

void LiveGameHost::keepCursorHiddenNoClip() noexcept {
    const bool wasHidden = cursorHidden_;
    cursorHidden_ = true;
    releaseCursorClipOnly();
    if (!wasHidden) {
        host_.windowPump().resetCursorAnchor();
    }
#ifdef _WIN32
    SetCursor(nullptr);
#endif
}

void LiveGameHost::enforceActiveCursor(bool focused) noexcept {
    if (shouldHideCursor(focused)) {
        keepCursorHiddenNoClip();
        return;
    }
    updateCursorClipState(focused);
#ifdef _WIN32
    const bool allowCustomCursor =
        focused && !host_.shouldQuit() && !host_.isMinimized() && !modalLoopCursorReleased_ &&
        host_.windowPump().accumulator().isFocused();
    if (allowCustomCursor && authenticMenuCursor_ != nullptr) {
        SetCursor(authenticMenuCursor_);
    } else if ((authenticMenuCursor_ != nullptr && GetCursor() == authenticMenuCursor_) ||
               GetCursor() == nullptr) {
        SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
    }
#endif
}

void LiveGameHost::updateCursorClipState(bool focused) noexcept {
    const bool wantHide = shouldHideCursor(focused);
    const bool wantClip = config_.enableCursorClip && wantHide;
    const bool wasHidden = cursorHidden_;
    const bool wasClipped = cursorClipped_;
    cursorHidden_ = wantHide;
    cursorClipped_ = wantClip;
    if ((wantHide && !wasHidden) || (wantClip && !wasClipped)) {
        // Drop any stale menu/pause or unclipped WM_MOUSEMOVE anchor so entering LiveHunt never jumps.
        host_.windowPump().resetCursorAnchor();
    }
#ifdef _WIN32
    const bool allowCustomCursor =
        focused && !host_.shouldQuit() && !host_.isMinimized() && !modalLoopCursorReleased_ &&
        host_.windowPump().accumulator().isFocused();
    const bool wasAllowCustomCursor = prevAllowCustomCursor_;
    prevAllowCustomCursor_ = allowCustomCursor;
    const auto restoreVisibleCursor = [&]() noexcept {
        if (wasHidden || !wasAllowCustomCursor || GetCursor() == nullptr) {
            SetCursor(authenticMenuCursor_ != nullptr
                          ? authenticMenuCursor_
                          : LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
    };
    const auto restoreOsArrowIfOwned = [&]() noexcept {
        if (wasHidden ||
            (authenticMenuCursor_ != nullptr && GetCursor() == authenticMenuCursor_) ||
            GetCursor() == nullptr) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
    };
    if (hwnd_ == nullptr) {
        if (wantHide && !wasHidden) {
            SetCursor(nullptr);
        } else if (!wantHide && allowCustomCursor) {
            restoreVisibleCursor();
        } else if (!wantHide) {
            restoreOsArrowIfOwned();
        }
        return;
    }
    if (wantClip) {
        RECT client{};
        if (GetClientRect(hwnd_, &client) != FALSE &&
            client.right > client.left && client.bottom > client.top) {
            POINT tl{client.left, client.top};
            POINT br{client.right, client.bottom};
            ClientToScreen(hwnd_, &tl);
            ClientToScreen(hwnd_, &br);
            RECT clip{tl.x, tl.y, br.x, br.y};
            ClipCursor(&clip);
            if (!wasHidden) {
                SetCursor(nullptr);
            }
        } else {
            cursorClipped_ = false;
            cursorHidden_ = false;
            ClipCursor(nullptr);
            if (allowCustomCursor) {
                restoreVisibleCursor();
            } else {
                restoreOsArrowIfOwned();
            }
        }
    } else {
        ClipCursor(nullptr);
        if (wantHide && !wasHidden) {
            SetCursor(nullptr);
        } else if (!wantHide && allowCustomCursor) {
            restoreVisibleCursor();
        } else if (!wantHide) {
            restoreOsArrowIfOwned();
        }
    }
#endif
}

pp::hud::HudSnapshot LiveGameHost::buildCurrentHudSnapshot() const {
    pp::hud::HudSnapshot snap{};
    if (zoneWalk_ != nullptr) {
        const ZoneWalkFrame frame = zoneWalk_->currentFrame();
        snap.viewerX = frame.footPosition.x;
        snap.viewerZ = frame.footPosition.z;
        snap.viewerYawDeg = static_cast<float>(zoneWalk_->controller().state().yaw * kRadToDeg);
    }
    if (opticsScopeActive_) {
        snap.reticleMode = pp::hud::ReticleMode::Scope;
    } else if (opticsBinocActive_) {
        snap.reticleMode = pp::hud::ReticleMode::Binoculars;
    } else {
        snap.reticleMode = pp::hud::ReticleMode::Default;
    }
    if (fieldRuntime_ != nullptr && fieldRuntime_->hasSession()) {
        const FieldSession& ses = fieldRuntime_->session();
        const FieldWeaponState& ws = ses.weaponState();
        const FieldWeaponConfig& wc = ses.weaponConfig();
        snap.weapon.slotIndex = host_.driver().controller().shell().controls().activeWeaponSlot() - 1;
        snap.weapon.ammoInMag = static_cast<int>(ws.ammoInMagazine);
        snap.weapon.maxMag = static_cast<int>(wc.magazineCapacity);
        snap.weapon.ammoReserve = static_cast<int>(ws.reserveAmmo);
        snap.weapon.reloading = ws.reloading;
        snap.weapon.reloadProgress = fieldWeaponReloadProgress(ws, wc);
        snap.vitals.health = ses.player().health;
        snap.vitals.maxHealth = ses.player().maxHealth;
        snap.showHudTime = fieldRuntime_->missionSnapshot().hasTimeLimit;
        snap.missionTimeSeconds = static_cast<float>(fieldRuntime_->missionSnapshot().elapsedSeconds);

        for (const auto& actor : fieldRuntime_->actors()) {
            if (actor.defeated) {
                continue;
            }
            pp::hud::RadarBlipInput blip{};
            blip.id = actor.actorName;
            blip.kind = pp::hud::CompassBlipKind::Dino;
            blip.worldX = actor.position.x;
            blip.worldZ = actor.position.z;
            snap.blips.push_back(std::move(blip));
        }
    }
    audioHudSession_->hud().callBox().applyToSnapshot(snap);
    return snap;
}

LiveGameHostFrameResult LiveGameHost::stepFrame(double rawFrameDtSeconds,
                                                double workElapsedSeconds,
                                                const RawFrameInput* rawInputOverride,
                                                float zoomDelta,
                                                bool requestExtract,
                                                bool requestAbort,
                                                int hoveredMenuIndex,
                                                bool menuConfirmClick) {
    LiveGameHostFrameResult out{};
    if (!initialized_) {
        out.exitRequested = true;
        return out;
    }
    // Once the main loop resumes stepping, any Win32 modal loop has exited
    // even if a caller omitted WM_EXITSIZEMOVE / WM_EXITMENULOOP.
    modalLoopCursorReleased_ = false;

    const double safeDt = sanitizeFinitePositive(rawFrameDtSeconds, 1.0 / 60.0);
    const double safeWork = (std::isfinite(workElapsedSeconds) && workElapsedSeconds > 0.0)
                                ? workElapsedSeconds
                                : 0.0;

    out.stateBefore = host_.driver().controller().shell().router().state();

    RawFrameInput combinedInput{};
    if (rawInputOverride != nullptr) {
        combinedInput = *rawInputOverride;
    } else {
        combinedInput = host_.windowPump().consumeFrameInput();
    }

    if (hasExternalControllerInput_) {
        mergeControllerInput(combinedInput, externalControllerInput_);
    } else {
#ifdef _WIN32
        if (config_.enableXInput && !config_.headless) {
            const RawFrameInput pad = pollWin32XInputSlot(0);
            mergeControllerInput(combinedInput, pad);
        }
#endif
    }

    if (host_.isMinimized() || host_.shouldQuit()) {
        combinedInput.focused = false;
    }
    out.focused = combinedInput.focused;
    out.controllerConnected = combinedInput.padConnected;

    // While holding SecondaryAim (RMB scope/aim) during active LiveHunt gameplay,
    // route mouse-wheel notches to scope zoom instead of accidentally cycling weapons.
    // Accumulate into carriedZoomDelta_ so high-refresh frames with 0 fixed-timestep
    // substeps do not drop scope zoom wheel notches.
    float frameZoomDelta = std::isfinite(zoomDelta) ? zoomDelta : 0.0f;
    auto& controls = host_.driver().controller().shell().controls();
    if (combinedInput.focused &&
        out.stateBefore == AppState::LiveHunt &&
        !host_.driver().controller().isSettingsOpen() &&
        controls.actionHeld(combinedInput, AppAction::SecondaryAim)) {
        if (combinedInput.wheelNotches != 0) {
            frameZoomDelta += static_cast<float>(combinedInput.wheelNotches);
            combinedInput.wheelNotches = 0;
            combinedInput.setMouse(AppMouseBtn::WheelUp, false);
            combinedInput.setMouse(AppMouseBtn::WheelDown, false);
        } else {
            if (combinedInput.hasMouse(AppMouseBtn::WheelUp)) {
                frameZoomDelta += 1.0f;
                combinedInput.setMouse(AppMouseBtn::WheelUp, false);
            }
            if (combinedInput.hasMouse(AppMouseBtn::WheelDown)) {
                frameZoomDelta -= 1.0f;
                combinedInput.setMouse(AppMouseBtn::WheelDown, false);
            }
        }
    }
    const bool canDriveField = fieldRuntime_ != nullptr && fieldRuntime_->hasSession() && zoneWalk_ != nullptr;
    if (canDriveField && combinedInput.focused &&
        out.stateBefore == AppState::LiveHunt &&
        !host_.driver().controller().isSettingsOpen()) {
        const float nextCarryZoom = carriedZoomDelta_ + frameZoomDelta;
        carriedZoomDelta_ = std::isfinite(nextCarryZoom) ? nextCarryZoom : 0.0f;
    } else {
        clearCarriedInput();
    }
    const float effectiveZoomDelta = carriedZoomDelta_;
    float zoomFactor = 1.0f;
    float extSensScale = 1.0f;
    if (canDriveField) {
        const float rawZoom = fieldRuntime_->session().weaponState().effectiveZoom;
        const float rawSens = fieldRuntime_->session().lookSensitivityScale();
        zoomFactor = (std::isfinite(rawZoom) && rawZoom > 0.0f) ? rawZoom : 1.0f;
        extSensScale = (std::isfinite(rawSens) && rawSens > 0.0f) ? rawSens : 1.0f;
    }

    // Track single-consumption edges across multi-step fixed timesteps.
    bool consumedLook = false;
    bool fieldStepped = false;
    bool missionCompleted = false;
    FieldTickResult lastFieldTick{};

    auto onFixedStep = [&](double fixedDtSeconds, const FrameInputSnapshot& snap) {
        if (!canDriveField || missionCompleted ||
            host_.driver().controller().shell().router().state() != AppState::LiveHunt) {
            return;
        }
        FrameInputSnapshot stepSnap = snap;
        float stepZoomDelta = effectiveZoomDelta;
        if (consumedLook || !combinedInput.focused || snap.released) {
            stepSnap.lookYawDeltaRad = 0.0f;
            stepSnap.lookPitchDeltaRad = 0.0f;
            stepSnap.reloadPressed = false;
            stepZoomDelta = 0.0f;
        } else {
            const float curYaw = std::isfinite(snap.lookYawDeltaRad) ? snap.lookYawDeltaRad : 0.0f;
            const float curPitch = std::isfinite(snap.lookPitchDeltaRad) ? snap.lookPitchDeltaRad : 0.0f;
            const float totalYaw = carriedLookYawRad_ + curYaw;
            const float totalPitch = carriedLookPitchRad_ + curPitch;
            stepSnap.lookYawDeltaRad = std::isfinite(totalYaw) ? totalYaw : 0.0f;
            stepSnap.lookPitchDeltaRad = std::isfinite(totalPitch) ? totalPitch : 0.0f;
            stepSnap.reloadPressed = carriedReloadPressed_ || snap.reloadPressed;
        }
        consumedLook = true;
        clearCarriedInput();

        // Scope/optics toggle on rising edge of secondaryAim while LiveHunt is active.
        if (combinedInput.focused && !snap.released) {
            const bool aimEdge = stepSnap.secondaryAim && !prevSecondaryAim_;
            if (aimEdge && !opticsBinocActive_) {
                opticsScopeActive_ = true;
                applyOpticsToHud(false, true);
            } else if (!stepSnap.secondaryAim && prevSecondaryAim_ && opticsScopeActive_) {
                opticsScopeActive_ = false;
                applyOpticsToHud(opticsBinocActive_, false);
            }
            prevSecondaryAim_ = stepSnap.secondaryAim;

            if (!hasPrevToggleState_) {
                prevToggleEquip_ = stepSnap.equipmentActive;
                prevToggleRadar_ = stepSnap.radarEnabled;
                hasPrevToggleState_ = true;
            } else {
                if (stepSnap.equipmentActive != prevToggleEquip_) {
                    toggleOpticsBinoculars();
                    prevToggleEquip_ = stepSnap.equipmentActive;
                }
                if (stepSnap.radarEnabled != prevToggleRadar_) {
                    triggerCallBox();
                    prevToggleRadar_ = stepSnap.radarEnabled;
                }
            }
        } else {
            prevSecondaryAim_ = false;
            hasPrevToggleState_ = false;
        }

        const float walkSens = zoneWalk_->controller().config().ground.mouseSensitivity;
        const GroundWalkInput walkIn = toGroundWalkInput(stepSnap, walkSens);
        const ZoneWalkFrame walkFrame =
            zoneWalk_->stepGround(walkIn, static_cast<float>(fixedDtSeconds));

        FieldTickInput tickIn{};
        tickIn.weapon = toFieldWeaponInput(stepSnap, combinedInput.focused, stepZoomDelta);
        if (!allowScopeAim_) {
            tickIn.weapon.aimHeld = false;
        }
        if (!allowSprint_) {
            tickIn.walk.sprint = false;
            if (tickIn.walk.stance == pp::input::WalkStance::Sprint) {
                tickIn.walk.stance = pp::input::WalkStance::Normal;
            }
        }
        tickIn.focused = combinedInput.focused && !snap.released;
        tickIn.requestExtract = requestExtract;
        tickIn.requestAbort = requestAbort;

        lastFieldTick = fieldRuntime_->stepWithWalkFrame(
            walkFrame,
            zoneWalk_->controller().state().stance,
            zoneWalk_->sampler(),
            tickIn,
            static_cast<float>(fixedDtSeconds));
        fieldStepped = true;

        if (visualSessionInitialized_) {
            if (lastFieldTick.sim.weapon.shotResolved) {
                pp::visuals::fireSessionWeapon(visualSession_);
                const std::array<float, 3> muzzlePos = {
                    walkFrame.cameraPose.eye.x,
                    walkFrame.cameraPose.eye.y,
                    walkFrame.cameraPose.eye.z,
                };
                pp::visuals::emitWeaponFireFx(
                    visualSession_, "rifle", muzzlePos, zoneWalk_->controller().state().yaw);
            }
            if (lastFieldTick.sim.weapon.reloadStarted) {
                pp::visuals::reloadSessionWeapon(visualSession_);
            }
        }

        if (lastFieldTick.mission.status != MissionStatus::Active &&
            host_.driver().controller().shell().router().state() == AppState::LiveHunt) {
            host_.driver().controller().shell().router().completeHunt(fieldRuntime_->summary());
            host_.driver().controller().syncAfterExternalTransition();
            missionCompleted = true;
        }
    };

    // Route combinedInput directly through ShellSessionDriver so injected/XInput state
    // drives AppShellWin32Host identically whether or not a raw Win32 message arrived.
    // Capture the full ShellSessionStepReport so ShellAudioCueTracker receives menu,
    // settings, loading, and restart edges instead of losing them.
    host_.consumePendingWindowEvents(out.hostReport);
    out.hostReport.session = host_.driver().advanceFrame(
        safeDt,
        combinedInput,
        onFixedStep,
        zoomFactor,
        extSensScale,
        hoveredMenuIndex,
        menuConfirmClick);

    out.hostReport.pace = host_.hostSession().frameLimiter.evaluate(safeWork);
    host_.recordFrameBudget(out.hostReport.pace, out.hostReport.session.controller.stateAfter);
    out.hostReport.shouldQuit = host_.shouldQuit();

    out.stateAfter = out.hostReport.session.controller.stateAfter;
    if (!canDriveField || out.stateAfter != AppState::LiveHunt || !combinedInput.focused ||
        host_.driver().controller().isSettingsOpen()) {
        prevSecondaryAim_ = false;
        hasPrevToggleState_ = false;
        clearCarriedInput();
        if (opticsScopeActive_) {
            opticsScopeActive_ = false;
            applyOpticsToHud(opticsBinocActive_, false);
        }
    } else if (!fieldStepped && !out.hostReport.session.controller.frame.inputReleased) {
        // Carry one-shot look/reload deltas across 0-substep high-refresh frames
        // (120/144/240 Hz) so mouse look feels responsive and R reload isn't dropped.
        const FrameInputSnapshot& frameSnap = out.hostReport.session.controller.frame.input;
        const float curYaw = std::isfinite(frameSnap.lookYawDeltaRad) ? frameSnap.lookYawDeltaRad : 0.0f;
        const float curPitch = std::isfinite(frameSnap.lookPitchDeltaRad) ? frameSnap.lookPitchDeltaRad : 0.0f;
        const float nextYaw = carriedLookYawRad_ + curYaw;
        const float nextPitch = carriedLookPitchRad_ + curPitch;
        carriedLookYawRad_ = std::isfinite(nextYaw) ? nextYaw : 0.0f;
        carriedLookPitchRad_ = std::isfinite(nextPitch) ? nextPitch : 0.0f;
        carriedReloadPressed_ = carriedReloadPressed_ || frameSnap.reloadPressed;
    }
    out.fieldStepped = fieldStepped;
    out.missionCompletedThisFrame = missionCompleted;
    out.fieldTick = std::move(lastFieldTick);
    out.opticsBinocActive = opticsBinocActive_;
    out.opticsScopeActive = opticsScopeActive_;
    out.callBoxTriggered = pendingCallBoxTrigger_;
    pendingCallBoxTrigger_ = false;

    // Collect shell audio cues (state transitions, menu nav, settings, loading).
    out.shellAudioCues = audioCueTracker_.collectAndRecord(host_.driver(), out.hostReport.session);

    // Step real AudioHudSession with live snapshot from FieldRuntime + ZoneWalkSession.
    const pp::hud::HudSnapshot hudSnap = buildCurrentHudSnapshot();
    pp::hud::HudRuntimeInputs hudInputs{};
    pp::audio::HudAudioTriggers audioTriggers{};
    const float eyeHeight = zoneWalk_ != nullptr ? zoneWalk_->currentFrame().cameraPose.eye.y : 0.0f;
    out.audioHud = audioHudSession_->step(hudSnap, safeDt, hudInputs, audioTriggers, eyeHeight);
    out.callBoxEventsForwarded = out.audioHud.callBoxSoundEvents.size();

    if (config_.onAudioStep) {
        config_.onAudioStep(out.audioHud, out.shellAudioCues);
    }

    // Export ShellHudViewState for UI/overlay layers.
    out.shellHud = buildShellHudViewState(host_.driver(), config_.promptDevice);

    // Step live ZoneVisualSession during active LiveHunt (paused during PauseMenu/Settings/etc.).
    if (visualSessionInitialized_) {
        if (out.stateAfter == AppState::LiveHunt && !host_.driver().controller().isSettingsOpen()) {
            std::array<float, 3> cameraPos = {0.0f, 0.0f, 0.0f};
            if (zoneWalk_ != nullptr) {
                const auto& eye = zoneWalk_->currentFrame().cameraPose.eye;
                cameraPos = {eye.x, eye.y, eye.z};
            }
            const float opticsIntensity = (opticsBinocActive_ || opticsScopeActive_) ? 1.0f : 0.0f;
            lastVisualSubmission_ = pp::visuals::stepZoneVisualFrame(
                visualSession_,
                static_cast<float>(safeDt),
                windState_,
                {},
                {},
                1.0f,
                nullptr,
                todMinutesPerSecond_,
                cameraPos,
                opticsIntensity,
                15.0f);
            out.visualStepped = true;
            out.visualSnapshot = pp::visuals::snapshotSessionRuntime(visualSession_);
            out.visualSummary = pp::visuals::summarizeSessionSubmission(*lastVisualSubmission_);
        } else {
            out.visualStepped = false;
            out.visualSnapshot = pp::visuals::snapshotSessionRuntime(visualSession_);
        }
    }

    // Release cursor clip cleanly on Pause, Alt-Tab/focus loss, Settings, or Exit.
    updateCursorClipState(combinedInput.focused);
    out.cursorClipped = cursorClipped_;
    out.exitRequested = host_.shouldQuit();

    if (config_.onRenderFrame) {
        const pp::visuals::VisualDrawSubmission* submission =
            lastVisualSubmission_.has_value() ? &(*lastVisualSubmission_) : nullptr;
        config_.onRenderFrame(out, submission);
    }

    ++framesExecuted_;
    lastFrame_ = out;
    return out;
}

LiveGameHostResult LiveGameHost::shutdown(bool persistSettings) {
    LiveGameHostResult res{};
    res.started = initialized_;
    res.framesExecuted = framesExecuted_;
    res.startupSummary = startupSummary_;
    res.warnings = warnings_;

    modalLoopCursorReleased_ = false;
    updateCursorClipState(false);
    clearCarriedInput();
#ifdef _WIN32
    unbindWin32Window();
#endif

    if (initialized_) {
        const bool ok = host_.shutdown(persistSettings);
        res.savedSettings = persistSettings && ok;
        res.shutdownSummary = host_.lastShutdownSummary();
        res.finalState = host_.driver().controller().shell().router().state();
        initialized_ = false;
    } else {
        res.finalState = AppState::Exiting;
    }

    if (visualSessionInitialized_) {
        pp::visuals::resetZoneVisualRuntime(visualSession_);
        visualSessionInitialized_ = false;
    }
    lastVisualSubmission_.reset();
    audioHudSession_->reset();
    fieldRuntime_.reset();
    zoneWalk_.reset();
    return res;
}

std::optional<pp::ui::HuntLaunchDescriptor> LiveGameHost::buildActiveLaunchDescriptor(
    const std::string& hunterName) const {
    const auto& ctl = host_.driver().controller();
    const auto& selected = ctl.shell().router().selectedContract();
    if (!selected.valid()) {
        return std::nullopt;
    }
    const ContractCatalogEntry* entry = findContractById(ctl.catalog(), selected.contractId);
    pp::ui::HuntBriefingData briefing{};
    briefing.hunterName = hunterName;
    briefing.contractObjectName = entry != nullptr ? entry->selection.contractId : selected.contractId;
    briefing.contractDisplayName = entry != nullptr ? entry->selection.title : selected.title;
    briefing.mapName = entry != nullptr ? entry->selection.zoneFile : selected.zoneFile;
    if (entry != nullptr) {
        briefing.timeOfDay = entry->timeOfDay;
        briefing.winTimeSeconds = entry->winTimeSeconds;
    }

    pp::ui::SettingsSnapshot settings{};
    settings.fov = static_cast<std::int32_t>(
        std::lround(host_.driver().controller().shell().display().verticalFovDegrees));
    settings.autoReloadEnabled =
        host_.driver().controller().shell().controls().settings().autoReload;

    return pp::ui::CareerSessionBridge::buildDescriptor(briefing, nullptr, &settings);
}

LiveGameHostResult RunLiveGameHost(const LiveGameHostConfig& config) {
    LiveGameHost host;
    std::string err;
    if (!host.startup(config, &err)) {
        LiveGameHostResult fail{};
        fail.exitCode = 1;
        fail.started = false;
        fail.error = std::move(err);
        return fail;
    }
    if (host.exitEarly()) {
        LiveGameHostResult done{};
        done.exitCode = 0;
        done.started = false;
        done.exitEarly = true;
        done.startupSummary = host.host().hostSession().startup.message;
        return done;
    }

    const std::size_t limit = config.maxFrames;
    double prevWorkSeconds = 0.0;
    auto prevFrameStart = std::chrono::steady_clock::now();
    for (std::size_t i = 0; limit == 0 || i < limit; ++i) {
        const auto frameStart = std::chrono::steady_clock::now();
        double frameDt = host.host().driver().controller().shell().display().refreshHz > 0
                             ? 1.0 / static_cast<double>(
                                         host.host().driver().controller().shell().display().refreshHz)
                             : (1.0 / 60.0);
        if (!config.headless && i > 0) {
            const double measuredDt =
                std::chrono::duration<double>(frameStart - prevFrameStart).count();
            if (std::isfinite(measuredDt) && measuredDt > 0.0) {
                frameDt = measuredDt;
            }
        }
        prevFrameStart = frameStart;
#ifdef _WIN32
        if (!config.headless) {
            host.host().pumpPendingMessages(nullptr, true);
        }
#endif
        const LiveGameHostFrameResult step = host.stepFrame(frameDt, prevWorkSeconds);
        const auto frameEnd = std::chrono::steady_clock::now();
        const double workSeconds =
            std::chrono::duration<double>(frameEnd - frameStart).count();
        prevWorkSeconds = (std::isfinite(workSeconds) && workSeconds > 0.0) ? workSeconds : 0.0;
#ifdef _WIN32
        if (!config.headless) {
            const FramePaceDecision pace =
                host.host().hostSession().frameLimiter.evaluate(prevWorkSeconds);
            AppShellWin32Host::paceFrame(pace);
        }
#endif
        if (step.exitRequested) {
            break;
        }
    }

    return host.shutdown(config.persistSettingsOnShutdown);
}

} // namespace pp::app
