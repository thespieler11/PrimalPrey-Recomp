#include "app/app_shell.hpp"
#include "app/app_settings.hpp"
#include "app/field_session_bridge.hpp"
#include "app/win32_display.hpp"
#include "core/sss.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int gFailures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL [line " << line << "]: " << expr << "\n";
        ++gFailures;
    }
}

bool approxEq(double a, double b, double eps = 1e-4) {
    return std::fabs(a - b) <= eps;
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testRouterLifecycleAndInvariants() {
    using namespace pp::app;
    GameStateRouter router;

    CHECK(router.state() == AppState::MainMenu);
    CHECK(!router.shouldStepSimulation());
    CHECK(!router.isExiting());
    CHECK(std::strcmp(appStateLayoutTag(AppState::MainMenu), "screen:mainmenu") == 0);
    CHECK(std::strcmp(appStateLayoutTag(AppState::ContractBriefing), "gameinfo:missiondialog") == 0);
    CHECK(std::strcmp(appStateLayoutTag(AppState::Loading), "screen:loading_screen") == 0);
    CHECK(std::strcmp(appStateLayoutTag(AppState::TrophySummary), "gameinfo:trophydialog") == 0);

    // Invalid direct transitions from MainMenu.
    CHECK(router.requestPause() == TransitionResult::InvalidTransition);
    CHECK(router.resume() == TransitionResult::InvalidTransition);
    CHECK(router.completeLoad() == TransitionResult::InvalidTransition);
    CHECK(router.completeHunt(pp::HuntSummary{}) == TransitionResult::InvalidTransition);
    CHECK(router.startLoad() == TransitionResult::MissingContract);

    // Missing contract fields rejected.
    ContractSelection bad{};
    bad.contractId = "m1";
    CHECK(router.selectContract(bad) == TransitionResult::MissingContract);

    // Valid contract -> briefing.
    ContractSelection good{};
    good.contractId = "mission_01";
    good.title = "First Hunt";
    good.zoneFile = "cretaceous13.zon";
    good.missionIndex = 0;
    CHECK(router.selectContract(good) == TransitionResult::Ok);
    CHECK(router.state() == AppState::ContractBriefing);
    CHECK(router.selectedContract().zoneFile == "cretaceous13.zon");

    // Start load -> fail load -> retry -> complete load.
    CHECK(router.startLoad() == TransitionResult::Ok);
    CHECK(router.state() == AppState::Loading);
    router.setLoadProgress(1.5f);
    CHECK(approxEq(router.loadProgress(), 1.0));
    CHECK(router.failLoad("simulated IO error") == TransitionResult::Ok);
    CHECK(router.state() == AppState::ContractBriefing);
    CHECK(router.lastError() == "simulated IO error");

    CHECK(router.startLoad() == TransitionResult::Ok);
    CHECK(router.completeLoad() == TransitionResult::Ok);
    CHECK(router.state() == AppState::LiveHunt);
    CHECK(router.shouldStepSimulation());
    CHECK(router.consumeInputRelease()); // leaving Loading / entering LiveHunt clears pending flag

    // Step in LiveHunt.
    auto info = router.step(1.0 / 60.0);
    CHECK(info.shouldStepSim);
    CHECK(!info.releaseInputs);
    CHECK(router.ticksInState() == 1);

    // Pause -> Resume.
    CHECK(router.requestPause() == TransitionResult::Ok);
    CHECK(router.state() == AppState::PauseMenu);
    CHECK(!router.shouldStepSimulation());
    CHECK(router.consumeInputRelease());
    CHECK(router.requestPause() == TransitionResult::IgnoredSameState);
    CHECK(router.resume() == TransitionResult::Ok);
    CHECK(router.state() == AppState::LiveHunt);

    // Restart from LiveHunt -> Loading -> LiveHunt.
    CHECK(router.restartHunt() == TransitionResult::Ok);
    CHECK(router.state() == AppState::Loading);
    CHECK(router.completeLoad() == TransitionResult::Ok);
    CHECK(router.state() == AppState::LiveHunt);

    // Complete hunt -> TrophySummary with HuntSummary copy.
    pp::HuntSummary summary{};
    summary.missionId = "mission_01";
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 1250;
    CHECK(router.completeHunt(summary) == TransitionResult::Ok);
    CHECK(router.state() == AppState::TrophySummary);
    CHECK(router.hasSummary());
    CHECK(router.lastSummary().earnedReward == 1250);
    CHECK(router.lastSummary().missionId == "mission_01");

    // Back to menu -> Exit (terminal).
    CHECK(router.backToMenu() == TransitionResult::Ok);
    CHECK(router.state() == AppState::MainMenu);
    CHECK(router.requestExit() == TransitionResult::Ok);
    CHECK(router.isExiting());
    CHECK(router.requestExit() == TransitionResult::TerminalState);
    CHECK(router.backToMenu() == TransitionResult::TerminalState);
    CHECK(router.selectContract(good) == TransitionResult::TerminalState);
    CHECK(!router.history().empty());
}

void testBindingsAndSensitivityControls() {
    using namespace pp::app;
    ControlsState controls;

    // Default bindings conflict-free rebind.
    controls.bindings().bindKey(AppAction::Reload, AppKey::E, false);
    CHECK(controls.bindings().get(AppAction::Reload).primaryKey == AppKey::E);
    CHECK(controls.bindings().get(AppAction::ToggleEquipment).secondaryKey == AppKey::None);
    controls.bindings().resetDefaults();
    CHECK(controls.bindings().get(AppAction::Reload).primaryKey == AppKey::R);

    // Movement + diagonal normalization + opposing cancellation.
    RawFrameInput raw{};
    raw.setKey(AppKey::W);
    raw.setKey(AppKey::D);
    auto snap = controls.update(raw, 1.0 / 60.0);
    CHECK(approxEq(std::hypot(snap.moveRight, snap.moveForward), 1.0, 1e-5));
    CHECK(snap.moveRight > 0.7f && snap.moveForward > 0.7f);

    raw.setKey(AppKey::A);
    snap = controls.update(raw, 1.0 / 60.0);
    CHECK(approxEq(snap.moveRight, 0.0));
    CHECK(approxEq(snap.moveForward, 1.0));

    // Invert-Y and scope-zoom sensitivity scaling.
    SensitivitySettings sens{};
    sens.mouseYawDegPerCount = 0.1f;
    sens.mousePitchDegPerCount = 0.1f;
    sens.invertMouseY = true;
    sens.scopeZoomSensMultiplier = 0.5f;
    sens.toggleCrouch = true;
    sens.toggleSprint = true;
    controls.setSettings(sens);

    RawFrameInput look{};
    look.mouseDeltaX = 100.0f;
    look.mouseDeltaY = 50.0f;
    const auto unzoomed = controls.update(look, 1.0 / 60.0, true, 1.0f);
    CHECK(approxEq(unzoomed.lookYawDeltaRad, 10.0 * kDegToRad, 1e-5));
    CHECK(approxEq(unzoomed.lookPitchDeltaRad, -5.0 * kDegToRad, 1e-5));

    look.setMouse(AppMouseBtn::Right, true);
    const auto zoomed = controls.update(look, 1.0 / 60.0, true, 0.5f);
    // 0.5 (scopeZoomSensMultiplier) * 0.5 (externalZoomScale) = 0.25x
    CHECK(approxEq(zoomed.lookYawDeltaRad, 2.5 * kDegToRad, 1e-5));
    CHECK(approxEq(zoomed.lookPitchDeltaRad, -1.25 * kDegToRad, 1e-5));

    // Toggle sprint then toggle crouch -> crouch overrides sprint.
    RawFrameInput stance{};
    stance.setKey(AppKey::LeftShift, true);
    snap = controls.update(stance, 1.0 / 60.0);
    CHECK(snap.sprint && !snap.crouch);

    stance.setKey(AppKey::LeftShift, false);
    stance.setKey(AppKey::LeftCtrl, true);
    snap = controls.update(stance, 1.0 / 60.0);
    CHECK(snap.crouch && !snap.sprint);

    // Weapon slots + wrap-around next/prev + radar/equipment toggles.
    RawFrameInput util{};
    util.setKey(AppKey::Digit6, true);
    snap = controls.update(util, 1.0 / 60.0);
    CHECK(snap.activeWeaponSlot == 6);

    util = RawFrameInput{};
    util.setKey(AppKey::BracketRight, true);
    snap = controls.update(util, 1.0 / 60.0);
    CHECK(snap.activeWeaponSlot == 1);

    util = RawFrameInput{};
    util.setKey(AppKey::BracketLeft, true);
    snap = controls.update(util, 1.0 / 60.0);
    CHECK(snap.activeWeaponSlot == 6);

    util = RawFrameInput{};
    util.setKey(AppKey::M, true);
    util.setKey(AppKey::Q, true);
    snap = controls.update(util, 1.0 / 60.0);
    CHECK(!snap.radarEnabled);
    CHECK(snap.equipmentActive);

    // Focus loss releases held inputs and latched stance.
    RawFrameInput unfocused{};
    unfocused.focused = false;
    unfocused.setKey(AppKey::W, true);
    snap = controls.update(unfocused, 1.0 / 60.0);
    CHECK(snap.released);
    CHECK(approxEq(snap.moveForward, 0.0));
    CHECK(!controls.crouchLatched());
    CHECK(!controls.sprintLatched());
    // Persistent radar/weapon slot preferences survive focus loss.
    CHECK(!snap.radarEnabled);
    CHECK(snap.activeWeaponSlot == 6);
}

void testDisplayAndHighRefreshClock() {
    using namespace pp::app;

    DisplayConfig cfg{};
    cfg.width = 1920;
    cfg.height = 1080;
    cfg.refreshHz = 144;
    cfg.mode = DisplayMode::BorderlessFullscreen;
    cfg.verticalFovDegrees = 60.0f;
    cfg = sanitizeDisplayConfig(cfg);

    CHECK(cfg.isBorderless());
    CHECK(cfg.isHighRefresh());
    CHECK(approxEq(cfg.aspectRatio(), 16.0 / 9.0, 1e-4));
    CHECK(cfg.horizontalFovDegrees() > 91.0f && cfg.horizontalFovDegrees() < 92.0f);

    const float z2 = zoomedVerticalFovDegrees(60.0f, 2.0f);
    CHECK(z2 > 32.0f && z2 < 33.0f);

    // Sanitization bounds.
    DisplayConfig bad{};
    bad.width = -1;
    bad.height = 10;
    bad.refreshHz = 5;
    bad.verticalFovDegrees = 200.0f;
    bad.nearClip = -3.0f;
    bad.farClip = 0.0f;
    bad = sanitizeDisplayConfig(bad);
    CHECK(bad.width == 320);
    CHECK(bad.height == 200);
    CHECK(bad.refreshHz == 24);
    CHECK(approxEq(bad.verticalFovDegrees, 120.0));
    CHECK(bad.nearClip >= 0.01f);
    CHECK(bad.farClip > bad.nearClip);

    // High-refresh fixed timestep across 60 / 120 / 144 / 240 Hz.
    for (int hz : kStandardRefreshRatesHz) {
        SimulationClock clock;
        const double frameDt = 1.0 / static_cast<double>(hz);
        int totalSteps = 0;
        for (int i = 0; i < hz; ++i) {
            const auto res = clock.advance(frameDt);
            CHECK(res.interpolationAlpha >= 0.0 && res.interpolationAlpha < 1.0);
            CHECK(!res.droppedTime);
            totalSteps += res.stepsToRun;
        }
        // Over exactly 1.0 second, fixed 60 Hz sim runs 59 or 60 steps (fp drift tolerance).
        CHECK(totalSteps >= 59 && totalSteps <= 60);
    }

    // Hitch clamping & pause/focus residual clear.
    SimulationClock hitchClock;
    const auto hitch = hitchClock.advance(2.5);
    CHECK(hitch.droppedTime);
    CHECK(approxEq(hitch.clampedDtSeconds, 0.1));
    CHECK(hitch.stepsToRun == 6);

    hitchClock.setPaused(true);
    const auto pausedRes = hitchClock.advance(0.5);
    CHECK(pausedRes.stepsToRun == 0);
    CHECK(approxEq(hitchClock.accumulatorSeconds(), 0.0));
    hitchClock.setPaused(false);
    const auto resumeRes = hitchClock.advance(0.0);
    CHECK(resumeRes.stepsToRun == 0);

    // Shortest-arc angle interpolation across +-pi.
    const float a0 = static_cast<float>(kPi - 0.1);
    const float a1 = static_cast<float>(-kPi + 0.1);
    const float mid = interpolateAngleRad(a0, a1, 0.5);
    CHECK(approxEq(std::fabs(mid), kPi, 1e-4));
}

void testAppShellIntegration() {
    using namespace pp::app;
    AppShell shell;

    ContractSelection c{};
    c.contractId = "hunt_test";
    c.title = "Shell Test";
    c.zoneFile = "cretaceous13.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    int steps = 0;
    RawFrameInput input{};
    input.setKey(AppKey::W, true);
    auto rep = shell.advanceFrame(1.0 / 30.0, input, [&](double, const FrameInputSnapshot& s) {
        CHECK(s.moveForward > 0.9f);
        ++steps;
    }, 2.0f, 0.5f);
    CHECK(rep.state == AppState::LiveHunt);
    CHECK(rep.stepsExecuted == 2);
    CHECK(steps == 2);
    CHECK(rep.effectiveVerticalFovDeg < 35.0f);

    // Pressing Escape toggles PauseMenu and releases input.
    RawFrameInput pauseIn{};
    pauseIn.setKey(AppKey::Escape, true);
    pauseIn.setKey(AppKey::W, true);
    rep = shell.advanceFrame(1.0 / 30.0, pauseIn, [&](double, const FrameInputSnapshot&) {
        ++steps;
    });
    CHECK(rep.state == AppState::PauseMenu);
    CHECK(rep.stepsExecuted == 0);
    CHECK(rep.inputReleased);
    CHECK(steps == 2);

    // Escape again resumes LiveHunt (no stale steps).
    RawFrameInput resumeIn{};
    resumeIn.setKey(AppKey::Escape, true);
    rep = shell.advanceFrame(1.0 / 60.0, resumeIn, [&](double, const FrameInputSnapshot&) {
        ++steps;
    });
    CHECK(rep.state == AppState::LiveHunt);
    CHECK(rep.stepsExecuted == 1);

    // Focus loss freezes clock and releases inputs.
    RawFrameInput unfocused{};
    unfocused.focused = false;
    unfocused.setKey(AppKey::W, true);
    rep = shell.advanceFrame(0.05, unfocused, [&](double, const FrameInputSnapshot&) {
        ++steps;
    });
    CHECK(rep.stepsExecuted == 0);
    CHECK(rep.inputReleased);
}

void testCorpusMissionFlow(const std::string& sssRoot) {
    using namespace pp::app;
    const std::filesystem::path missionsPath = std::filesystem::path(sssRoot) / "Missions.sss";
    std::ifstream inFile(missionsPath);
    CHECK(inFile.is_open());
    if (!inFile.is_open()) {
        std::cerr << "Failed to open Missions.sss: " << missionsPath.string() << "\n";
        return;
    }
    std::ostringstream buf;
    buf << inFile.rdbuf();
    const auto doc = pp::sss::parse(buf.str());
    CHECK(!doc.objects().empty());

    std::string zoneName = "cretaceous13.zon";
    std::string missionName = doc.objects().front().name;
    for (const auto& obj : doc.objects()) {
        if (!obj.name.empty()) {
            missionName = obj.name;
            break;
        }
    }

    AppShell shell;
    ContractSelection c{};
    c.contractId = missionName;
    c.title = missionName;
    c.zoneFile = zoneName;
    c.missionIndex = 0;

    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    int steps = 0;
    RawFrameInput in{};
    in.setKey(AppKey::W, true);
    for (int i = 0; i < 6; ++i) {
        auto rep = shell.advanceFrame(1.0 / 60.0, in, [&](double, const FrameInputSnapshot&) {
            ++steps;
        });
        CHECK(rep.state == AppState::LiveHunt);
    }
    CHECK(steps >= 5);

    pp::HuntSummary summary{};
    summary.missionId = missionName;
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 500;
    CHECK(shell.router().completeHunt(summary) == TransitionResult::Ok);
    CHECK(shell.router().state() == AppState::TrophySummary);
    CHECK(shell.router().requestExit() == TransitionResult::Ok);
    CHECK(shell.router().isExiting());
}

} // namespace

