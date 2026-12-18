#include "app/app_shell.hpp"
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

bool near(double a, double b, double eps = 1e-4) {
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
    CHECK(near(router.loadProgress(), 1.0));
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
    CHECK(near(std::hypot(snap.moveRight, snap.moveForward), 1.0, 1e-5));
    CHECK(snap.moveRight > 0.7f && snap.moveForward > 0.7f);

    raw.setKey(AppKey::A);
    snap = controls.update(raw, 1.0 / 60.0);
    CHECK(near(snap.moveRight, 0.0));
    CHECK(near(snap.moveForward, 1.0));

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
    CHECK(near(unzoomed.lookYawDeltaRad, 10.0 * kDegToRad, 1e-5));
    CHECK(near(unzoomed.lookPitchDeltaRad, -5.0 * kDegToRad, 1e-5));

    look.setMouse(AppMouseBtn::Right, true);
    const auto zoomed = controls.update(look, 1.0 / 60.0, true, 0.5f);
    // 0.5 (scopeZoomSensMultiplier) * 0.5 (externalZoomScale) = 0.25x
    CHECK(near(zoomed.lookYawDeltaRad, 2.5 * kDegToRad, 1e-5));
    CHECK(near(zoomed.lookPitchDeltaRad, -1.25 * kDegToRad, 1e-5));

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
    CHECK(near(snap.moveForward, 0.0));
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
    CHECK(near(cfg.aspectRatio(), 16.0 / 9.0, 1e-4));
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
    CHECK(near(bad.verticalFovDegrees, 120.0));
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
    CHECK(near(hitch.clampedDtSeconds, 0.1));
    CHECK(hitch.stepsToRun == 6);

    hitchClock.setPaused(true);
    const auto pausedRes = hitchClock.advance(0.5);
    CHECK(pausedRes.stepsToRun == 0);
    CHECK(near(hitchClock.accumulatorSeconds(), 0.0));
    hitchClock.setPaused(false);
    const auto resumeRes = hitchClock.advance(0.0);
    CHECK(resumeRes.stepsToRun == 0);

    // Shortest-arc angle interpolation across +-pi.
    const float a0 = static_cast<float>(kPi - 0.1);
    const float a1 = static_cast<float>(-kPi + 0.1);
    const float mid = interpolateAngleRad(a0, a1, 0.5);
    CHECK(near(std::fabs(mid), kPi, 1e-4));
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

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--sss") == 0) {
        testCorpusMissionFlow(argv[2]);
    } else {
        testRouterLifecycleAndInvariants();
        testBindingsAndSensitivityControls();
        testDisplayAndHighRefreshClock();
        testAppShellIntegration();
    }

    if (gFailures != 0) {
        std::cerr << "app_shell_tests: " << gFailures << " failure(s)\n";
        return 1;
    }
    std::cout << "app_shell_tests: OK\n";
    return 0;
}