void testAppSettingsRoundTripAndSanitization() {
    using namespace pp::app;

    AppShell shell;
    DisplayConfig cfg{};
    cfg.width = 1920;
    cfg.height = 1080;
    cfg.refreshHz = 144;
    cfg.mode = DisplayMode::Windowed;
    cfg.vsync = false;
    cfg.verticalFovDegrees = 75.0f;
    cfg.nearClip = 0.25f;
    cfg.farClip = 2000.0f;
    cfg.aspectOverride = 1.777778f;
    shell.setDisplay(cfg);

    SensitivitySettings sens{};
    sens.mouseYawDegPerCount = 0.12f;
    sens.mousePitchDegPerCount = 0.10f;
    sens.invertMouseY = true;
    sens.invertStickY = true;
    sens.stickYawDegPerSec = 240.0f;
    sens.stickPitchDegPerSec = 150.0f;
    sens.moveDeadzone = 0.15f;
    sens.lookDeadzone = 0.12f;
    sens.scopeZoomSensMultiplier = 0.35f;
    sens.toggleCrouch = true;
    sens.toggleSprint = true;
    sens.autoReload = false;
    shell.controls().setSettings(sens);

    shell.controls().bindings().bindKey(AppAction::Reload, AppKey::F, false);
    shell.controls().bindings().bindMouse(AppAction::PrimaryFire, AppMouseBtn::Left);
    shell.controls().bindings().bindPad(AppAction::Crouch, AppPadBtn::R3);

    const AppSettings captured = captureSettings(shell);
    const std::string text = serializeAppSettings(captured);
    CHECK(text.find("cl_fov=75.000000") != std::string::npos);
    CHECK(text.find("game_autoreload=false") != std::string::npos);
    CHECK(text.find("Reload=F,None,None,West") != std::string::npos);

    AppSettings loaded{};
    const auto parseRes = parseAppSettings(text, loaded);
    CHECK(parseRes.ok);
    CHECK(parseRes.malformedLines == 0);
    CHECK(parseRes.ignoredKeys == 0);
    CHECK(parseRes.appliedKeys > 20);

    AppShell restored;
    applySettings(restored, loaded);
    CHECK(restored.display().width == 1920);
    CHECK(restored.display().height == 1080);
    CHECK(restored.display().refreshHz == 144);
    CHECK(restored.display().mode == DisplayMode::Windowed);
    CHECK(!restored.display().vsync);
    CHECK(approxEq(restored.display().verticalFovDegrees, 75.0));
    CHECK(approxEq(restored.controls().settings().mouseYawDegPerCount, 0.12));
    CHECK(restored.controls().settings().invertMouseY);
    CHECK(restored.controls().settings().toggleCrouch);
    CHECK(!restored.controls().settings().autoReload);
    CHECK(restored.controls().bindings().get(AppAction::Reload).primaryKey == AppKey::F);
    CHECK(restored.controls().bindings().get(AppAction::Crouch).pad == AppPadBtn::R3);

    // Corrupted / out-of-range values should sanitize cleanly and count malformed/ignored lines.
    const std::string badText =
        "# comment\n"
        "not_a_kv_line\n"
        "[display]\n"
        "width=10\n"
        "height=99999\n"
        "refreshHz=999\n"
        "cl_fov=200\n"
        "unknown_key=123\n"
        "[sensitivity]\n"
        "mouseYawDegPerCount=99.0\n"
        "moveDeadzone=0.99\n"
        "[bindings]\n"
        "Pause=BogusKey,None,None,None\n";
    AppSettings sanitized{};
    const auto badRes = parseAppSettings(badText, sanitized);
    CHECK(badRes.ok);
    CHECK(badRes.malformedLines == 1);
    CHECK(badRes.ignoredKeys == 2);
    CHECK(sanitized.display.width == 320);
    CHECK(sanitized.display.height == 16384);
    CHECK(sanitized.display.refreshHz == 500);
    CHECK(approxEq(sanitized.display.verticalFovDegrees, 120.0));
    CHECK(approxEq(sanitized.sensitivity.mouseYawDegPerCount, 2.0));
    CHECK(approxEq(sanitized.sensitivity.moveDeadzone, 0.75));
    CHECK(sanitized.bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::Escape);
}

void testWin32DisplayHelpers() {
    using namespace pp::app;

    const RectPx bounds{0, 0, 1920, 1080};
    const RectPx work{0, 0, 1920, 1040};

    DisplayConfig borderless{};
    borderless.mode = DisplayMode::BorderlessFullscreen;
    borderless.width = 1280;
    borderless.height = 720;
    const RectPx bRect = computeWindowRect(borderless, work, bounds);
    CHECK(bRect.left == 0 && bRect.top == 0 && bRect.width() == 1920 && bRect.height() == 1080);

    DisplayConfig windowed{};
    windowed.mode = DisplayMode::Windowed;
    windowed.width = 1280;
    windowed.height = 720;
    const RectPx wRect = computeWindowRect(windowed, work, bounds);
    CHECK(wRect.width() == 1280 && wRect.height() == 720);
    CHECK(wRect.left == 320 && wRect.top == 160);

    DisplayConfig oversized{};
    oversized.mode = DisplayMode::Windowed;
    oversized.width = 3840;
    oversized.height = 2160;
    const RectPx oRect = computeWindowRect(oversized, work, bounds);
    CHECK(oRect.width() == 1920 && oRect.height() == 1040);

    const std::vector<DisplayModeDesc> rawModes{
        {1920, 1080, 60, 16},
        {1920, 1080, 60, 32},
        {1920, 1080, 144, 32},
        {1280, 720, 120, 32},
        {0, 720, 60, 32},
        {1920, 1080, 60, 8},
    };
    const auto modes = dedupeDisplayModes(rawModes);
    CHECK(modes.size() == 3);
    CHECK(modes[0].width == 1280 && modes[0].refreshHz == 120);
    CHECK(modes[1].width == 1920 && modes[1].refreshHz == 60 && modes[1].bitsPerPixel == 32);
    CHECK(modes[2].width == 1920 && modes[2].refreshHz == 144);

    DisplayModeDesc best{};
    CHECK(chooseClosestDisplayMode(modes, 1920, 1080, 120, best));
    CHECK(best.width == 1920 && best.height == 1080 && best.refreshHz == 144);

    CHECK(!chooseClosestDisplayMode({}, 1920, 1080, 60, best));
}

void testAppSettingsFileRoundTrip() {
    using namespace pp::app;

    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_app_shell_settings_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    const std::filesystem::path iniPath = tmpDir / "nested" / "app_settings.ini";

    AppShell src;
    DisplayConfig cfg{};
    cfg.width = 2560;
    cfg.height = 1440;
    cfg.refreshHz = 240;
    cfg.mode = DisplayMode::BorderlessFullscreen;
    cfg.verticalFovDegrees = 80.0f;
    src.setDisplay(cfg);

    SensitivitySettings sens{};
    sens.mouseYawDegPerCount = 0.06f;
    sens.mousePitchDegPerCount = 0.05f;
    sens.invertMouseY = true;
    sens.autoReload = false;
    src.controls().setSettings(sens);
    src.controls().bindings().bindKey(AppAction::ToggleRadar, AppKey::Tab, false);

    CHECK(saveAppSettingsFile(iniPath, captureSettings(src)));
    CHECK(std::filesystem::exists(iniPath));

    AppSettings loaded{};
    const auto parseRes = loadAppSettingsFile(iniPath, loaded);
    CHECK(parseRes.ok);
    CHECK(parseRes.malformedLines == 0);
    CHECK(parseRes.ignoredKeys == 0);

    AppShell dst;
    applySettings(dst, loaded);
    CHECK(dst.display().width == 2560);
    CHECK(dst.display().height == 1440);
    CHECK(dst.display().refreshHz == 240);
    CHECK(approxEq(dst.display().verticalFovDegrees, 80.0));
    CHECK(approxEq(dst.controls().settings().mouseYawDegPerCount, 0.06));
    CHECK(dst.controls().settings().invertMouseY);
    CHECK(!dst.controls().settings().autoReload);
    CHECK(dst.controls().bindings().get(AppAction::ToggleRadar).primaryKey == AppKey::Tab);

    // Loading a missing file fails cleanly with ok == false.
    AppSettings missing{};
    const auto missingRes = loadAppSettingsFile(tmpDir / "does_not_exist.ini", missing);
    CHECK(!missingRes.ok);

    std::filesystem::remove_all(tmpDir, ec);
}

void testAppShellDiagnostics() {
    using namespace pp::app;

    AppShell shell;
    ContractSelection c{};
    c.contractId = "diag_test";
    c.title = "Diagnostics Test";
    c.zoneFile = "cretaceous13.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    auto noop = [](double, const FrameInputSnapshot&) {};

    RawFrameInput active{};
    shell.advanceFrame(1.0 / 60.0, active, noop);
    shell.advanceFrame(0.5, active, noop); // triggers droppedTime clamping to 0.1s

    RawFrameInput unfocused{};
    unfocused.focused = false;
    shell.advanceFrame(1.0 / 60.0, unfocused, noop);
    shell.advanceFrame(1.0 / 60.0, unfocused, noop); // still unfocused -> only 1 focus-loss event

    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    shell.advanceFrame(1.0 / 60.0, pauseIn, noop);

    const auto& d = shell.diagnostics();
    CHECK(d.framesProcessed == 5);
    CHECK(d.droppedTimeFrames == 1);
    CHECK(d.focusLossEvents == 1);
    CHECK(d.pauseTransitions == 1);
    CHECK(d.totalStepsExecuted >= 6);
    CHECK(d.hasDtSample);
    CHECK(d.maxClampedDtSeconds >= 0.099);
    CHECK(d.averageClampedDtSeconds() > 0.0);
    CHECK(d.averageStepsPerFrame() > 0.0);

    shell.resetDiagnostics();
    CHECK(shell.diagnostics().framesProcessed == 0);
    CHECK(!shell.diagnostics().hasDtSample);
}

void testAppShellFieldSessionBridge() {
    using namespace pp::app;

    AppShell shell;
    ContractSelection c{};
    c.contractId = "bridge_hunt";
    c.title = "Bridge Hunt";
    c.zoneFile = "cretaceous13.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "bridge_hunt";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 750;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    pp::GroundWalkState walkState{};
    pp::GroundWalkConfig walkCfg{};
    auto flatGround = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 10.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };

    // Walk forward & look right on a multi-step 1/30s frame:
    // look delta should only be applied once, movement runs both steps.
    RawFrameInput moveIn{};
    moveIn.setKey(AppKey::W, true);
    moveIn.mouseDeltaX = 100.0f;
    const auto r1 = advanceAppShellWithFieldSession(
        shell, walkState, session, 1.0 / 30.0, moveIn, flatGround, walkCfg);
    CHECK(r1.frame.state == AppState::LiveHunt);
    CHECK(r1.frame.stepsExecuted == 2);
    CHECK(r1.walkedThisFrame);
    CHECK(r1.steppedSessionThisFrame);
    CHECK(!r1.missionCompletedThisFrame);
    CHECK(walkState.z > 0.0f);
    CHECK(walkState.yaw > 0.0f);
    const float expectedYaw = 100.0f * shell.controls().settings().mouseYawDegPerCount *
                              static_cast<float>(kDegToRad);
    CHECK(approxEq(walkState.yaw, expectedYaw, 1e-4));
    CHECK(approxEq(session.player().footPosition.y, 10.0f, 1e-3));

    // Pause freezes both GroundWalk and FieldSession stepping.
    RawFrameInput pauseIn{};
    pauseIn.setKey(AppKey::Escape, true);
    const float zBeforePause = walkState.z;
    const auto rPause = advanceAppShellWithFieldSession(
        shell, walkState, session, 1.0 / 30.0, pauseIn, flatGround, walkCfg);
    CHECK(rPause.frame.state == AppState::PauseMenu);
    CHECK(!rPause.walkedThisFrame);
    CHECK(!rPause.steppedSessionThisFrame);
    CHECK(approxEq(walkState.z, zBeforePause, 1e-6));

    // Resume and abort mission -> bridge auto-transitions router to TrophySummary.
    RawFrameInput resumeIn{};
    resumeIn.setKey(AppKey::Escape, true);
    const auto rResume = advanceAppShellWithFieldSession(
        shell, walkState, session, 1.0 / 60.0, resumeIn, flatGround, walkCfg);
    CHECK(rResume.frame.state == AppState::LiveHunt);

    RawFrameInput idle{};
    const auto rEnd = advanceAppShellWithFieldSession(
        shell, walkState, session, 1.0 / 60.0, idle, flatGround, walkCfg, false, true);
    CHECK(rEnd.missionCompletedThisFrame);
    CHECK(rEnd.frame.state == AppState::TrophySummary);
    CHECK(shell.router().hasSummary());
    CHECK(shell.router().lastSummary().missionId == "bridge_hunt");
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--sss") == 0) {
        testCorpusMissionFlow(argv[2]);
    } else {
        testRouterLifecycleAndInvariants();
        testBindingsAndSensitivityControls();
        testDisplayAndHighRefreshClock();
        testAppShellIntegration();
        testAppSettingsRoundTripAndSanitization();
        testWin32DisplayHelpers();
        testAppSettingsFileRoundTrip();
        testAppShellDiagnostics();
        testAppShellFieldSessionBridge();
    }

    if (gFailures != 0) {
        std::cerr << "app_shell_tests: " << gFailures << " failure(s)\n";
        return 1;
    }
    std::cout << "app_shell_tests: OK\n";
    return 0;
}
