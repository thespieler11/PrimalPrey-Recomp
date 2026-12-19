#include "app/app_shell.hpp"
#include "app/app_shell_win32_host.hpp"
#include "app/app_settings.hpp"
#include "app/briefing_card.hpp"
#include "app/contract_catalog.hpp"
#include "app/field_session_bridge.hpp"
#include "app/frame_limiter.hpp"
#include "app/headless_shell_runner.hpp"
#include "app/loading_coordinator.hpp"
#include "app/menu_nav.hpp"
#include "app/pause_snapshot.hpp"
#include "app/settings_menu_model.hpp"
#include "app/shell_audio_cue_bridge.hpp"
#include "app/shell_cli_args.hpp"
#include "app/shell_controller.hpp"
#include "app/shell_host_entry.hpp"
#include "app/shell_hud_bridge.hpp"
#include "app/shell_input_prompt_hints.hpp"
#include "app/shell_session_driver.hpp"
#include "app/shell_settings_presets.hpp"
#include "app/trophy_card.hpp"
#include "app/win32_display.hpp"
#include "app/win32_input.hpp"
#include "app/win32_raw_input_reg.hpp"
#include "app/win32_window_pump.hpp"
#include "core/sss.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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
    std::vector<ContractCatalogEntry> catalog;
    CHECK(loadContractCatalogFile(missionsPath, catalog));
    CHECK(!catalog.empty());
    if (catalog.empty()) {
        std::cerr << "Failed to load Missions.sss catalog: " << missionsPath.string() << "\n";
        return;
    }

    const ContractCatalogEntry* m11 = findContractById(catalog, "Mission11");
    CHECK(m11 != nullptr);
    if (m11 != nullptr) {
        CHECK(m11->selection.title == "Art Research");
        CHECK(m11->selection.zoneFile == "cretaceous13.zon");
        CHECK(m11->winWeightPounds == 4000);
        CHECK(m11->winTimeSeconds == 200);
        CHECK(!m11->trigger1.empty());
        CHECK(m11->hasParsedTrigger1);
        CHECK(m11->parsedTrigger1.species == "Gastonia");
        CHECK(m11->parsedTrigger1.pay == 300);
        CHECK(m11->parsedTrigger1.gender == "dontCare");
        CHECK(m11->parsedTrigger1.aliveRequired);
        CHECK(m11->parsedTrigger1.quantity == 1);
        CHECK(m11->parsedTrigger1.otherDinosMask == 13);
        CHECK(m11->parsedTrigger1.timeSeconds == 0);
        CHECK(m11->parsedTrigger1.special == 0);
        CHECK(m11->parsedTrigger1.missionId == 1);
        CHECK(m11->parsedTrigger1.weightReqPounds == 0);
        CHECK(!m11->parsedTrigger1.isEggMission());
        CHECK(!m11->parsedTrigger1.isPayByPound());

        const auto otherDinos = decodeOtherDinosMask(m11->parsedTrigger1.otherDinosMask);
        CHECK(otherDinos.size() == 3);
        if (otherDinos.size() == 3) {
            CHECK(otherDinos[0] == "Gastonia");
            CHECK(otherDinos[1] == "Styracosaurus");
            CHECK(otherDinos[2] == "Iguanodon");
        }
    }
    const auto gastoniaContracts = filterContractsBySpecies(catalog, "gastonia");
    CHECK(!gastoniaContracts.empty());
    bool foundM11 = false;
    for (const auto* entry : gastoniaContracts) {
        CHECK(entry->hasParsedTrigger1);
        if (entry->selection.contractId == "Mission11") {
            foundM11 = true;
        }
    }
    CHECK(foundM11);

    const auto trophyHunts = filterTrophyHunts(catalog);
    for (const auto* entry : trophyHunts) {
        CHECK(entry->isTrophyHunt);
    }
    CHECK(findContractById(catalog, "Mission") == nullptr);
    CHECK(findContractById(catalog, "RandomMission") == nullptr);

    const ContractSelection& c = (m11 != nullptr) ? m11->selection : catalog.front().selection;
    const std::string missionName = c.contractId;

    AppShell shell;
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = missionName;
    pp::FieldObjectiveSpec obj{};
    obj.id = "corpus_obj_1";
    obj.targetCount = 1u;
    obj.reward = 500;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    pp::GroundWalkState walkState{};
    pp::GroundWalkConfig walkCfg{};
    auto flatGround = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };

    int steps = 0;
    RawFrameInput in{};
    in.setKey(AppKey::W, true);
    for (int i = 0; i < 6; ++i) {
        const auto res = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, in, flatGround, walkCfg);
        CHECK(res.frame.state == AppState::LiveHunt);
        steps += res.frame.stepsExecuted;
    }
    CHECK(steps >= 5);
    CHECK(walkState.z > 0.0f);

    RawFrameInput idle{};
    const auto endRes = advanceAppShellWithFieldSession(
        shell, walkState, session, 1.0 / 60.0, idle, flatGround, walkCfg, false, true);
    CHECK(endRes.missionCompletedThisFrame);
    CHECK(shell.router().state() == AppState::TrophySummary);
    CHECK(shell.router().lastSummary().missionId == missionName);
    CHECK(shell.router().requestExit() == TransitionResult::Ok);
    CHECK(shell.router().isExiting());

    // Verify BriefingCard and full headless scripted scenario on a real corpus contract.
    if (!catalog.empty()) {
        const auto& realContract = catalog[0];
        const auto card = buildBriefingCard(realContract);
        CHECK(card.valid());
        CHECK(!formatBriefingCardText(card).empty());

        AppSettings settings{};
        settings.display.width = 1920;
        settings.display.height = 1080;
        settings.display.refreshHz = 144;
        settings.display.vsync = false;

        pp::HuntSummary summary{};
        summary.missionId = realContract.selection.contractId;
        summary.earnedReward = card.payDollars;

        HeadlessScenarioConfig scenCfg{};
        scenCfg.frameDtSeconds = 1.0 / 120.0;
        const auto scen = runHeadlessShellScenario(realContract, settings, summary, scenCfg);
        CHECK(scen.ok);
        CHECK(scen.settingsRoundTripOk);
        CHECK(scen.fixedStepsWhilePaused == 0);
        CHECK(scen.sawPauseInputRelease);
        CHECK(scen.finalState == AppState::TrophySummary);
        CHECK(scen.samplePaceDecision.active);
        CHECK(!scen.diagnosticsSummary.empty());

        // End-to-end host entry + LoadingCoordinator + ShellController corpus cycle:
        //   MainMenu/ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary -> Exiting.
        const std::string sssPathStr = missionsPath.string();
        const std::string contractIdStr = realContract.selection.contractId;
        const char* argvCorpus[] = {
            "host",
            "--sss", sssPathStr.c_str(),
            "--contract", contractIdStr.c_str(),
            "--width", "1920",
            "--height", "1080",
            "--refresh", "144",
            "--no-vsync",
            "--fps-cap", "144",
            "--fov", "70",
        };

        ShellHostSession host{};
        const auto startRes = initializeShellHost(
            host, static_cast<int>(sizeof(argvCorpus) / sizeof(argvCorpus[0])), argvCorpus);
        CHECK(startRes.ok && !startRes.exitEarly);
        CHECK(startRes.loadedCatalog);
        CHECK(startRes.selectedInitialContract);
        CHECK(host.controller.shell().router().state() == AppState::ContractBriefing);
        CHECK(host.controller.briefingCard().contractId == contractIdStr);

        CHECK(host.controller.activateMenuItemId("start_hunt"));
        CHECK(host.controller.shell().router().state() == AppState::Loading);

        LoadingCoordinator loader;
        CHECK(loader.begin(host.controller));
        CHECK(loader.advanceStage(host.controller)); // CatalogAssets
        CHECK(loader.advanceStage(host.controller)); // SessionEntities
        CHECK(loader.advanceStage(host.controller)); // Finalize
        CHECK(loader.advanceStage(host.controller)); // Completed -> LiveHunt
        CHECK(loader.isCompleted());
        CHECK(host.controller.shell().router().state() == AppState::LiveHunt);

        RawFrameInput idleIn{};
        auto noop = [](double, const FrameInputSnapshot&) {};
        for (int i = 0; i < 4; ++i) {
            host.controller.advanceFrame(1.0 / 120.0, idleIn, noop);
        }

        CHECK(host.controller.shell().router().requestPause() == TransitionResult::Ok);
        host.controller.syncAfterExternalTransition();
        CHECK(host.controller.shell().router().state() == AppState::PauseMenu);
        CHECK(host.controller.pauseSnapshot().contractId == contractIdStr);

        CHECK(host.controller.activateMenuItemId("resume"));
        CHECK(host.controller.shell().router().state() == AppState::LiveHunt);

        pp::HuntSummary hs{};
        hs.missionId = contractIdStr;
        hs.missionName = realContract.selection.title;
        hs.status = pp::MissionStatus::Succeeded;
        hs.earnedReward = card.payDollars;
        CHECK(host.controller.shell().router().completeHunt(hs) == TransitionResult::Ok);
        host.controller.syncAfterExternalTransition();
        CHECK(host.controller.shell().router().state() == AppState::TrophySummary);
        CHECK(host.controller.trophyCard().succeeded());

        CHECK(shutdownShellHost(host, false));
        CHECK(host.controller.shell().router().isExiting());
    }

    // Smoke-test ShellHudViewState + MenuNavigator across every contract in Missions.sss
    // through MainMenu -> ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> TrophySummary.
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        ShellSessionDriver driver;
        driver.controller().setCatalog(catalog);
        auto noop = [](double, const FrameInputSnapshot&) {};

        ShellHudViewState view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::MainMenu);
        CHECK(std::strcmp(view.layoutTag, "screen:mainmenu") == 0);
        CHECK(!view.menuItems.empty());

        CHECK(driver.controller().selectCatalogContractByIndex(static_cast<int>(i)));
        view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::ContractBriefing);
        CHECK(std::strcmp(view.layoutTag, "gameinfo:missiondialog") == 0);
        CHECK(view.hasActiveBriefing);
        CHECK(view.briefing.contractId == catalog[i].selection.contractId);
        CHECK(!view.briefing.title.empty());

        CHECK(driver.controller().activateMenuItemId("start_hunt"));
        CHECK(driver.beginLoad());
        view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::Loading);
        CHECK(std::strcmp(view.layoutTag, "screen:loading_screen") == 0);
        CHECK(view.loadStatus.active);

        CHECK(driver.completeLoad());
        view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::LiveHunt);
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::PauseMenu);
        CHECK(view.hasActivePause);

        pp::HuntSummary summary{};
        summary.missionId = catalog[i].selection.contractId;
        summary.missionName = catalog[i].selection.title;
        summary.mapName = catalog[i].selection.zoneFile;
        summary.status = pp::MissionStatus::Succeeded;
        CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        view = buildShellHudViewState(driver);
        CHECK(view.state == AppState::TrophySummary);
        CHECK(std::strcmp(view.layoutTag, "gameinfo:trophydialog") == 0);
        CHECK(view.hasActiveTrophy);
        CHECK(!view.trophy.missionId.empty());
        CHECK(!formatShellHudStatusLine(view).empty());
        (void)noop;
    }

    // End-to-end AppShellWin32Host::startup(--sss, --contract) corpus cycle:
    //   ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary -> shutdown.
    if (!catalog.empty()) {
        const auto& realContract = catalog[0];
        const std::string sssPathStr = missionsPath.string();
        const std::string contractIdStr = realContract.selection.contractId;
        const std::string sssArg = "--sss=" + sssPathStr;
        const std::string contractArg = "--contract=" + contractIdStr;
        const char* hostArgv[] = {
            "app_shell",
            sssArg.c_str(),
            contractArg.c_str(),
            "--preset=high_refresh_competitive",
            "--fps-cap=360",
            "--headless",
        };

        AppShellWin32Host host;
        const auto startRes = host.startup(
            static_cast<int>(sizeof(hostArgv) / sizeof(hostArgv[0])), hostArgv);
        CHECK(startRes.ok && !startRes.exitEarly && host.isInitialized());
        CHECK(startRes.loadedCatalog && startRes.selectedInitialContract);
        CHECK(startRes.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(startRes.effectiveFpsCap == 360);
        CHECK(host.frameLimiter().isActive());
        CHECK(host.frameLimiter().config().targetFps == 360);
        CHECK(host.driver().controller().shell().router().state() == AppState::ContractBriefing);
        CHECK(host.driver().controller().briefingCard().contractId == contractIdStr);

        auto noop = [](double, const FrameInputSnapshot&) {};
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().controller().shell().router().state() == AppState::Loading);
        CHECK(host.driver().loader().isActive());
        CHECK(host.driver().completeLoad());
        CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

        const auto liveRep = host.stepFrame(1.0 / 360.0, 0.001, noop);
        CHECK(liveRep.pace.active && !liveRep.pace.overBudget);
        const std::string diagLine = host.formatFrameDiagnostics(liveRep);
        CHECK(diagLine.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(diagLine.find("pace=ok(") != std::string::npos);
        CHECK(diagLine.find("LiveHunt") != std::string::npos);

        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
        CHECK(host.driver().controller().pauseSnapshot().contractId == contractIdStr);

        CHECK(host.driver().activateMenuItemId("resume"));
        CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

        pp::HuntSummary summary{};
        summary.missionId = contractIdStr;
        summary.missionName = realContract.selection.title;
        summary.status = pp::MissionStatus::Succeeded;
        CHECK(host.driver().controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        CHECK(host.driver().controller().shell().router().state() == AppState::TrophySummary);
        CHECK(host.driver().controller().trophyCard().succeeded());

        CHECK(host.shutdown(false));
        CHECK(!host.isInitialized());
        CHECK(host.lastShutdownSummary().find("settings=skipped") != std::string::npos);
    }

    // Full-cycle ShellAudioCueTracker check on a real Missions.sss contract:
    // MainMenu -> ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary
    // verifying expected cues fire and idle frames emit zero spurious cues.
    if (!catalog.empty()) {
        ShellSessionDriver driver;
        driver.controller().setCatalog(catalog);
        ShellAudioCueTracker tracker;
        tracker.reset(driver);

        auto hasCue = [](const std::vector<ShellAudioCueEvent>& cues, ShellAudioCueId id) {
            for (const auto& c : cues) {
                if (c.id == id) {
                    return true;
                }
            }
            return false;
        };

        RawFrameInput idleInput{};
        auto noopCb = [](double, const FrameInputSnapshot&) {};

        // Idle frames in MainMenu emit no cues.
        for (int i = 0; i < 3; ++i) {
            const auto step = driver.advanceFrame(1.0 / 60.0, idleInput, noopCb);
            CHECK(tracker.collect(driver, step).empty());
        }

        // MainMenu -> ContractBriefing
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        auto cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterBriefing));
        CHECK(!buildShellHudViewState(driver).promptHints.empty());
        step = driver.advanceFrame(1.0 / 60.0, idleInput, noopCb);
        CHECK(tracker.collect(driver, step).empty());

        // ContractBriefing -> Loading (auto-begins load via ShellSessionDriver)
        CHECK(driver.activateMenuItemId("start_hunt"));
        step = ShellSessionStepReport{};
        step.loadStatus = driver.loader().status();
        cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterLoading));
        CHECK(hasCue(cues, ShellAudioCueId::LoadStageAdvanced));
        CHECK(buildShellHudViewState(driver).promptHints.empty());

        // Loading -> LiveHunt
        CHECK(driver.completeLoad());
        step = ShellSessionStepReport{};
        step.loadStatus = driver.loader().status();
        cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::LoadCompleted));
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterLiveHunt));
        for (int i = 0; i < 3; ++i) {
            step = driver.advanceFrame(1.0 / 60.0, idleInput, noopCb);
            CHECK(tracker.collect(driver, step).empty());
        }

        // LiveHunt -> PauseMenu
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        step = ShellSessionStepReport{};
        step.loadStatus = driver.loader().status();
        cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterPauseMenu));
        step = driver.advanceFrame(1.0 / 60.0, idleInput, noopCb);
        CHECK(tracker.collect(driver, step).empty());

        // PauseMenu -> LiveHunt
        CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        step = ShellSessionStepReport{};
        step.loadStatus = driver.loader().status();
        cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterLiveHunt));

        // LiveHunt -> TrophySummary
        pp::HuntSummary summary{};
        summary.missionId = catalog[0].selection.contractId;
        summary.missionName = catalog[0].selection.title;
        summary.mapName = catalog[0].selection.zoneFile;
        summary.status = pp::MissionStatus::Succeeded;
        CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        step = ShellSessionStepReport{};
        step.loadStatus = driver.loader().status();
        cues = tracker.collect(driver, step);
        CHECK(hasCue(cues, ShellAudioCueId::StateEnterTrophySummary));
        step = driver.advanceFrame(1.0 / 60.0, idleInput, noopCb);
        CHECK(tracker.collect(driver, step).empty());
    }

    // Corpus ShellHostSession::startupSummary test: INI load + preset + CLI override + Missions.sss catalog.
    {
        const std::filesystem::path tempIni =
            std::filesystem::temp_directory_path() / "pp_app_shell_corpus_startup.ini";
        AppSettings seed{};
        seed.display.width = 1280;
        seed.display.height = 720;
        seed.display.refreshHz = 60;
        seed.display.verticalFovDegrees = 62.0f;
        seed.sensitivity.mouseYawDegPerCount = 0.09f;
        CHECK(saveAppSettingsFile(tempIni.string(), seed));

        const std::string iniArg = tempIni.string();
        const std::string sssArg = (std::filesystem::path(sssRoot) / "Missions.sss").string();
        const char* argv[] = {
            "app_shell_corpus",
            "--settings", iniArg.c_str(),
            "--preset", "high_refresh_competitive",
            "--width", "1920",
            "--height", "1080",
            "--fov", "70",
            "--fps-cap", "240",
            "--sss", sssArg.c_str(),
        };
        const int argc = static_cast<int>(sizeof(argv) / sizeof(argv[0]));

        ShellHostSession hostSession{};
        const ShellHostStartupResult res = initializeShellHost(hostSession, argc, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.loadedSettings);
        CHECK(res.loadedCatalog);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(hostSession.startup.startupSummary == res.startupSummary);
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("res=1920x1080@") != std::string::npos);
        CHECK(res.startupSummary.find("fov=70.0") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=240") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);
        CHECK(hostSession.controller.shell().display().width == 1920);
        CHECK(hostSession.controller.shell().display().height == 1080);
        CHECK(std::fabs(hostSession.controller.shell().display().verticalFovDegrees - 70.0f) < 1e-3f);
        CHECK(!hostSession.controller.catalog().empty());
        CHECK(shutdownShellHost(hostSession, false));
        CHECK(hostSession.controller.shell().router().isExiting());

        std::error_code ec;
        std::filesystem::remove(tempIni, ec);
    }

    // Corpus AppShellWin32Host full-cycle test with formatFrameStatusSnapshot(),
    // formatFrameDiagnostics(), and bounded ShellAudioCueTracker history.
    {
        const std::string sssArg = (std::filesystem::path(sssRoot) / "Missions.sss").string();
        const char* argv[] = {
            "app_shell_corpus",
            "--preset", "high_refresh_competitive",
            "--width", "1920",
            "--height", "1080",
            "--fov", "75",
            "--fps-cap", "120",
            "--contract", "Mission11",
            "--sss", sssArg.c_str(),
        };
        const int argc = static_cast<int>(sizeof(argv) / sizeof(argv[0]));

        AppShellWin32Host host;
        const ShellHostStartupResult startup = host.startup(argc, argv);
        CHECK(startup.ok);
        CHECK(!startup.exitEarly);
        CHECK(startup.loadedCatalog);
        CHECK(startup.selectedInitialContract);
        CHECK(host.driver().controller().shell().router().state() == AppState::ContractBriefing);

        ShellAudioCueTracker tracker;
        tracker.setMaxHistory(12);
        tracker.reset(host.driver());

        auto noop = [](double, const FrameInputSnapshot&) {};
        const std::string briefingSnap = host.formatFrameStatusSnapshot();
        CHECK(briefingSnap.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(briefingSnap.find(" || ContractBriefing") != std::string::npos);

        // ContractBriefing -> Loading (auto-started) -> LiveHunt.
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        const auto loadStep = host.stepFrame(1.0 / 120.0, 0.002, noop);
        tracker.collectAndRecord(host.driver(), loadStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::Loading);
        CHECK(host.driver().loader().isActive());
        const std::string loadDiag = host.formatFrameDiagnostics(loadStep);
        CHECK(loadDiag.find("pace=ok(") != std::string::npos);
        CHECK(loadDiag.find(" | ") != std::string::npos);
        CHECK(loadDiag.find("Loading") != std::string::npos);

        CHECK(host.driver().completeLoad());
        const auto liveStep = host.stepFrame(1.0 / 120.0, 0.003, noop);
        tracker.collectAndRecord(host.driver(), liveStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

        // LiveHunt -> PauseMenu -> Restart -> Loading -> LiveHunt.
        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        const auto pauseStep = host.stepFrame(1.0 / 120.0, 0.001, noop);
        tracker.collectAndRecord(host.driver(), pauseStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
        CHECK(host.formatFrameStatusSnapshot().find("PauseMenu") != std::string::npos);

        CHECK(host.driver().activateMenuItemId("restart_hunt"));
        const auto restartStep = host.stepFrame(1.0 / 120.0, 0.002, noop);
        tracker.collectAndRecord(host.driver(), restartStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::Loading);
        CHECK(host.driver().loader().isActive());

        CHECK(host.driver().completeLoad());
        const auto relivedStep = host.stepFrame(1.0 / 120.0, 0.002, noop);
        tracker.collectAndRecord(host.driver(), relivedStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

        // LiveHunt -> TrophySummary -> MainMenu.
        pp::HuntSummary trophy{};
        trophy.missionId = "Mission11";
        trophy.status = pp::MissionStatus::Succeeded;
        trophy.elapsedSeconds = 42.5;
        CHECK(host.driver().controller().shell().router().completeHunt(trophy) == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        const auto trophyStep = host.stepFrame(1.0 / 120.0, 0.001, noop);
        tracker.collectAndRecord(host.driver(), trophyStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::TrophySummary);
        CHECK(host.formatFrameStatusSnapshot().find("TrophySummary") != std::string::npos);

        CHECK(host.driver().resetToMainMenu());
        const auto menuStep = host.stepFrame(1.0 / 120.0, 0.001, noop);
        tracker.collectAndRecord(host.driver(), menuStep.session);
        CHECK(host.driver().controller().shell().router().state() == AppState::MainMenu);
        CHECK(host.formatFrameStatusSnapshot().find(" || MainMenu") != std::string::npos);

        CHECK(!tracker.history().empty());
        CHECK(tracker.history().size() <= 12);
        const std::string cueLog = formatShellAudioCueHistory(tracker.history(), true);
        CHECK(cueLog.find("HuntRestarted") != std::string::npos);
        CHECK(cueLog.find("StateEnterTrophySummary") != std::string::npos);
        CHECK(cueLog.find("StateEnterMainMenu") != std::string::npos);

        CHECK(host.shutdown(false));
        CHECK(host.shouldQuit());
    }

    // Corpus Win32 message teardown test: WM_SIZE + WM_DISPLAYCHANGE + WM_CLOSE
    // followed by shutdown(true) persisting updated display settings to INI.
    {
        const auto tmpIni = std::filesystem::temp_directory_path() / "pp_app_shell_corpus_wm_close.ini";
        std::error_code ec;
        std::filesystem::remove(tmpIni, ec);

        const std::string sssArg = (std::filesystem::path(sssRoot) / "Missions.sss").string();
        const std::string iniArg = tmpIni.string();
        const char* argvSave[] = {
            "app_shell_corpus",
            "--preset", "default",
            "--settings", iniArg.c_str(),
            "--contract", "Mission11",
            "--sss", sssArg.c_str(),
        };
        const int argcSave = static_cast<int>(sizeof(argvSave) / sizeof(argvSave[0]));

        AppShellWin32Host hostSave;
        const ShellHostStartupResult startSave = hostSave.startup(argcSave, argvSave);
        CHECK(startSave.ok);
        CHECK(!startSave.exitEarly);
        CHECK(startSave.loadedCatalog);
        CHECK(startSave.selectedInitialContract);

        auto noop = [](double, const FrameInputSnapshot&) {};
        const std::intptr_t lParamSize = static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(900u) << 16) | static_cast<std::uint32_t>(1600u));
        CHECK(hostSave.dispatchWindowMessage(win32_window_msg::kSize, 0, lParamSize).sizeChanged);
        CHECK(hostSave.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, lParamSize).displayChanged);
        const auto resized = hostSave.stepFrame(1.0 / 60.0, 0.004, noop);
        CHECK(resized.displayResized && resized.displayChanged);
        CHECK(resized.clientWidth == 1600 && resized.clientHeight == 900);
        CHECK(hostSave.driver().controller().shell().display().width == 1600);
        CHECK(hostSave.driver().controller().shell().display().height == 900);

        CHECK(hostSave.dispatchWindowMessage(win32_window_msg::kClose, 0, 0).closeRequested);
        const auto closed = hostSave.stepFrame(1.0 / 60.0, 0.002, noop);
        CHECK(closed.shouldQuit);
        CHECK(hostSave.shutdown(true));
        CHECK(std::filesystem::exists(tmpIni));
        CHECK(hostSave.lastShutdownSummary().find("shutdown settings=saved budget=") != std::string::npos);

        // Corpus PauseMenu -> open settings -> dirty edit -> Escape auto-revert.
        {
            ShellSessionDriver corpusDriver;
            corpusDriver.controller().setCatalog(catalog);
            CHECK(corpusDriver.controller().selectCatalogContractById(c.contractId));
            CHECK(corpusDriver.activateMenuItemId("start_hunt"));
            CHECK(corpusDriver.completeLoad());
            CHECK(corpusDriver.controller().shell().router().requestPause() == TransitionResult::Ok);
            corpusDriver.controller().syncAfterExternalTransition();

            const float origFov = corpusDriver.controller().shell().display().verticalFovDegrees;
            const bool origInvertY = corpusDriver.controller().shell().controls().settings().invertMouseY;

            CHECK(corpusDriver.openSettings());
            CHECK(corpusDriver.shouldSuppressPauseToggle());
            const auto sharedHud = buildShellHudViewState(corpusDriver);
            CHECK(sharedHud.pauseToggleSuppressed);
            CHECK(sharedHud.pauseAndCancelShareBinding);
            CHECK(sharedHud.promptBarText.find("[Esc] Close") != std::string::npos);
            CHECK(sharedHud.promptBarText.find("Suppressed") == std::string::npos);
            corpusDriver.settingsModel().setVerticalFovDegrees(origFov + 15.0f);
            corpusDriver.settingsModel().setInvertMouseY(!origInvertY);
            CHECK(corpusDriver.settingsModel().isDirty());

            RawFrameInput escDown{};
            escDown.setKey(AppKey::Escape, true);
            const auto escStep = corpusDriver.advanceFrame(1.0 / 60.0, escDown, noop);
            CHECK(escStep.controller.pauseToggleSuppressed);
            CHECK(escStep.controller.cancelled);
            CHECK(escStep.settingsSynced);
            CHECK(!corpusDriver.controller().isSettingsOpen());
            CHECK(!corpusDriver.settingsModel().isDirty());
            CHECK(corpusDriver.controller().shell().router().state() == AppState::PauseMenu);
            CHECK(approxEq(corpusDriver.controller().shell().display().verticalFovDegrees, origFov, 1e-4));
            CHECK(corpusDriver.controller().shell().controls().settings().invertMouseY == origInvertY);
        }

        // Corpus PauseMenu with distinct Pause/Cancel bindings (M/Start vs Escape/East).
        {
            ShellSessionDriver corpusDistinct;
            corpusDistinct.controller().setCatalog(catalog);
            ActionBindingTable& binds = corpusDistinct.controller().shell().controls().bindings();
            binds.bindKey(AppAction::Pause, AppKey::M, false);
            binds.bindPad(AppAction::Pause, AppPadBtn::Start);
            binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
            binds.bindPad(AppAction::Cancel, AppPadBtn::East);
            CHECK(!corpusDistinct.pauseAndCancelShareBinding());

            CHECK(corpusDistinct.controller().selectCatalogContractById(c.contractId));
            CHECK(corpusDistinct.activateMenuItemId("start_hunt"));
            CHECK(corpusDistinct.completeLoad());
            CHECK(corpusDistinct.controller().shell().router().requestPause() == TransitionResult::Ok);
            corpusDistinct.controller().syncAfterExternalTransition();

            CHECK(corpusDistinct.openSettings());
            CHECK(corpusDistinct.shouldSuppressPauseToggle());
            const auto kbHud = buildShellHudViewState(corpusDistinct, PromptDeviceFamily::KeyboardMouse);
            CHECK(kbHud.pauseToggleSuppressed);
            CHECK(!kbHud.pauseAndCancelShareBinding);
            CHECK(kbHud.promptBarText.find("[Esc] Close") != std::string::npos);
            CHECK(kbHud.promptBarText.find("[M] Pause (Suppressed)") != std::string::npos);
            const auto padHud = buildShellHudViewState(corpusDistinct, PromptDeviceFamily::Gamepad);
            CHECK(padHud.promptBarText.find("[B] Close") != std::string::npos);
            CHECK(padHud.promptBarText.find("[Start] Pause (Suppressed)") != std::string::npos);

            const float origFov = corpusDistinct.controller().shell().display().verticalFovDegrees;
            corpusDistinct.settingsModel().setVerticalFovDegrees(origFov + 12.0f);
            CHECK(corpusDistinct.settingsModel().isDirty());

            // M/Start is suppressed while pause settings overlay is open.
            RawFrameInput pauseKey{};
            pauseKey.setKey(AppKey::M, true);
            const auto pStep = corpusDistinct.advanceFrame(1.0 / 60.0, pauseKey, noop);
            CHECK(pStep.controller.pauseToggleSuppressed);
            CHECK(!pStep.controller.cancelled);
            CHECK(corpusDistinct.controller().isSettingsOpen());
            CHECK(corpusDistinct.settingsModel().isDirty());

            // East closes overlay and auto-reverts dirty edit.
            RawFrameInput cancelPad{};
            cancelPad.padConnected = true;
            cancelPad.setPad(AppPadBtn::East, true);
            const auto cStep = corpusDistinct.advanceFrame(1.0 / 60.0, cancelPad, noop);
            CHECK(cStep.controller.pauseToggleSuppressed);
            CHECK(cStep.controller.cancelled);
            CHECK(cStep.settingsSynced);
            CHECK(!corpusDistinct.controller().isSettingsOpen());
            CHECK(!corpusDistinct.settingsModel().isDirty());
            CHECK(approxEq(corpusDistinct.controller().shell().display().verticalFovDegrees, origFov, 1e-4));
        }

        // Reload persisted INI and verify resized resolution survived teardown.
        const char* argvReload[] = {
            "app_shell_corpus",
            "--settings", iniArg.c_str(),
            "--sss", sssArg.c_str(),
        };
        AppShellWin32Host hostReload;
        const ShellHostStartupResult startReload = hostReload.startup(5, argvReload);
        CHECK(startReload.ok);
        CHECK(startReload.loadedSettings);
        CHECK(hostReload.driver().controller().shell().display().width == 1600);
        CHECK(hostReload.driver().controller().shell().display().height == 900);
        CHECK(hostReload.shutdown(false));

        // Corpus-backed 144 Hz pause/resume + settings overlay dirty-revert soak.
        {
            AppShellWin32Host hostSoak;
            const char* argvSoak[] = {
                "app_shell_corpus",
                "--refresh", "144",
                "--no-vsync",
                "--sss", sssArg.c_str(),
            };
            const ShellHostStartupResult startSoak = hostSoak.startup(6, argvSoak);
            CHECK(startSoak.ok && !startSoak.exitEarly);
            CHECK(hostSoak.driver().controller().selectCatalogContractByIndex(0));
            CHECK(hostSoak.driver().activateMenuItemId("start_hunt"));
            CHECK(hostSoak.driver().completeLoad());
            hostSoak.resetBudgetStats();

            const float origFov = hostSoak.driver().controller().shell().display().verticalFovDegrees;
            const int origHz = hostSoak.driver().controller().shell().display().refreshHz;
            CHECK(origHz == 144);
            const double frameDt = 1.0 / 144.0;
            const double workDt = frameDt * 0.5;
            auto noop = [](double, const FrameInputSnapshot&) {};

            for (int cycle = 0; cycle < 3; ++cycle) {
                for (int f = 0; f < 5; ++f) {
                    const auto liveRep = hostSoak.stepFrame(frameDt, workDt, noop);
                    CHECK(liveRep.session.controller.stateAfter == AppState::LiveHunt);
                    CHECK(liveRep.pace.active && !liveRep.pace.overBudget);
                    CHECK(approxEq(liveRep.pace.targetFrameSeconds, frameDt, 1e-6));
                }

                // Pause, open settings overlay, make dirty edits, confirm footer shows diff.
                CHECK(hostSoak.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
                hostSoak.driver().controller().syncAfterExternalTransition();
                CHECK(hostSoak.driver().openSettings());
                hostSoak.driver().settingsModel().setVerticalFovDegrees(origFov + 15.0f);
                hostSoak.driver().settingsModel().setRefreshHz(240);
                CHECK(hostSoak.driver().settingsModel().isDirty());

                const std::string overlay = hostSoak.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
                CHECK(overlay.find("Apply / Revert") != std::string::npos);

                const auto pausedRep = hostSoak.stepFrame(frameDt, workDt, noop);
                CHECK(pausedRep.session.controller.stateAfter == AppState::PauseMenu);
                CHECK(pausedRep.session.controller.frame.stepsExecuted == 0);

                // Cancel (Escape) closes settings overlay and auto-reverts dirty edits.
                (void)hostSoak.dispatchWindowMessage(win32_msg::kKeyDown, 0x1Bu, 0);
                const auto cancelRep = hostSoak.stepFrame(frameDt, workDt, noop);
                CHECK(cancelRep.session.settingsSynced);
                CHECK(!hostSoak.driver().controller().isSettingsOpen());
                CHECK(!hostSoak.driver().settingsModel().isDirty());
                CHECK(approxEq(hostSoak.driver().controller().shell().display().verticalFovDegrees, origFov, 1e-4));
                CHECK(hostSoak.driver().controller().shell().display().refreshHz == origHz);
                (void)hostSoak.dispatchWindowMessage(win32_msg::kKeyUp, 0x1Bu, 0);

                // Resume LiveHunt.
                CHECK(hostSoak.driver().controller().shell().router().resume() == TransitionResult::Ok);
                hostSoak.driver().controller().syncAfterExternalTransition();
            }

            const auto& soakStats = hostSoak.budgetStats();
            CHECK(soakStats.totalFrames == 21);
            CHECK(soakStats.pacedFrames == 21);
            CHECK(soakStats.overBudgetFrames == 0);
            CHECK(soakStats.byState[static_cast<std::size_t>(AppState::LiveHunt)].pacedFrames == 15);
            CHECK(soakStats.byState[static_cast<std::size_t>(AppState::PauseMenu)].pacedFrames == 6);
            CHECK(hostSoak.shutdown(false));
        }

        // Corpus-backed TrophySummary -> replay/restart_hunt -> LiveHunt cycle with >64-frame
        // rolling budget window rollover (verifying spike eviction & per-state counters).
        {
            AppShellWin32Host hostRoll;
            const std::string iniRoll = tmpIni.string();
            const char* argv[] = {
                "app_shell_corpus_rollover",
                "--sss", sssArg.c_str(),
                "--settings", iniRoll.c_str(),
                "--refresh", "120",
                "--no-vsync",
            };
            const auto start = hostRoll.startup(8, argv);
            CHECK(start.ok && !start.exitEarly);
            CHECK(hostRoll.driver().controller().selectCatalogContractByIndex(0));
            CHECK(hostRoll.driver().controller().shell().router().state() == AppState::ContractBriefing);
            CHECK(hostRoll.driver().activateMenuItemId("start_hunt"));
            CHECK(hostRoll.driver().controller().shell().router().state() == AppState::Loading);
            CHECK(hostRoll.driver().completeLoad());
            hostRoll.resetBudgetStats();

            const double frameDt = 1.0 / 120.0;
            const double normalWork = 0.003;
            const double earlySpike = 0.025; // >1/120s, will be evicted once >64 newer frames run
            auto noop = [](double, const FrameInputSnapshot&) {};

            // Frame 0: early over-budget spike in LiveHunt.
            const auto spikeRep = hostRoll.stepFrame(frameDt, earlySpike, noop);
            CHECK(spikeRep.pace.overBudget);
            CHECK(spikeRep.session.controller.stateAfter == AppState::LiveHunt);

            // 9 more normal LiveHunt frames.
            for (int f = 0; f < 9; ++f) {
                const auto r = hostRoll.stepFrame(frameDt, normalWork, noop);
                CHECK(!r.pace.overBudget);
                CHECK(r.session.controller.stateAfter == AppState::LiveHunt);
            }

            // Complete hunt -> TrophySummary and step 5 frames there.
            pp::HuntSummary summary{};
            summary.status = pp::MissionStatus::Succeeded;
            CHECK(hostRoll.driver().controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
            hostRoll.driver().controller().syncAfterExternalTransition();
            for (int f = 0; f < 5; ++f) {
                const auto r = hostRoll.stepFrame(frameDt, normalWork, noop);
                CHECK(r.session.controller.stateAfter == AppState::TrophySummary);
            }

            // Restart hunt from TrophySummary via "replay" menu item -> Loading -> LiveHunt.
            CHECK(hostRoll.driver().activateMenuItemId("replay"));
            CHECK(hostRoll.driver().controller().shell().router().state() == AppState::Loading);
            const auto loadRep = hostRoll.stepFrame(frameDt, normalWork, noop);
            CHECK(loadRep.session.controller.stateAfter == AppState::Loading);
            CHECK(hostRoll.driver().completeLoad());
            CHECK(hostRoll.driver().controller().shell().router().state() == AppState::LiveHunt);

            // Run 60 more normal LiveHunt frames (total = 10 + 5 + 1 + 60 = 76 > 64).
            for (int f = 0; f < 60; ++f) {
                const auto r = hostRoll.stepFrame(frameDt, normalWork, noop);
                CHECK(!r.pace.overBudget);
                CHECK(r.session.controller.stateAfter == AppState::LiveHunt);
            }

            const auto& stats = hostRoll.budgetStats();
            CHECK(stats.totalFrames == 76);
            CHECK(stats.pacedFrames == 76);
            CHECK(stats.overBudgetFrames == 1);
            CHECK(stats.recentCount == Win32FrameBudgetStats::kRecentWindowSize);
            CHECK(approxEq(stats.maxElapsedSeconds, earlySpike, 1e-6));
            // Early spike at frame 0 was evicted by 75 newer normal frames.
            CHECK(approxEq(stats.worstRecentElapsedSeconds(), normalWork, 1e-6));
            CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), normalWork, 1e-6));
            CHECK(stats.stateStats(AppState::LiveHunt).pacedFrames == 70);
            CHECK(stats.stateStats(AppState::LiveHunt).overBudgetFrames == 1);
            CHECK(stats.stateStats(AppState::TrophySummary).pacedFrames == 5);
            CHECK(stats.stateStats(AppState::Loading).pacedFrames == 1);
            CHECK(hostRoll.shutdown(false));
        }

        std::filesystem::remove(tmpIni, ec);
    }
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
    CHECK(restored.controls().bindings().get(AppAction::Pause).primaryKey == AppKey::Escape);
    CHECK(restored.controls().bindings().get(AppAction::Cancel).primaryKey == AppKey::Escape);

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

    const std::string summary = formatDiagnosticsSummary(d);
    CHECK(summary.find("frames=5") != std::string::npos);
    CHECK(summary.find("drops=1") != std::string::npos);
    CHECK(summary.find("pauses=1") != std::string::npos);
    CHECK(summary.find("focusLoss=1") != std::string::npos);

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
    CHECK(shell.router().consumeInputRelease());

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

void testWin32InputTranslation() {
    using namespace pp::app;

    CHECK(translateWin32VirtualKey('W') == AppKey::W);
    CHECK(translateWin32VirtualKey(0x1Bu) == AppKey::Escape);
    CHECK(translateWin32VirtualKey(0x10u) == AppKey::LeftShift);
    CHECK(translateWin32VirtualKey(0xDBu) == AppKey::BracketLeft);
    CHECK(translateWin32VirtualKey(0xDDu) == AppKey::BracketRight);
    CHECK(translateWin32VirtualKey(0xFFu) == AppKey::None);

    Win32InputAccumulator acc;
    CHECK(acc.isFocused());
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0, 0));
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, static_cast<std::uintptr_t>(120u << 16), 0));
    // First mouse move sets anchor; second computes delta (+25 X, +10 Y up).
    auto packXY = [](std::int16_t x, std::int16_t y) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16) |
            static_cast<std::uint32_t>(static_cast<std::uint16_t>(x)));
    };
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0, packXY(100, 200)));
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0, packXY(125, 190)));

    const RawFrameInput f1 = acc.consumeFrameInput();
    CHECK(f1.focused);
    CHECK(f1.hasKey(AppKey::W));
    CHECK(f1.hasMouse(AppMouseBtn::Left));
    CHECK(f1.hasMouse(AppMouseBtn::WheelUp));
    CHECK(approxEq(f1.mouseDeltaX, 25.0, 1e-4));
    CHECK(approxEq(f1.mouseDeltaY, 10.0, 1e-4));

    // One-shot deltas and wheel pulse cleared; held key & button persist.
    const RawFrameInput f2 = acc.consumeFrameInput();
    CHECK(f2.hasKey(AppKey::W));
    CHECK(f2.hasMouse(AppMouseBtn::Left));
    CHECK(!f2.hasMouse(AppMouseBtn::WheelUp));
    CHECK(approxEq(f2.mouseDeltaX, 0.0, 1e-4));
    CHECK(approxEq(f2.mouseDeltaY, 0.0, 1e-4));

    // WM_KILLFOCUS clears held inputs and marks unfocused.
    CHECK(acc.handleMessage(win32_msg::kKillFocus, 0, 0));
    const RawFrameInput f3 = acc.consumeFrameInput();
    CHECK(!f3.focused);
    CHECK(!f3.hasKey(AppKey::W));
    CHECK(!f3.hasMouse(AppMouseBtn::Left));

    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
    CHECK(acc.isFocused());

    // Raw mouse count helper converts Windows +Y down to RawFrameInput +Y up.
    acc.addWin32RawMouseCounts(12, -8);
    acc.addWin32RawMouseCounts(-2, 3);
    const RawFrameInput f4 = acc.consumeFrameInput();
    CHECK(approxEq(f4.mouseDeltaX, 10.0, 1e-4));
    CHECK(approxEq(f4.mouseDeltaY, 5.0, 1e-4));

    // Raw mouse registration flag computation (portable).
    CHECK(computeRawMouseFlags(false) == win32_raw_input::kFlagRemove);
    RawMouseRegistrationOptions opts{};
    CHECK(computeRawMouseFlags(true, opts) == 0u);
    opts.disableLegacyMouseMessages = true;
    opts.inputSink = true;
    const std::uint32_t expectedFlags =
        win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagInputSink;
    CHECK(computeRawMouseFlags(true, opts) == expectedFlags);
    CHECK(win32_raw_input::kUsagePageGeneric == 0x01u);
    CHECK(win32_raw_input::kUsageGenericMouse == 0x02u);

    // Structured trigger1 parsing helper (synthetic valid + malformed).
    MissionTrigger1 trig{};
    CHECK(parseMissionTrigger1("TRex 2500 male 0 2 69 600 0 0 4 9 12000", trig));
    CHECK(trig.species == "TRex");
    CHECK(trig.pay == 2500);
    CHECK(trig.gender == "male");
    CHECK(!trig.aliveRequired);
    CHECK(trig.quantity == 2);
    CHECK(trig.otherDinosMask == 69);
    CHECK(trig.timeSeconds == 600);
    CHECK(trig.special == 4);
    CHECK(trig.missionId == 9);
    CHECK(trig.weightReqPounds == 12000);
    CHECK(trig.isPayByPound());
    CHECK(!trig.isEggMission());
    CHECK(!parseMissionTrigger1("incomplete 100 male", trig));
}

void testPauseFocusLossDeterminism() {
    using namespace pp::app;

    auto flatGround = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };

    auto makeHunt = [](AppShell& shell, pp::FieldSession& session) {
        ContractSelection c{};
        c.contractId = "pause_det";
        c.title = "Pause Determinism";
        c.zoneFile = "synthetic.zon";
        CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        (void)session;
    };

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "pause_det";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_p";
    obj.targetCount = 1u;
    obj.reward = 250;
    sCfg.mission.objectives.push_back(obj);

    AppShell baseShell;
    pp::FieldSession baseSession(sCfg);
    pp::GroundWalkState baseWalk{};
    makeHunt(baseShell, baseSession);

    AppShell pausedShell;
    pp::FieldSession pausedSession(sCfg);
    pp::GroundWalkState pausedWalk{};
    makeHunt(pausedShell, pausedSession);

    pp::GroundWalkConfig walkCfg{};
    const double dt = 1.0 / 60.0;
    RawFrameInput moveIn{};
    moveIn.setKey(AppKey::W, true);

    // Phase 1: identical 15 frames on both runs.
    for (int i = 0; i < 15; ++i) {
        advanceAppShellWithFieldSession(baseShell, baseWalk, baseSession, dt, moveIn, flatGround, walkCfg);
        advanceAppShellWithFieldSession(pausedShell, pausedWalk, pausedSession, dt, moveIn, flatGround, walkCfg);
    }

    // Phase 2: interrupt only pausedShell with Pause -> idle -> Resume -> FocusLoss -> FocusRegain.
    const float zMid = pausedWalk.z;
    const std::uint64_t stepsMid = pausedShell.diagnostics().totalStepsExecuted;

    RawFrameInput pauseToggle{};
    pauseToggle.setKey(AppKey::Escape, true);
    const auto rPause = advanceAppShellWithFieldSession(
        pausedShell, pausedWalk, pausedSession, dt, pauseToggle, flatGround, walkCfg);
    CHECK(rPause.frame.state == AppState::PauseMenu);
    CHECK(!rPause.walkedThisFrame);

    for (int i = 0; i < 10; ++i) {
        RawFrameInput heldWhilePaused{};
        heldWhilePaused.setKey(AppKey::W, true);
        heldWhilePaused.mouseDeltaX = 50.0f;
        advanceAppShellWithFieldSession(
            pausedShell, pausedWalk, pausedSession, dt, heldWhilePaused, flatGround, walkCfg);
    }
    CHECK(approxEq(pausedWalk.z, zMid, 1e-6));
    CHECK(pausedShell.diagnostics().totalStepsExecuted == stepsMid);

    // Resume from pause. The resume frame itself enters LiveHunt with released input
    // (0 movement) and may advance one idle tick.
    const auto rResume = advanceAppShellWithFieldSession(
        pausedShell, pausedWalk, pausedSession, dt, pauseToggle, flatGround, walkCfg);
    CHECK(rResume.frame.state == AppState::LiveHunt);
    CHECK(approxEq(pausedWalk.z, zMid, 1e-6));
    const std::uint64_t stepsAfterResume = pausedShell.diagnostics().totalStepsExecuted;
    CHECK(stepsAfterResume == stepsMid + static_cast<std::uint64_t>(rResume.frame.stepsExecuted));

    // Focus loss while holding W + mouse delta, then regain focus.
    RawFrameInput unfocused{};
    unfocused.focused = false;
    unfocused.setKey(AppKey::W, true);
    unfocused.mouseDeltaX = 80.0f;
    for (int i = 0; i < 5; ++i) {
        advanceAppShellWithFieldSession(
            pausedShell, pausedWalk, pausedSession, dt, unfocused, flatGround, walkCfg);
    }
    CHECK(approxEq(pausedWalk.z, zMid, 1e-6));
    CHECK(pausedShell.diagnostics().totalStepsExecuted == stepsAfterResume);

    // Phase 3: identical 15 frames post-resume; both runs must match exactly.
    for (int i = 0; i < 15; ++i) {
        advanceAppShellWithFieldSession(baseShell, baseWalk, baseSession, dt, moveIn, flatGround, walkCfg);
        advanceAppShellWithFieldSession(pausedShell, pausedWalk, pausedSession, dt, moveIn, flatGround, walkCfg);
    }

    CHECK(approxEq(pausedWalk.x, baseWalk.x, 1e-6));
    CHECK(approxEq(pausedWalk.z, baseWalk.z, 1e-6));
    CHECK(approxEq(pausedWalk.yaw, baseWalk.yaw, 1e-6));
    CHECK(approxEq(pausedSession.player().footPosition.z, baseSession.player().footPosition.z, 1e-6));
    CHECK(pausedShell.diagnostics().totalStepsExecuted - stepsAfterResume ==
          baseShell.diagnostics().totalStepsExecuted - stepsMid);
}

void testHighRefreshDeterminism() {
    using namespace pp::app;

    auto flatGround = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };

    double baselineZ = 0.0;
    std::uint64_t baselineSteps = 0;
    bool haveBaseline = false;

    for (int hz : kStandardRefreshRatesHz) {
        AppShell shell;
        ContractSelection c{};
        c.contractId = "determinism_soak";
        c.title = "Determinism Soak";
        c.zoneFile = "synthetic.zon";
        CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);

        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = "determinism_soak";
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_soak";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        pp::FieldSession session(sCfg);
        CHECK(session.isValid());

        pp::GroundWalkState walkState{};
        pp::GroundWalkConfig walkCfg{};
        RawFrameInput moveIn{};
        moveIn.setKey(AppKey::W, true);

        const double frameDt = 1.0 / static_cast<double>(hz);
        // Run 1.0s + half a fixed step epsilon so all cadences execute exactly 60 fixed ticks.
        const int frames = hz;
        for (int i = 0; i < frames; ++i) {
            const auto res = advanceAppShellWithFieldSession(
                shell, walkState, session, frameDt, moveIn, flatGround, walkCfg);
            CHECK(res.frame.state == AppState::LiveHunt);
            CHECK(res.frame.interpolationAlpha >= 0.0 && res.frame.interpolationAlpha < 1.0);
        }

        const std::uint64_t steps = shell.diagnostics().totalStepsExecuted;
        CHECK(steps >= 59 && steps <= 60);
        CHECK(shell.diagnostics().droppedTimeFrames == 0);
        CHECK(walkState.z > 0.0f);

        if (!haveBaseline) {
            baselineZ = walkState.z;
            baselineSteps = steps;
            haveBaseline = true;
        } else {
            // If floating-point accumulation yields 59 vs 60 ticks, allow at most 1 tick difference.
            const double stepDiff = std::fabs(static_cast<double>(steps) - static_cast<double>(baselineSteps));
            CHECK(stepDiff <= 1.0);
            if (steps == baselineSteps) {
                CHECK(approxEq(walkState.z, baselineZ, 1e-5));
            }
        }
    }
}

void testZoneWalkFieldSessionBridge() {
    using namespace pp::app;

    // Minimal valid empty SMAP binary header + sections for ZoneMap construction.
    std::vector<char> bytes;
    auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
    auto pushU16 = [&](std::uint16_t v) {
        pushU8(static_cast<std::uint8_t>(v & 0xFFu));
        pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    };
    auto pushU32 = [&](std::uint32_t v) {
        pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
        pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    };
    auto pushF32 = [&](float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        pushU32(bits);
    };
    auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
    auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

    pushRaw("SMAP", 4u);
    pushU16(0x0202u);
    pushU32(1u); pushU32(1u);
    pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
    pushZeros(14u); pushU32(0u);
    // Section 5: single PlayerStart actor (matches zone_walk_tests.cpp makeBaseZoneMap).
    const char psName[] = "PlayerStart";
    pushU16(5u); pushU32(66u); pushU32(1u);
    pushU16(11u); pushRaw(psName, 11u);
    pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
    pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
    pushZeros(29u);
    pushU16(7u); pushU32(4u); pushU32(0u);
    pushU16(10u); pushU32(4u); pushU32(0u);
    pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
    pushU16(13u); pushU32(4u); pushU32(0u);
    pushU16(15u); pushU32(4u); pushU16(0u);
    pushU16(16u); pushU32(4u); pushU32(0u);
    pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
    pushU16(20u); pushU32(1u); pushU8(0u);
    pushU16(21u); pushU32(1u); pushU8(0u);
    pushU16(22u); pushU32(0u); pushU32(0u);
    pushU16(23u); pushU32(4u); pushU32(0u);
    pushU8(2u);

    pp::Reader reader(bytes);
    pp::ZoneMap map(reader);
    map.vertices = {
        {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
    };
    pp::ZoneMap::Triangle t0{};
    t0.code = 0x07u; // SMAP terrain face code
    t0.vertices = {0u, 2u, 1u};
    pp::ZoneMap::Triangle t1{};
    t1.code = 0x07u;
    t1.vertices = {0u, 3u, 2u};
    map.triangles = {t0, t1};

    pp::ZoneWalkSamplerOptions sOpts{};
    sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
    pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
    pp::ZonePlayerStartInfo start{};
    start.found = true;
    start.x = 50.0f;
    start.z = 50.0f;
    start.yawRadians = 0.0f;
    pp::ZoneWalkOptions wOpts{};
    wOpts.sampler = sOpts;
    wOpts.syncBoundsFromSampler = false;
    pp::ZoneWalkSession zoneWalk(std::move(sampler), start, wOpts);
    CHECK(zoneWalk.isGrounded());
    CHECK(approxEq(zoneWalk.footPosition().y, 5.0, 1e-3));

    AppShell shell;
    ContractSelection c{};
    c.contractId = "zw_bridge";
    c.title = "ZoneWalk Bridge";
    c.zoneFile = "synthetic.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().consumeInputRelease());

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "zw_bridge";
    pp::FieldObjectiveSpec obj{};
    obj.id = "zw_obj";
    obj.targetCount = 1u;
    obj.reward = 900;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    RawFrameInput moveIn{};
    moveIn.setKey(AppKey::W, true);
    moveIn.mouseDeltaX = 50.0f;
    const auto r1 = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 1.0 / 30.0, moveIn);
    CHECK(r1.frame.state == AppState::LiveHunt);
    CHECK(r1.frame.stepsExecuted == 2);
    CHECK(r1.walkedThisFrame);
    CHECK(r1.steppedSessionThisFrame);
    CHECK(zoneWalk.footPosition().z > 50.0f);
    CHECK(approxEq(session.player().footPosition.y, 5.0, 1e-3));
    const float expectedYaw = 50.0f * shell.controls().settings().mouseYawDegPerCount *
                              static_cast<float>(kDegToRad);
    CHECK(approxEq(zoneWalk.controller().state().yaw, expectedYaw, 1e-4));

    RawFrameInput idle{};
    const auto rEnd = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 1.0 / 60.0, idle, false, true);
    CHECK(rEnd.missionCompletedThisFrame);
    CHECK(rEnd.frame.state == AppState::TrophySummary);
}

void testWin32WindowPumpAndSpeciesMask() {
    using namespace pp::app;

    // Species mask table checks (Missions.sss lines 21-29).
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kGastonia), "Gastonia") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kUtahraptor), "Utahraptor") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kStyracosaurus), "Styracosaurus") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kIguanodon), "Iguanodon") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kTroodon), "Troodon") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kTriceratops), "Triceratops") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kQuetzalcoatlus), "Quetzalcoatlus") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kLambeosaurus), "Lambeosaurus") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kTRex), "TRex") == 0);
    CHECK(std::strcmp(speciesNameFromMask(0), "") == 0);
    CHECK(std::strcmp(speciesNameFromMask(512), "") == 0);

    CHECK(decodeOtherDinosMask(0).empty());
    const auto mask13 = decodeOtherDinosMask(13);
    CHECK(mask13.size() == 3);
    CHECK(mask13[0] == "Gastonia" && mask13[1] == "Styracosaurus" && mask13[2] == "Iguanodon");
    CHECK(decodeOtherDinosMask(dino_species_mask::kAllKnownBits).size() == 9);

    // Synthetic catalog filtering.
    std::vector<ContractCatalogEntry> synthCatalog;
    ContractCatalogEntry e1{};
    e1.selection.contractId = "m_trex";
    e1.hasParsedTrigger1 = parseMissionTrigger1("TRex 1000 male 0 1 0 300 0 0 0 1 0", e1.parsedTrigger1);
    e1.isTrophyHunt = true;
    synthCatalog.push_back(e1);
    ContractCatalogEntry e2{};
    e2.selection.contractId = "m_gast";
    e2.hasParsedTrigger1 = parseMissionTrigger1("Gastonia 300 dontCare 1 1 13 0 0 0 0 2 0", e2.parsedTrigger1);
    e2.isTrophyHunt = false;
    synthCatalog.push_back(e2);

    const auto trexOnly = filterContractsBySpecies(synthCatalog, "trex");
    CHECK(trexOnly.size() == 1 && trexOnly[0]->selection.contractId == "m_trex");
    CHECK(filterContractsBySpecies(synthCatalog, "").empty());
    const auto trophies = filterTrophyHunts(synthCatalog);
    CHECK(trophies.size() == 1 && trophies[0]->selection.contractId == "m_trex");

    // Win32WindowPump dispatch tests.
    Win32WindowPump pump;
    CHECK(pump.isFocused());
    CHECK(!pump.isRawMouseAttached());

    auto packWH = [](std::uint16_t w, std::uint16_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>((static_cast<std::uint32_t>(h) << 16) | w);
    };

    const auto keyRes = pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0);
    CHECK(keyRes.handled && !keyRes.closeRequested);
    CHECK(pump.consumeFrameInput().hasKey(AppKey::W));

    const auto sizeRes = pump.dispatchMessage(win32_window_msg::kSize, 0, packWH(1920, 1080));
    CHECK(sizeRes.handled && sizeRes.sizeChanged);
    CHECK(sizeRes.width == 1920 && sizeRes.height == 1080);

    const auto dispRes = pump.dispatchMessage(win32_window_msg::kDisplayChange, 32, packWH(2560, 1440));
    CHECK(dispRes.handled && dispRes.displayChanged);
    CHECK(dispRes.width == 2560 && dispRes.height == 1440);

    const auto inputRes = pump.dispatchMessage(win32_msg::kInput, 0, 0);
    CHECK(!inputRes.handled);

    const auto closeRes = pump.dispatchMessage(win32_window_msg::kClose, 0, 0);
    CHECK(closeRes.handled && closeRes.closeRequested);

    const auto destroyRes = pump.dispatchMessage(win32_window_msg::kDestroy, 0, 0);
    CHECK(destroyRes.handled && destroyRes.destroyReceived);
    CHECK(!pump.consumeFrameInput().hasKey(AppKey::W));
}

void testBriefingCardFrameLimiterAndHeadlessRunner() {
    using namespace pp::app;

    // BriefingCard formatting.
    CHECK(formatBriefingTimeLimit(0) == "Unlimited");
    CHECK(formatBriefingTimeLimit(125) == "2:05");
    CHECK(joinSpeciesList({}) == "None");
    CHECK(joinSpeciesList({"Gastonia", "TRex"}) == "Gastonia, TRex");

    ContractCatalogEntry entry{};
    entry.selection.contractId = "m_synth_brief";
    entry.selection.title = "Trophy TRex";
    entry.selection.zoneFile = "cretaceous13.zon";
    entry.selection.missionKey = "m_synth_brief:Mission";
    entry.timeOfDay = "06:30";
    entry.isTrophyHunt = true;
    entry.hasParsedTrigger1 = parseMissionTrigger1("TRex 1500 male 1 2 13 180 0 0 0 7 450", entry.parsedTrigger1);

    const BriefingCard card = buildBriefingCard(entry);
    CHECK(card.valid());
    CHECK(card.targetSpecies == "TRex");
    CHECK(card.payDollars == 1500);
    CHECK(card.quantity == 2);
    CHECK(card.aliveRequired);
    CHECK(card.isTrophyHunt);
    CHECK(card.weightReqPounds == 450);
    CHECK(card.otherSpecies.size() == 3);
    const std::string cardText = formatBriefingCardText(card);
    CHECK(cardText.find("Trophy TRex") != std::string::npos);
    CHECK(cardText.find("Limit: 3:00") != std::string::npos);
    CHECK(cardText.find("Gastonia, Styracosaurus, Iguanodon") != std::string::npos);
    CHECK(cardText.find("Type: Trophy Hunt") != std::string::npos);

    // FrameLimiter high-refresh pacing math.
    FrameLimiter limiter;
    CHECK(!limiter.isActive()); // default vsync=true, targetFps=0

    FrameLimiterConfig cfg{};
    cfg.vsyncEnabled = false;
    cfg.targetFps = 120;
    cfg.spinGuardSeconds = 0.0015;
    limiter.setConfig(cfg);
    CHECK(limiter.isActive());
    CHECK(approxEq(limiter.targetFrameSeconds(), 1.0 / 120.0, 1e-6));

    const auto paceSleep = limiter.evaluate(0.002);
    CHECK(paceSleep.active && !paceSleep.overBudget);
    CHECK(paceSleep.sleepSeconds > 0.0);
    CHECK(approxEq(paceSleep.spinSeconds, 0.0015, 1e-6));
    CHECK(approxEq(paceSleep.sleepSeconds + paceSleep.spinSeconds, paceSleep.remainingSeconds, 1e-6));

    const auto paceSpinOnly = limiter.evaluate((1.0 / 120.0) - 0.0005);
    CHECK(paceSpinOnly.active && !paceSpinOnly.overBudget);
    CHECK(approxEq(paceSpinOnly.sleepSeconds, 0.0, 1e-9));
    CHECK(approxEq(paceSpinOnly.spinSeconds, 0.0005, 1e-6));

    const auto paceOver = limiter.evaluate(0.02);
    CHECK(paceOver.active && paceOver.overBudget);
    CHECK(approxEq(paceOver.remainingSeconds, 0.0, 1e-9));

    DisplayConfig disp{};
    disp.vsync = false;
    disp.refreshHz = 240;
    limiter.configureFromDisplay(disp);
    CHECK(limiter.isActive());
    CHECK(limiter.config().targetFps == 240);

    // Headless shell runner full scenario.
    AppSettings settings{};
    settings.display.width = 1920;
    settings.display.height = 1080;
    settings.display.refreshHz = 144;
    settings.display.vsync = false;
    settings.display.verticalFovDegrees = 72.0f;

    pp::HuntSummary summary{};
    summary.missionId = "m_synth_brief";
    summary.earnedReward = 1500;

    HeadlessScenarioConfig scenCfg{};
    scenCfg.frameDtSeconds = 1.0 / 120.0;
    scenCfg.loadingFrames = 3;
    scenCfg.prePauseHuntFrames = 10;
    scenCfg.pauseFrames = 4;
    scenCfg.postPauseHuntFrames = 10;

    const auto scen = runHeadlessShellScenario(entry, settings, summary, scenCfg);
    CHECK(scen.ok);
    CHECK(scen.settingsRoundTripOk);
    CHECK(scen.sawPauseInputRelease);
    CHECK(scen.fixedStepsPrePause > 0);
    CHECK(scen.fixedStepsWhilePaused == 0);
    CHECK(scen.fixedStepsPostPause > 0);
    CHECK(scen.finalState == AppState::TrophySummary);
    CHECK(scen.visitedStates.size() == 7);
    CHECK(scen.visitedStates[0] == AppState::MainMenu);
    CHECK(scen.visitedStates[1] == AppState::ContractBriefing);
    CHECK(scen.visitedStates[2] == AppState::Loading);
    CHECK(scen.visitedStates[3] == AppState::LiveHunt);
    CHECK(scen.visitedStates[4] == AppState::PauseMenu);
    CHECK(scen.visitedStates[5] == AppState::LiveHunt);
    CHECK(scen.visitedStates[6] == AppState::TrophySummary);
    CHECK(scen.samplePaceDecision.active);
    CHECK(!scen.diagnosticsSummary.empty());
    CHECK(!scen.serializedSettings.empty());
}

void testMenuNavTrophyCardAndCliArgs() {
    using namespace pp::app;

    // Default menu lists for each state.
    CHECK(defaultMenuItemsForState(AppState::MainMenu).size() == 3);
    CHECK(defaultMenuItemsForState(AppState::ContractBriefing).size() == 2);
    CHECK(defaultMenuItemsForState(AppState::PauseMenu).size() == 4);
    CHECK(defaultMenuItemsForState(AppState::TrophySummary).size() == 3);
    CHECK(defaultMenuItemsForState(AppState::LiveHunt).empty());

    // MenuNavigator wrap-around skipping disabled items.
    MenuNavigator nav({
        {"resume", "Resume", true},
        {"settings", "Settings", false},
        {"restart", "Restart", true},
        {"quit", "Quit", true},
    });
    CHECK(nav.selectedIndex() == 0);
    CHECK(nav.selectedItem() && nav.selectedItem()->id == "resume");

    MenuNavInput down{};
    down.moveNextPressed = true;
    auto r = nav.step(down);
    CHECK(r.selectionChanged);
    CHECK(r.action == MenuAction::MoveNext);
    CHECK(r.selectedIndex == 2); // skips disabled index 1

    MenuNavInput up{};
    up.movePrevPressed = true;
    r = nav.step(up);
    CHECK(r.selectedIndex == 0);
    r = nav.step(up);
    CHECK(r.selectedIndex == 3); // wraps around to end

    // Hover override + click confirm.
    MenuNavInput hover{};
    hover.hoveredIndex = 2;
    hover.confirmClick = true;
    r = nav.step(hover);
    CHECK(r.selectedIndex == 2);
    CHECK(r.activatedIndex == 2);
    CHECK(r.activated());
    CHECK(r.action == MenuAction::Confirm);

    // Disabling current item moves focus to next enabled item.
    CHECK(nav.setItemEnabled(2, false));
    CHECK(nav.selectedIndex() == 3);

    // Cancel handling.
    MenuNavInput cancel{};
    cancel.cancelPressed = true;
    r = nav.step(cancel);
    CHECK(r.cancelled);
    CHECK(r.action == MenuAction::Cancel);

    // MenuNavEdgeTracker rising-edge & focus-loss reset.
    ActionBindingTable bindings;
    MenuNavEdgeTracker tracker;
    RawFrameInput raw{};
    raw.setKey(AppKey::Down, true);
    auto e1 = tracker.sample(raw, bindings);
    CHECK(e1.moveNextPressed);
    auto e2 = tracker.sample(raw, bindings);
    CHECK(!e2.moveNextPressed); // held key does not re-trigger
    raw.focused = false;
    auto e3 = tracker.sample(raw, bindings);
    CHECK(!e3.moveNextPressed);
    raw.focused = true;
    auto e4 = tracker.sample(raw, bindings);
    CHECK(e4.moveNextPressed); // fresh rising edge after refocus

    // TrophyCard formatting (succeeded hunt).
    pp::HuntSummary summary{};
    summary.missionId = "hunt_01";
    summary.missionName = "Raptor Sweep";
    summary.mapName = "cretaceous13.zon";
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 2400;
    summary.maxPossibleReward = 3000;
    summary.elapsedSeconds = 185.0;
    summary.timeLimitSeconds = 600.0;
    summary.hasTimeLimit = true;
    summary.requiredObjectives = 1;
    summary.completedRequiredObjectives = 1;
    summary.optionalObjectives = 1;
    summary.completedOptionalObjectives = 0;
    summary.uniqueTargetsTaken = 2;
    summary.defeatedCount = 1;
    summary.sedatedCount = 1;
    summary.heaviestTargetWeight = 412.5f;

    pp::ObjectiveProgressSnapshot obj{};
    obj.id = "obj_1";
    obj.label = "Tag Raptors";
    obj.role = pp::ObjectiveRole::Required;
    obj.status = pp::ObjectiveStatus::Completed;
    obj.currentCount = 2;
    obj.targetCount = 2;
    obj.earnedReward = 2400;
    summary.objectives.push_back(obj);

    pp::SpeciesTally tally{};
    tally.speciesTag = "Raptor";
    tally.totalTaken = 2;
    tally.defeatedCount = 1;
    tally.sedatedCount = 1;
    tally.heaviestWeight = 412.5f;
    summary.speciesTallies.push_back(tally);

    const TrophyCard card = buildTrophyCard(summary);
    CHECK(card.succeeded());
    CHECK(card.objectives.size() == 1);
    CHECK(card.speciesLines.size() == 1);
    const std::string trophyText = formatTrophyCardText(card);
    CHECK(trophyText.find("Raptor Sweep") != std::string::npos);
    CHECK(trophyText.find("Succeeded") != std::string::npos);
    CHECK(trophyText.find("$2400 / $3000") != std::string::npos);
    CHECK(trophyText.find("3:05 / 10:00") != std::string::npos);
    CHECK(trophyText.find("412.5 lb") != std::string::npos);
    CHECK(trophyText.find("Raptor") != std::string::npos);

    // TrophyCard formatting (failed hunt).
    pp::HuntSummary failed{};
    failed.missionId = "hunt_fail";
    failed.status = pp::MissionStatus::Failed;
    failed.failureReason = pp::MissionFailureReason::TimeExpired;
    const TrophyCard failCard = buildTrophyCard(failed);
    CHECK(!failCard.succeeded());
    CHECK(formatTrophyCardText(failCard).find("Time Expired") != std::string::npos);

    // ShellCliArgs parsing & overrides.
    const char* argvOk[] = {
        "host",
        "--width", "1920",
        "--height=1080",
        "--refresh", "144",
        "--mode", "borderless",
        "--no-vsync",
        "--fps-cap=240",
        "--fov", "75.5",
        "--settings", "my.ini",
        "--contract=mission_02",
        "--sss", "Missions.sss",
        "--headless",
    };
    const auto cli = parseShellCliArgs(static_cast<int>(sizeof(argvOk) / sizeof(argvOk[0])), argvOk);
    CHECK(cli.ok);
    CHECK(cli.width && *cli.width == 1920);
    CHECK(cli.height && *cli.height == 1080);
    CHECK(cli.refreshHz && *cli.refreshHz == 144);
    CHECK(cli.displayMode && *cli.displayMode == DisplayMode::BorderlessFullscreen);
    CHECK(cli.vsync && !*cli.vsync);
    CHECK(cli.fpsCap && *cli.fpsCap == 240);
    CHECK(cli.fovDegrees && approxEq(*cli.fovDegrees, 75.5));
    CHECK(cli.settingsPath == "my.ini");
    CHECK(cli.initialContractId == "mission_02");
    CHECK(cli.sssPath == "Missions.sss");
    CHECK(cli.headless);

    DisplayConfig disp{};
    int fpsCap = 60;
    applyCliOverrides(cli, disp, fpsCap);
    CHECK(disp.width == 1920 && disp.height == 1080 && disp.refreshHz == 144);
    CHECK(!disp.vsync && fpsCap == 240 && approxEq(disp.verticalFovDegrees, 75.5));

    // CLI error cases.
    const char* argvBadWidth[] = {"host", "--width", "100"};
    CHECK(!parseShellCliArgs(3, argvBadWidth).ok);
    const char* argvMissing[] = {"host", "--contract"};
    CHECK(!parseShellCliArgs(2, argvMissing).ok);
    const char* argvUnknown[] = {"host", "--bogus"};
    CHECK(!parseShellCliArgs(2, argvUnknown).ok);
    const char* argvBadMode[] = {"host", "--mode", "vr"};
    CHECK(!parseShellCliArgs(3, argvBadMode).ok);
    CHECK(!formatShellCliUsage("host").empty());
}

void testPauseSnapshotControllerAndHostEntry() {
    using namespace pp::app;

    // 1. PauseSnapshot & quick settings deltas.
    AppShell shell;
    ContractSelection c{};
    c.contractId = "hunt_alpha";
    c.title = "Alpha Hunt";
    c.zoneFile = "cretaceous13.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().requestPause() == TransitionResult::Ok);

    const float origYaw = shell.controls().settings().mouseYawDegPerCount;
    const float origFov = shell.display().verticalFovDegrees;
    const bool origInvert = shell.controls().settings().invertMouseY;
    const bool origVsync = shell.display().vsync;

    const PauseSnapshot snapBefore = buildPauseSnapshot(shell, 125.7);
    CHECK(snapBefore.state == AppState::PauseMenu);
    CHECK(snapBefore.contractId == "hunt_alpha");
    CHECK(snapBefore.contractTitle == "Alpha Hunt");
    CHECK(snapBefore.elapsedText == "2:05");
    CHECK(!formatPauseSnapshotText(snapBefore).empty());

    PauseQuickSettingsDelta delta{};
    delta.mouseSensScaleDelta = 0.25f;
    delta.scopeSensDelta = 0.10f;
    delta.fovDegreesDelta = 5.0f;
    delta.toggleInvertMouseY = true;
    delta.toggleVsync = true;
    CHECK(applyPauseQuickSettingsDelta(shell, delta));
    CHECK(approxEq(shell.controls().settings().mouseYawDegPerCount, origYaw * 1.25f, 1e-4));
    CHECK(approxEq(shell.display().verticalFovDegrees, origFov + 5.0f, 1e-3));
    CHECK(shell.controls().settings().invertMouseY == !origInvert);
    CHECK(shell.display().vsync == !origVsync);

    // No-op delta returns false.
    CHECK(!applyPauseQuickSettingsDelta(shell, PauseQuickSettingsDelta{}));

    // 2. ShellController end-to-end flow:
    //    MainMenu -> ContractBriefing -> Loading -> LiveHunt -> PauseMenu -> LiveHunt -> TrophySummary -> MainMenu.
    ShellController ctrl;
    CHECK(!ctrl.menu().items().empty());
    CHECK(!ctrl.menu().items()[0].enabled); // disabled until catalog is set

    ContractCatalogEntry e1{};
    e1.selection.contractId = "c1";
    e1.selection.title = "Raptor Sweep";
    e1.selection.zoneFile = "cretaceous13.zon";
    e1.hasParsedTrigger1 = true;
    e1.parsedTrigger1.species = "Utahraptor";
    e1.parsedTrigger1.pay = 500;
    e1.parsedTrigger1.quantity = 2;

    ContractCatalogEntry e2{};
    e2.selection.contractId = "c2";
    e2.selection.title = "Rex Trophy";
    e2.selection.zoneFile = "cretaceous13.zon";
    e2.isTrophyHunt = true;
    e2.hasParsedTrigger1 = true;
    e2.parsedTrigger1.species = "TRex";
    e2.parsedTrigger1.pay = 2500;
    e2.parsedTrigger1.quantity = 1;

    ctrl.setCatalog({e1, e2});
    CHECK(ctrl.menu().items()[0].enabled);
    CHECK(ctrl.browsedContract() && ctrl.browsedContract()->selection.contractId == "c1");
    CHECK(ctrl.browseContractNext());
    CHECK(ctrl.browsedContract() && ctrl.browsedContract()->selection.contractId == "c2");
    CHECK(ctrl.browseContractNext());
    CHECK(ctrl.browsedContract() && ctrl.browsedContract()->selection.contractId == "c1");
    CHECK(ctrl.browseContractPrev());
    CHECK(ctrl.browsedContract() && ctrl.browsedContract()->selection.contractId == "c2");

    // Toggle settings overlay on MainMenu and dismiss via Escape/Cancel.
    CHECK(ctrl.activateMenuItemId("settings"));
    CHECK(ctrl.isSettingsOpen());
    RawFrameInput cancelIn{};
    cancelIn.setKey(AppKey::Escape, true);
    auto noopStep = [](double, const FrameInputSnapshot&) {};
    const auto cancelRep = ctrl.advanceFrame(1.0 / 60.0, cancelIn, noopStep);
    CHECK(!cancelRep.settingsOpen);
    CHECK(cancelRep.cancelled);
    CHECK(ctrl.shell().router().state() == AppState::MainMenu);

    // Activate "select_contract" via Enter key on MainMenu.
    RawFrameInput idle{};
    ctrl.advanceFrame(1.0 / 60.0, idle, noopStep);
    RawFrameInput enterIn{};
    enterIn.setKey(AppKey::Enter, true);
    const auto toBrief = ctrl.advanceFrame(1.0 / 60.0, enterIn, noopStep);
    CHECK(toBrief.stateAfter == AppState::ContractBriefing);
    CHECK(toBrief.activatedItemId == "select_contract");
    CHECK(ctrl.briefingCard().contractId == "c2");
    CHECK(ctrl.briefingCard().isTrophyHunt);

    // Start hunt -> Loading -> external completeLoad() -> LiveHunt.
    CHECK(ctrl.activateMenuItemId("start_hunt"));
    CHECK(ctrl.shell().router().state() == AppState::Loading);
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();

    // Advance 6 fixed ticks in LiveHunt to accumulate elapsedHuntSeconds.
    for (int i = 0; i < 6; ++i) {
        ctrl.advanceFrame(1.0 / 60.0, idle, noopStep);
    }
    CHECK(ctrl.elapsedHuntSeconds() > 0.05);

    // Pause via Escape, verify pauseSnapshot populated, quick-adjust FOV, resume via Escape.
    const auto toPause = ctrl.advanceFrame(1.0 / 60.0, cancelIn, noopStep);
    CHECK(toPause.stateAfter == AppState::PauseMenu);
    CHECK(ctrl.pauseSnapshot().contractId == "c2");
    CHECK(ctrl.applyQuickSettings(PauseQuickSettingsDelta{0.0f, 0.0f, 4.0f, false, false, false, false, false}));
    CHECK(approxEq(ctrl.pauseSnapshot().verticalFovDegrees, 64.0f, 1e-3));

    // Release Escape then press Escape again to resume.
    ctrl.advanceFrame(1.0 / 60.0, idle, noopStep);
    const auto backToHunt = ctrl.advanceFrame(1.0 / 60.0, cancelIn, noopStep);
    CHECK(backToHunt.stateAfter == AppState::LiveHunt);

    // Complete hunt -> TrophySummary with populated TrophyCard.
    pp::HuntSummary hs{};
    hs.missionId = "c2";
    hs.missionName = "Rex Trophy";
    hs.status = pp::MissionStatus::Succeeded;
    hs.earnedReward = 2500;
    CHECK(ctrl.shell().router().completeHunt(hs) == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::TrophySummary);
    CHECK(ctrl.trophyCard().succeeded());
    CHECK(ctrl.trophyCard().earnedReward == 2500);

    // Return to MainMenu.
    CHECK(ctrl.activateMenuItemId("main_menu"));
    CHECK(ctrl.shell().router().state() == AppState::MainMenu);

    // 3. ShellHostSession startup & shutdown with temp INI + synthetic Missions.sss.
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_app_shell_host_entry_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    const std::filesystem::path iniPath = tmpDir / "settings.ini";
    const std::filesystem::path sssPath = tmpDir / "Missions.sss";

    AppSettings initialSettings{};
    initialSettings.display.width = 1600;
    initialSettings.display.height = 900;
    initialSettings.sensitivity.invertMouseY = true;
    CHECK(saveAppSettingsFile(iniPath, initialSettings));

    {
        std::ofstream out(sssPath);
        out << "object host_m1:Mission\n"
            << "{\n"
            << "    set name \"Host Test Mission\"\n"
            << "    set mapname \"cretaceous13.zon\"\n"
            << "    set timeofday \"08:30\"\n"
            << "    set trigger1 \"TRex 1500 male no 1 1 300 0 0 0 1 0\"\n"
            << "}\n";
    }

    const std::string iniStr = iniPath.string();
    const std::string sssStr = sssPath.string();
    const char* argvHost[] = {
        "host",
        "--settings", iniStr.c_str(),
        "--sss", sssStr.c_str(),
        "--contract", "host_m1",
        "--width", "1920",
        "--height", "1080",
        "--refresh", "144",
        "--no-vsync",
        "--fps-cap", "144",
        "--fov", "72",
    };

    ShellHostSession host{};
    const auto startup = initializeShellHost(host, static_cast<int>(sizeof(argvHost) / sizeof(argvHost[0])), argvHost);
    CHECK(startup.ok && !startup.exitEarly);
    CHECK(startup.loadedSettings);
    CHECK(startup.loadedCatalog);
    CHECK(startup.selectedInitialContract);
    CHECK(host.controller.shell().display().width == 1920);
    CHECK(host.controller.shell().display().height == 1080);
    CHECK(host.controller.shell().display().refreshHz == 144);
    CHECK(!host.controller.shell().display().vsync);
    CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 72.0f, 1e-3));
    CHECK(host.controller.shell().controls().settings().invertMouseY); // preserved from INI
    CHECK(host.controller.shell().router().state() == AppState::ContractBriefing);
    CHECK(host.controller.briefingCard().contractId == "host_m1");
    CHECK(host.frameLimiter.isActive());
    CHECK(host.frameLimiter.config().targetFps == 144);

    // Shutdown persists updated settings and transitions router to Exiting.
    CHECK(shutdownShellHost(host, true));
    CHECK(host.controller.shell().router().isExiting());

    AppSettings reloaded{};
    CHECK(loadAppSettingsFile(iniPath, reloaded).ok);
    CHECK(reloaded.display.width == 1920);
    CHECK(reloaded.display.height == 1080);
    CHECK(approxEq(reloaded.display.verticalFovDegrees, 72.0f, 1e-3));
    CHECK(reloaded.sensitivity.invertMouseY);

    // --help exits early cleanly.
    const char* argvHelp[] = {"host", "--help"};
    ShellHostSession helpHost{};
    const auto helpRes = initializeShellHost(helpHost, 2, argvHelp);
    CHECK(helpRes.ok && helpRes.exitEarly && !helpRes.message.empty());

    // --contract without --sss fails cleanly.
    const char* argvNoSss[] = {"host", "--contract", "host_m1"};
    ShellHostSession badHost{};
    const auto badRes = initializeShellHost(badHost, 3, argvNoSss);
    CHECK(!badRes.ok && badRes.exitEarly);

    std::filesystem::remove_all(tmpDir, ec);
}

void testSettingsMenuModelAndLoadingCoordinator() {
    using namespace pp::app;

    // 1. SettingsMenuModel: dirty tracking, display/sensitivity/binding edits, apply/revert/reset.
    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());
    CHECK(model.actionRows().size() == kAppActionCount);

    const float defaultYaw = shell.controls().settings().mouseYawDegPerCount;
    const float defaultFov = shell.display().verticalFovDegrees;

    model.setDisplayMode(DisplayMode::Windowed);
    model.setResolution(1920, 1080);
    model.setRefreshHz(240);
    model.setVsync(false);
    model.setVerticalFovDegrees(78.0f);
    model.setMouseSensitivity(0.11f, 0.09f);
    model.setScopeZoomSensitivityMultiplier(0.35f);
    model.setInvertMouseY(true);
    model.setToggleCrouch(true);
    model.setToggleSprint(true);
    model.setAutoReload(false);
    CHECK(model.rebindKey(AppAction::Reload, AppKey::F, false));
    CHECK(model.rebindPad(AppAction::Crouch, AppPadBtn::R3));
    CHECK(model.isDirty());

    // Live shell is unchanged until apply().
    CHECK(shell.display().width != 1920 || shell.display().refreshHz != 240);
    CHECK(!shell.controls().settings().invertMouseY);

    // Revert restores committed snapshot and clears dirty flag.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(approxEq(model.working().display.verticalFovDegrees, defaultFov, 1e-4));
    CHECK(approxEq(model.working().sensitivity.mouseYawDegPerCount, defaultYaw, 1e-4));

    // Re-edit and apply into shell.
    model.cycleDisplayMode(1);
    model.setResolution(2560, 1440);
    model.setRefreshHz(144);
    model.setVsync(false);
    model.setVerticalFovDegrees(74.0f);
    model.setMouseSensitivity(0.14f, 0.12f);
    model.setInvertMouseY(true);
    model.setAutoReload(false);
    CHECK(model.rebindKey(AppAction::ToggleRadar, AppKey::Tab, false));
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(shell.display().width == 2560 && shell.display().height == 1440);
    CHECK(shell.display().refreshHz == 144 && !shell.display().vsync);
    CHECK(approxEq(shell.display().verticalFovDegrees, 74.0f, 1e-3));
    CHECK(approxEq(shell.controls().settings().mouseYawDegPerCount, 0.14f, 1e-4));
    CHECK(shell.controls().settings().invertMouseY);
    CHECK(!shell.controls().settings().autoReload);
    CHECK(shell.controls().bindings().get(AppAction::ToggleRadar).primaryKey == AppKey::Tab);

    // Applying again with no edits returns false.
    CHECK(!model.apply(shell));

    // Reset working to factory defaults marks dirty until apply().
    model.resetWorkingToDefaults();
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(!shell.controls().settings().invertMouseY);
    CHECK(shell.controls().settings().autoReload);
    CHECK(approxEq(shell.display().verticalFovDegrees, defaultFov, 1e-3));

    // 2. LoadingCoordinator: staged progress, failure recovery, and completion transition.
    ShellController ctrl;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "load_m1";
    entry.selection.title = "Loader Test";
    entry.selection.zoneFile = "cretaceous13.zon";
    ctrl.setCatalog({entry});
    CHECK(ctrl.selectCatalogContractById("load_m1"));
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);

    LoadingCoordinator loader;
    CHECK(!loader.begin(ctrl)); // not in Loading state yet

    CHECK(ctrl.activateMenuItemId("start_hunt"));
    CHECK(ctrl.shell().router().state() == AppState::Loading);
    CHECK(loader.begin(ctrl));
    CHECK(loader.isActive());
    CHECK(loader.stage() == LoadStage::ZoneGeometry);
    CHECK(approxEq(ctrl.shell().router().loadProgress(), 0.0f, 1e-4));

    CHECK(loader.setStageProgress(ctrl, LoadStage::ZoneGeometry, 0.5f, "Reading heightfield"));
    CHECK(approxEq(loader.progress(), 0.20f, 1e-4));
    CHECK(approxEq(ctrl.shell().router().loadProgress(), 0.20f, 1e-4));

    // Simulate failure -> returns to ContractBriefing with error surfaced.
    CHECK(loader.fail(ctrl, "Missing zone texture"));
    CHECK(loader.isFailed());
    CHECK(!loader.isActive());
    CHECK(loader.error() == "Missing zone texture");
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
    CHECK(ctrl.shell().router().lastError() == "Missing zone texture");

    // Retry and complete all stages deterministically.
    CHECK(ctrl.activateMenuItemId("start_hunt"));
    CHECK(loader.begin(ctrl));
    CHECK(loader.advanceStage(ctrl)); // CatalogAssets (0.40)
    CHECK(loader.stage() == LoadStage::CatalogAssets);
    CHECK(approxEq(loader.progress(), 0.40f, 1e-4));
    CHECK(loader.advanceStage(ctrl)); // SessionEntities (0.70)
    CHECK(loader.stage() == LoadStage::SessionEntities);
    CHECK(approxEq(loader.progress(), 0.70f, 1e-4));
    CHECK(loader.advanceStage(ctrl)); // Finalize (0.90)
    CHECK(loader.stage() == LoadStage::Finalize);
    CHECK(approxEq(loader.progress(), 0.90f, 1e-4));
    CHECK(loader.advanceStage(ctrl)); // Completed -> LiveHunt (1.00)
    CHECK(loader.isCompleted());
    CHECK(!loader.isActive());
    CHECK(approxEq(loader.progress(), 1.0f, 1e-4));
    CHECK(ctrl.shell().router().state() == AppState::LiveHunt);
    CHECK(ctrl.shell().router().loadProgress() == 1.0f);
}

void testShellSessionDriverAndWin32HostSmoke() {
    using namespace pp::app;

    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_app_shell_win32_host_smoke";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    const std::filesystem::path iniPath = tmpDir / "settings.ini";
    const std::filesystem::path sssPath = tmpDir / "Missions.sss";

    {
        std::ofstream out(sssPath);
        out << "object smoke_m1:Mission\n"
            << "{\n"
            << "    set name \"Smoke Host Hunt\"\n"
            << "    set mapname \"cretaceous13.zon\"\n"
            << "    set timeofday \"07:15\"\n"
            << "    set trigger1 \"TRex 1800 male no 1 1 300 0 0 0 1 0\"\n"
            << "}\n";
    }

    const std::string iniStr = iniPath.string();
    const std::string sssStr = sssPath.string();
    const char* argv1[] = {
        "app_shell_smoke",
        "--settings", iniStr.c_str(),
        "--sss", sssStr.c_str(),
    };

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // Session 1: open settings, edit, verify revert, re-edit, apply, persist INI on shutdown.
    AppShellWin32Host host1;
    const auto start1 = host1.startup(5, argv1);
    CHECK(start1.ok && !start1.exitEarly);
    CHECK(start1.loadedCatalog);
    CHECK(host1.isInitialized());
    CHECK(!host1.shouldQuit());

    CHECK(host1.driver().openSettings());
    CHECK(host1.driver().controller().isSettingsOpen());
    CHECK(!host1.driver().settingsModel().isDirty());

    const float origFov = host1.driver().controller().shell().display().verticalFovDegrees;
    host1.driver().settingsModel().setVerticalFovDegrees(82.0f);
    host1.driver().settingsModel().setInvertMouseY(true);
    CHECK(host1.driver().settingsModel().isDirty());

    // Dismissing settings via Escape auto-reverts unsaved working edits.
    host1.dispatchWindowMessage(win32_msg::kKeyDown, 0x1Bu /* VK_ESCAPE */, 0);
    const auto dismissRep = host1.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(!dismissRep.session.controller.settingsOpen);
    CHECK(dismissRep.session.settingsSynced);
    CHECK(!dismissRep.session.settingsDirty);
    CHECK(approxEq(host1.driver().controller().shell().display().verticalFovDegrees, origFov, 1e-3));
    CHECK(!host1.driver().controller().shell().controls().settings().invertMouseY);
    host1.dispatchWindowMessage(win32_msg::kKeyUp, 0x1Bu /* VK_ESCAPE */, 0);
    host1.stepFrame(1.0 / 144.0, 0.002, noopStep);

    // Re-open settings, apply changes, verify FrameLimiter reconfigured for 144 Hz uncapped.
    CHECK(host1.driver().openSettings());
    host1.driver().settingsModel().setDisplayMode(DisplayMode::BorderlessFullscreen);
    host1.driver().settingsModel().setResolution(1920, 1080);
    host1.driver().settingsModel().setRefreshHz(144);
    host1.driver().settingsModel().setVsync(false);
    host1.driver().settingsModel().setVerticalFovDegrees(76.0f);
    host1.driver().settingsModel().setMouseSensitivity(0.13f, 0.11f);
    host1.driver().settingsModel().setInvertMouseY(true);
    host1.driver().settingsModel().setAutoReload(false);
    CHECK(host1.driver().settingsModel().rebindKey(AppAction::ToggleRadar, AppKey::Tab, false));
    CHECK(host1.applyWorkingSettings());
    CHECK(!host1.driver().settingsModel().isDirty());
    CHECK(host1.frameLimiter().isActive());
    CHECK(host1.frameLimiter().config().targetFps == 144);

    // Shutdown persists INI.
    CHECK(host1.shutdown(true));
    CHECK(!host1.isInitialized());
    CHECK(host1.shouldQuit());

    // Session 2: restart loading the persisted INI and verify full round-trip + load retry.
    const char* argv2[] = {
        "app_shell_smoke",
        "--settings", iniStr.c_str(),
        "--sss", sssStr.c_str(),
        "--contract", "smoke_m1",
    };

    AppShellWin32Host host2;
    const auto start2 = host2.startup(7, argv2);
    CHECK(start2.ok && !start2.exitEarly);
    CHECK(start2.loadedSettings);
    CHECK(start2.loadedCatalog);
    CHECK(start2.selectedInitialContract);

    const auto& disp2 = host2.driver().controller().shell().display();
    const auto& sens2 = host2.driver().controller().shell().controls().settings();
    CHECK(disp2.mode == DisplayMode::BorderlessFullscreen);
    CHECK(disp2.width == 1920 && disp2.height == 1080);
    CHECK(disp2.refreshHz == 144 && !disp2.vsync);
    CHECK(approxEq(disp2.verticalFovDegrees, 76.0f, 1e-3));
    CHECK(approxEq(sens2.mouseYawDegPerCount, 0.13f, 1e-4));
    CHECK(approxEq(sens2.mousePitchDegPerCount, 0.11f, 1e-4));
    CHECK(sens2.invertMouseY);
    CHECK(!sens2.autoReload);
    CHECK(host2.driver().controller().shell().controls().bindings().get(AppAction::ToggleRadar).primaryKey == AppKey::Tab);
    CHECK(host2.driver().controller().shell().router().state() == AppState::ContractBriefing);

    // Trigger start_hunt via Enter key and confirm auto-started LoadingCoordinator.
    host2.dispatchWindowMessage(win32_msg::kKeyDown, 0x0Du /* VK_RETURN */, 0);
    const auto loadStartRep = host2.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(loadStartRep.session.loadAutoStarted);
    CHECK(loadStartRep.session.controller.stateAfter == AppState::Loading);
    CHECK(host2.driver().loader().isActive());
    CHECK(host2.driver().loader().stage() == LoadStage::ZoneGeometry);
    host2.dispatchWindowMessage(win32_msg::kKeyUp, 0x0Du /* VK_RETURN */, 0);

    // Simulate load failure -> returns to ContractBriefing with error surfaced.
    CHECK(host2.driver().failLoad("corrupt zone header"));
    CHECK(host2.driver().loader().isFailed());
    CHECK(host2.driver().controller().shell().router().state() == AppState::ContractBriefing);
    CHECK(host2.driver().controller().shell().router().lastError() == "corrupt zone header");

    // Retry and step deterministically through all load stages -> LiveHunt.
    host2.stepFrame(1.0 / 144.0, 0.002, noopStep);
    host2.dispatchWindowMessage(win32_msg::kKeyDown, 0x0Du /* VK_RETURN */, 0);
    const auto retryRep = host2.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(retryRep.session.loadAutoStarted);
    CHECK(host2.driver().advanceLoadStage()); // CatalogAssets
    CHECK(host2.driver().advanceLoadStage()); // SessionEntities
    CHECK(host2.driver().advanceLoadStage()); // Finalize
    CHECK(host2.driver().advanceLoadStage()); // Completed -> LiveHunt
    CHECK(host2.driver().controller().shell().router().state() == AppState::LiveHunt);

    // WM_SIZE updates display dimensions, WM_DISPLAYCHANGE surfaces flag, WM_CLOSE quits cleanly.
    const std::intptr_t lParamSize = (static_cast<std::intptr_t>(720) << 16) | 1280;
    host2.dispatchWindowMessage(win32_window_msg::kSize, 0, lParamSize);
    host2.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, lParamSize);
    const auto resizeRep = host2.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(resizeRep.displayResized && resizeRep.displayChanged);
    CHECK(resizeRep.clientWidth == 1280 && resizeRep.clientHeight == 720);
    CHECK(host2.driver().controller().shell().display().width == 1280);
    CHECK(host2.driver().controller().shell().display().height == 720);
    CHECK(resizeRep.pace.active && !resizeRep.pace.overBudget);

    host2.dispatchWindowMessage(win32_window_msg::kClose, 0, 0);
    const auto closeRep = host2.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(closeRep.shouldQuit);
    CHECK(host2.driver().controller().shell().router().isExiting());

    std::filesystem::remove_all(tmpDir, ec);
}

void testRebindConflictReportAndHudBridge() {
    using namespace pp::app;

    // 1. SettingsMenuModel rebind conflict reports (key, mouse, pad).
    SettingsMenuModel model;
    const auto wBinding = model.working().bindings[static_cast<std::size_t>(AppAction::MoveForward)].primaryKey;
    CHECK(wBinding == AppKey::W);

    // Rebinding Reload onto W reports MoveForward/PrimaryKey conflict and clears W from MoveForward.
    const RebindResult keyRes = model.rebindKeyWithReport(AppAction::Reload, AppKey::W, false);
    CHECK(keyRes.ok);
    CHECK(keyRes.hadConflict());
    CHECK(keyRes.conflicts.size() == 1);
    CHECK(keyRes.conflicts[0].action == AppAction::MoveForward);
    CHECK(keyRes.conflicts[0].slot == SettingsRebindSlot::PrimaryKey);
    CHECK(keyRes.conflicts[0].label == appActionName(AppAction::MoveForward));
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::MoveForward)].primaryKey == AppKey::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Reload)].primaryKey == AppKey::W);
    CHECK(model.isDirty());

    // Binding None never reports a conflict.
    const RebindResult clearRes = model.rebindKeyWithReport(AppAction::Reload, AppKey::None, false);
    CHECK(clearRes.ok);
    CHECK(!clearRes.hadConflict());

    // Mouse conflict report.
    const AppMouseBtn fireBtn = model.working().bindings[static_cast<std::size_t>(AppAction::PrimaryFire)].mouse;
    CHECK(fireBtn != AppMouseBtn::None);
    const RebindResult mouseRes = model.rebindMouseWithReport(AppAction::Reload, fireBtn);
    CHECK(mouseRes.ok);
    CHECK(mouseRes.hadConflict());
    CHECK(mouseRes.conflicts[0].action == AppAction::PrimaryFire);
    CHECK(mouseRes.conflicts[0].slot == SettingsRebindSlot::Mouse);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::PrimaryFire)].mouse == AppMouseBtn::None);

    // Pad conflict report.
    const AppPadBtn firePad = model.working().bindings[static_cast<std::size_t>(AppAction::PrimaryFire)].pad;
    if (firePad != AppPadBtn::None) {
        const RebindResult padRes = model.rebindPadWithReport(AppAction::Reload, firePad);
        CHECK(padRes.ok);
        CHECK(padRes.hadConflict());
        CHECK(padRes.conflicts[0].action == AppAction::PrimaryFire);
        CHECK(padRes.conflicts[0].slot == SettingsRebindSlot::Pad);
        CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::PrimaryFire)].pad == AppPadBtn::None);
    }

    model.revert();
    CHECK(!model.isDirty());

    // 2. ShellHudViewState export across lifecycle states.
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_bridge_01";
    entry.selection.title = "Bridge Contract";
    entry.selection.zoneFile = "ZoneA.zon";
    entry.dinoDescription = "Raptor";
    driver.controller().setCatalog({entry});

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // MainMenu with settings open + dirty edit.
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(75.0f);
    ShellHudViewState view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::MainMenu);
    CHECK(view.settingsOpen);
    CHECK(view.settingsDirty);
    CHECK(!view.hasActiveBriefing && !view.hasActivePause && !view.hasActiveTrophy);
    CHECK(std::string(view.layoutTag) == "screen:mainmenu");
    CHECK(formatShellHudStatusLine(view).find("settings=open/dirty") != std::string::npos);

    // ContractBriefing.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::ContractBriefing);
    CHECK(view.hasActiveBriefing);
    CHECK(view.briefing.contractId == "hud_bridge_01");

    // Loading progress.
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.beginLoad("loading zone"));
    CHECK(driver.setLoadStageProgress(LoadStage::CatalogAssets, 0.5f, "catalog"));
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::Loading);
    CHECK(view.loadStatus.active);
    CHECK(view.loadStatus.progress > 0.25f && view.loadStatus.progress < 0.75f);

    // LiveHunt + PauseMenu.
    CHECK(driver.completeLoad());
    driver.advanceFrame(0.05, RawFrameInput{}, noopStep);
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::LiveHunt);
    CHECK(view.elapsedHuntSeconds > 0.0);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::PauseMenu);
    CHECK(view.hasActivePause);
    CHECK(view.pause.contractId == "hud_bridge_01");

    // TrophySummary.
    pp::HuntSummary summary{};
    summary.status = pp::MissionStatus::Succeeded;
    summary.missionName = "Bridge Contract";
    summary.elapsedSeconds = 42.0f;
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::TrophySummary);
    CHECK(view.hasActiveTrophy);
    CHECK(view.trophy.missionName == "Bridge Contract");
}

void testHighRefreshBudgetTelemetryAndHostRecovery() {
    using namespace pp::app;

    const int rates[] = {60, 120, 144, 240};
    for (int hz : rates) {
        AppShellWin32Host host;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "hr_budget";
        entry.selection.zoneFile = "ZoneA.zon";
        host.driver().controller().setCatalog({entry});

        DisplayConfig disp = host.driver().controller().shell().display();
        disp.refreshHz = hz;
        disp.vsync = false;
        host.driver().controller().shell().setDisplay(disp);
        host.frameLimiter().configureFromDisplay(disp, 0);

        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().controller().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        host.driver().controller().shell().resetDiagnostics();
        host.driver().controller().shell().clock().reset();

        const double dt = 1.0 / static_cast<double>(hz);
        const int totalFrames = hz * 2; // 2.0 seconds of sustained simulation
        int totalSteps = 0;
        auto countStep = [&](double, const FrameInputSnapshot&) { ++totalSteps; };

        for (int i = 0; i < totalFrames; ++i) {
            const auto rep = host.stepFrame(dt, dt * 0.25, countStep);
            CHECK(rep.pace.active);
            CHECK(!rep.pace.overBudget);
            CHECK(approxEq(rep.pace.targetFrameSeconds, dt, 1e-6));
            CHECK(rep.session.controller.frame.interpolationAlpha >= 0.0);
            CHECK(rep.session.controller.frame.interpolationAlpha < 1.0);
        }

        // Fixed timestep is 60 Hz => ~120 steps in 2.0 seconds.
        const auto& diag = host.driver().controller().shell().diagnostics();
        CHECK(diag.framesProcessed == static_cast<std::uint64_t>(totalFrames));
        CHECK(diag.totalStepsExecuted == static_cast<std::uint64_t>(totalSteps));
        CHECK(totalSteps >= 119 && totalSteps <= 121);
        CHECK(diag.droppedTimeFrames == 0);

        // Inject a transient 5.0 s frame spike: must clamp dt and drop excess time.
        const auto spikeRep = host.stepFrame(5.0, dt * 0.5, countStep);
        CHECK(spikeRep.session.controller.frame.droppedTime);
        CHECK(spikeRep.session.controller.frame.stepsExecuted <= host.driver().controller().shell().clock().config().maxStepsPerFrame);
        CHECK(host.driver().controller().shell().diagnostics().droppedTimeFrames == 1);

        // Focus-loss via WM_KILLFOCUS releases input and records focusLossEvents.
        host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);
        host.stepFrame(dt, dt * 0.25, countStep);
        host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
        const auto blurRep = host.stepFrame(dt, dt * 0.25, countStep);
        CHECK(blurRep.session.controller.frame.inputReleased);
        CHECK(host.driver().controller().shell().diagnostics().focusLossEvents >= 1);

        // Pause -> advance (0 steps) -> resume -> advance (steps resume cleanly).
        host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
        host.stepFrame(dt, dt * 0.25, countStep);
        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        int pauseSteps = 0;
        const auto pauseRep = host.stepFrame(0.25, dt * 0.25, [&](double, const FrameInputSnapshot&) { ++pauseSteps; });
        CHECK(pauseSteps == 0);
        CHECK(pauseRep.session.controller.frame.stepsExecuted == 0);

        CHECK(host.driver().controller().shell().router().resume() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        int resumeSteps = 0;
        host.stepFrame(0.05, dt * 0.25, [&](double, const FrameInputSnapshot&) { ++resumeSteps; });
        CHECK(resumeSteps >= 2);
    }
}

void testAudioCueBridgeAndSettingsDiff() {
    using namespace pp::app;

    // Settings diff: clean model produces empty diff.
    SettingsMenuModel model;
    CHECK(collectSettingsDiff(model).empty());
    CHECK(formatSettingsDiff(model).empty());

    // Modify display, sensitivity, and binding entries -> diff lists only changed keys.
    model.setResolution(1920, 1080);
    model.setVsync(false);
    model.setVerticalFovDegrees(78.0f);
    model.setInvertMouseY(true);
    model.setAutoReload(false);
    model.rebindKey(AppAction::Reload, AppKey::F, false);
    const auto diff = collectSettingsDiff(model);
    CHECK(diff.size() >= 6);
    const std::string diffText = formatSettingsDiff(model);
    CHECK(diffText.find("display.cl_fov:") != std::string::npos);
    CHECK(diffText.find("display.vsync:") != std::string::npos);
    CHECK(diffText.find("input.invert_mouse_y:") != std::string::npos);
    CHECK(diffText.find("input.game_autoreload:") != std::string::npos);
    CHECK(diffText.find("bind.Reload:") != std::string::npos);
    CHECK(diffText.find("display.refresh_hz:") == std::string::npos);

    // Revert clears diff.
    model.revert();
    CHECK(collectSettingsDiff(model).empty());
    CHECK(formatSettingsDiff(model).empty());

    // ShellAudioCueTracker: menu move, settings open/close, state transitions, load stages.
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_test";
    entry.selection.title = "Cue Test";
    entry.selection.zoneFile = "cue.zon";
    driver.controller().setCatalog({entry});

    ShellAudioCueTracker tracker;
    tracker.reset(driver);
    auto noop = [](double, const FrameInputSnapshot&) {};

    auto hasCue = [](const std::vector<ShellAudioCueEvent>& events, ShellAudioCueId id) {
        for (const auto& ev : events) {
            if (ev.id == id) return true;
        }
        return false;
    };

    // Menu move (Down arrow on MainMenu).
    RawFrameInput down{};
    down.setKey(AppKey::Down, true);
    auto step = driver.advanceFrame(1.0 / 60.0, down, noop);
    auto cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::MenuMove));

    // Open settings overlay.
    CHECK(driver.openSettings());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::SettingsOpened));

    // Close settings overlay via Escape.
    RawFrameInput esc{};
    esc.setKey(AppKey::Escape, true);
    step = driver.advanceFrame(1.0 / 60.0, esc, noop);
    cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::SettingsClosed));

    // Transition MainMenu -> ContractBriefing -> Loading -> LiveHunt.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::StateEnterBriefing));

    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.beginLoad());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::StateEnterLoading));
    CHECK(hasCue(cues, ShellAudioCueId::LoadStageAdvanced));

    CHECK(driver.completeLoad());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collect(driver, step);
    CHECK(hasCue(cues, ShellAudioCueId::StateEnterLiveHunt));
    CHECK(hasCue(cues, ShellAudioCueId::LoadCompleted));

    // Direct helper cues and cue names.
    const auto applied = ShellAudioCueTracker::makeSettingsAppliedCue(AppState::MainMenu, "ok");
    CHECK(applied.id == ShellAudioCueId::SettingsApplied);
    CHECK(std::strcmp(shellAudioCueName(applied.id), "SettingsApplied") == 0);
    const auto reverted = ShellAudioCueTracker::makeSettingsRevertedCue(AppState::MainMenu, "cancel");
    CHECK(reverted.id == ShellAudioCueId::SettingsReverted);
    CHECK(std::strcmp(shellAudioCueName(reverted.id), "SettingsReverted") == 0);
}

void testInputPromptHintsAndLoadFailureRecovery() {
    using namespace pp::app;

    // 1. Default and rebound input prompt hints across keyboard/mouse/gamepad.
    ActionBindingTable table;
    const auto liveHintsKb = buildStatePromptHints(table, AppState::LiveHunt, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveHintsKb.size() == 7);
    CHECK(liveHintsKb[0].preferredLabel == "LMB");
    CHECK(liveHintsKb[1].preferredLabel == "RMB");
    CHECK(liveHintsKb[2].preferredLabel == "R");
    CHECK(liveHintsKb[3].preferredLabel == "Ctrl");
    CHECK(liveHintsKb[4].preferredLabel == "Shift");
    CHECK(liveHintsKb[5].preferredLabel == "M");
    CHECK(liveHintsKb[6].preferredLabel == "Esc");

    const auto liveHintsPad = buildStatePromptHints(table, AppState::LiveHunt, PromptDeviceFamily::Gamepad);
    CHECK(liveHintsPad[0].preferredLabel == "RT");
    CHECK(liveHintsPad[2].preferredLabel == "X");
    CHECK(liveHintsPad[3].preferredLabel == "B");
    CHECK(liveHintsPad[6].preferredLabel == "Start");

    const auto slotHints = buildWeaponSlotPromptHints(table, PromptDeviceFamily::KeyboardMouse);
    CHECK(slotHints.size() == 6);
    CHECK(slotHints[0].preferredLabel == "1");
    CHECK(slotHints[5].preferredLabel == "6");

    // Rebind Reload to F and confirm prompt updates immediately.
    table.bindKey(AppAction::Reload, AppKey::F);
    const auto reloadHint = buildActionPromptHint(table, AppAction::Reload, "Reload", PromptDeviceFamily::KeyboardMouse);
    CHECK(reloadHint.preferredLabel == "F");
    CHECK(reloadHint.gamepadLabel == "X");

    // Auto fallback picks gamepad when keyboard/mouse is unbound.
    table.bindKey(AppAction::Reload, AppKey::None, false);
    table.bindKey(AppAction::Reload, AppKey::None, true);
    const auto reloadAuto = buildActionPromptHint(table, AppAction::Reload, "Reload", PromptDeviceFamily::Auto);
    CHECK(reloadAuto.preferredLabel == "X");

    const auto bar = formatPromptBarText(buildStatePromptHints(table, AppState::ContractBriefing, PromptDeviceFamily::KeyboardMouse));
    CHECK(bar.find("[Enter] Start Hunt") != std::string::npos);
    CHECK(bar.find("[Esc] Back") != std::string::npos);

    // 2. ShellSessionDriver::activateMenuItemId("start_hunt") auto-begins load when enabled.
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hint_test";
    entry.selection.title = "Hint Test Hunt";
    entry.selection.zoneFile = "test.zon";
    entry.description = "Verify prompt hints and load recovery.";
    driver.controller().setCatalog({entry});

    CHECK(driver.autoBeginLoadOnEnter());
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);

    ShellAudioCueTracker tracker;
    tracker.reset(driver);

    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().isActive());
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);

    ShellSessionStepReport startStep{};
    startStep.loadStatus = driver.loader().status();
    const auto startCues = tracker.collect(driver, startStep);
    bool sawEnterLoading = false;
    for (const auto& c : startCues) {
        if (c.id == ShellAudioCueId::StateEnterLoading) {
            sawEnterLoading = true;
        }
    }
    CHECK(sawEnterLoading);

    // Advance one stage, then fail load and verify audio cues emit StateEnterBriefing + LoadFailed.
    CHECK(driver.setLoadStageProgress(LoadStage::CatalogAssets, 0.5f, "Loading catalog"));
    CHECK(driver.failLoad("Missing test.zon"));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    CHECK(driver.loader().isFailed());
    CHECK(driver.loader().error() == "Missing test.zon");

    ShellSessionStepReport failStep{};
    failStep.loadStatus = driver.loader().status();
    const auto failCues = tracker.collect(driver, failStep);
    int briefingIdx = -1;
    int loadFailedIdx = -1;
    for (std::size_t i = 0; i < failCues.size(); ++i) {
        if (failCues[i].id == ShellAudioCueId::StateEnterBriefing && briefingIdx < 0) {
            briefingIdx = static_cast<int>(i);
        }
        if (failCues[i].id == ShellAudioCueId::LoadFailed && loadFailedIdx < 0) {
            loadFailedIdx = static_cast<int>(i);
            CHECK(failCues[i].detail == "Missing test.zon");
        }
    }
    CHECK(briefingIdx >= 0);
    CHECK(loadFailedIdx >= 0);

    // Retry from ContractBriefing with autoBeginLoadOnEnter disabled, then start manually and complete.
    driver.setAutoBeginLoadOnEnter(false);
    CHECK(!driver.autoBeginLoadOnEnter());
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(!driver.loader().isActive());

    CHECK(driver.beginLoad("Retry zone geometry"));
    CHECK(driver.loader().isActive());
    CHECK(!driver.loader().isFailed());
    CHECK(driver.advanceLoadStage());
    CHECK(driver.advanceLoadStage());
    CHECK(driver.advanceLoadStage());
    CHECK(driver.advanceLoadStage());
    CHECK(driver.loader().isCompleted());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
}

void testSettingsPresetsAndHudPromptHints() {
    using namespace pp::app;

    // 1. Preset names, descriptions, and parsing.
    CHECK(std::strcmp(shellSettingsPresetName(ShellSettingsPreset::Default), "default") == 0);
    CHECK(std::strcmp(shellSettingsPresetName(ShellSettingsPreset::HighRefreshCompetitive),
                      "high_refresh_competitive") == 0);
    CHECK(std::strcmp(shellSettingsPresetName(ShellSettingsPreset::ControllerCouch),
                      "controller_couch") == 0);
    CHECK(shellSettingsPresetDescription(ShellSettingsPreset::Default)[0] != '\0');
    CHECK(shellSettingsPresetDescription(ShellSettingsPreset::HighRefreshCompetitive)[0] != '\0');
    CHECK(shellSettingsPresetDescription(ShellSettingsPreset::ControllerCouch)[0] != '\0');

    ShellSettingsPreset parsed = ShellSettingsPreset::Default;
    CHECK(parseShellSettingsPreset("HIGH_REFRESH_COMPETITIVE", parsed));
    CHECK(parsed == ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(parseShellSettingsPreset("couch", parsed));
    CHECK(parsed == ShellSettingsPreset::ControllerCouch);
    CHECK(parseShellSettingsPreset("factory", parsed));
    CHECK(parsed == ShellSettingsPreset::Default);
    CHECK(!parseShellSettingsPreset("unknown_preset", parsed));

    // 2. Apply presets through SettingsMenuModel with full dirty/diff/revert/apply tracking.
    ShellSessionDriver driver;
    SettingsMenuModel& model = driver.settingsModel();
    model.syncFromShell(driver.controller().shell());
    CHECK(!model.isDirty());

    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    const auto compDiff = formatSettingsDiff(model);
    CHECK(compDiff.find("display.refresh_hz") != std::string::npos);
    CHECK(compDiff.find("display.vsync") != std::string::npos);
    CHECK(compDiff.find("display.cl_fov") != std::string::npos);
    CHECK(compDiff.find("input.game_autoreload") != std::string::npos);

    model.revert();
    CHECK(!model.isDirty());
    CHECK(collectSettingsDiff(model).empty());

    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.apply(driver.controller().shell()));
    CHECK(!model.isDirty());
    CHECK(driver.controller().shell().display().refreshHz == 240);
    CHECK(!driver.controller().shell().display().vsync);
    CHECK(std::fabs(driver.controller().shell().display().verticalFovDegrees - 90.0f) < 1e-4f);
    CHECK(!driver.controller().shell().controls().settings().autoReload);

    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    CHECK(model.working().display.refreshHz == 60);
    CHECK(model.working().display.vsync);
    CHECK(model.working().sensitivity.toggleCrouch);
    CHECK(model.working().sensitivity.toggleSprint);
    CHECK(model.working().sensitivity.autoReload);
    CHECK(model.apply(driver.controller().shell()));
    CHECK(driver.controller().shell().controls().settings().toggleCrouch);

    applySettingsPreset(model, ShellSettingsPreset::Default);
    CHECK(model.isDirty());
    CHECK(model.apply(driver.controller().shell()));
    CHECK(!model.isDirty());

    // 3. ShellHudViewState carries live promptHints and promptBarText.
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_prompt_test";
    entry.selection.title = "HUD Prompt Test";
    entry.selection.zoneFile = "test.zon";
    driver.controller().setCatalog({entry});

    auto view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::MainMenu);
    CHECK(view.promptDevice == PromptDeviceFamily::KeyboardMouse);
    CHECK(!view.promptHints.empty());
    CHECK(view.promptBarText.find("Select") != std::string::npos);

    // Rebinding Confirm immediately updates the snapshot's prompt glyphs.
    driver.controller().shell().controls().bindings().bindKey(AppAction::Confirm, AppKey::F);
    view = buildShellHudViewState(driver);
    CHECK(view.promptBarText.find("[F] Select") != std::string::npos);

    // Gamepad snapshot reflects gamepad bindings in ContractBriefing.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    view = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(view.state == AppState::ContractBriefing);
    CHECK(view.promptDevice == PromptDeviceFamily::Gamepad);
    CHECK(view.promptBarText.find("[A] Start Hunt") != std::string::npos);

    // Loading and Exiting expose empty prompt bars.
    CHECK(driver.activateMenuItemId("start_hunt"));
    view = buildShellHudViewState(driver);
    CHECK(view.state == AppState::Loading);
    CHECK(view.promptHints.empty());
    CHECK(view.promptBarText.empty());
}

void testCliPresetHudWeaponSlotsAndResetToMainMenu() {
    using namespace pp::app;

    // 1. CLI --preset parsing (space-separated, inline '=', invalid, and usage text).
    {
        const char* argv[] = {"app_shell", "--preset", "high_refresh_competitive"};
        const ShellCliArgs args = parseShellCliArgs(3, argv);
        CHECK(args.ok);
        CHECK(args.preset.has_value());
        CHECK(*args.preset == ShellSettingsPreset::HighRefreshCompetitive);
    }
    {
        const char* argv[] = {"app_shell", "--preset=controller_couch"};
        const ShellCliArgs args = parseShellCliArgs(2, argv);
        CHECK(args.ok);
        CHECK(args.preset.has_value());
        CHECK(*args.preset == ShellSettingsPreset::ControllerCouch);
    }
    {
        const char* argv[] = {"app_shell", "--preset", "bogus_preset"};
        const ShellCliArgs args = parseShellCliArgs(3, argv);
        CHECK(!args.ok);
        CHECK(args.error.find("--preset") != std::string::npos);
    }
    CHECK(formatShellCliUsage().find("--preset") != std::string::npos);

    // 2. initializeShellHost applies --preset before explicit CLI overrides.
    {
        ShellHostSession host{};
        const char* argv[] = {
            "app_shell",
            "--preset", "high_refresh_competitive",
            "--fov", "82",
            "--refresh", "144"
        };
        const ShellHostStartupResult res = initializeShellHost(host, 7, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        // Preset values retained where not overridden:
        CHECK(!host.controller.shell().display().vsync);
        CHECK(!host.controller.shell().controls().settings().autoReload);
        CHECK(!host.controller.shell().controls().settings().toggleCrouch);
        // Explicit CLI flags override preset:
        CHECK(std::fabs(host.controller.shell().display().verticalFovDegrees - 82.0f) < 1e-4f);
        CHECK(host.controller.shell().display().refreshHz == 144);
    }

    // 3. ShellHudViewState::weaponSlotHints empty outside LiveHunt, 6 live rebound slots in LiveHunt.
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "slot_reset_test";
    entry.selection.title = "Slot Reset Test";
    entry.selection.zoneFile = "test.zon";
    driver.controller().setCatalog({entry});

    CHECK(buildShellHudViewState(driver).weaponSlotHints.empty());
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(buildShellHudViewState(driver).weaponSlotHints.empty());
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(buildShellHudViewState(driver).weaponSlotHints.empty());
    CHECK(driver.completeLoad());

    driver.controller().shell().controls().bindings().bindKey(AppAction::Slot1, AppKey::Q);
    const auto liveView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveView.state == AppState::LiveHunt);
    CHECK(liveView.weaponSlotHints.size() == 6);
    CHECK(liveView.weaponSlotHints[0].preferredLabel == "Q");
    CHECK(liveView.weaponSlotHints[5].preferredLabel == "6");

    // 4. ShellSessionDriver::resetToMainMenu() cleanly tears down active hunt/load/settings.
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(!driver.loader().isActive());
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());

    // Idempotent when already on MainMenu, and clears open/dirty settings overlay.
    CHECK(driver.openSettings());
    driver.settingsModel().setRefreshHz(165);
    CHECK(driver.settingsModel().isDirty());
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());

    // Reset from active Loading stage.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.loader().isActive());
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(!driver.loader().isActive());

    // Reset from PauseMenu and TrophySummary.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    pp::HuntSummary summary{};
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    // Terminal Exiting state is preserved.
    CHECK(driver.controller().shell().router().requestExit() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(!driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().isExiting());
}

void testStartupPresetDiagnosticsSlotBarAndRestartHunt() {
    using namespace pp::app;

    // 1. ShellHostSession and AppShellWin32Host startup diagnostics include preset & display summary.
    {
        AppShellWin32Host host;
        const char* argv[] = {
            "app_shell",
            "--preset", "controller_couch",
            "--fov", "72",
            "--fps-cap", "120",
            "--width", "1920",
            "--height", "1080"
        };
        const ShellHostStartupResult res = host.startup(11, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(res.effectivePresetName == "controller_couch");
        CHECK(host.startupSummary() == res.startupSummary);
        CHECK(res.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(res.startupSummary.find("res=1920x1080@60Hz") != std::string::npos);
        CHECK(res.startupSummary.find("fov=72.0") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=120") != std::string::npos);
    }

    // Default startup diagnostics report preset=default.
    {
        ShellHostSession host{};
        const char* argv[] = {"app_shell"};
        const ShellHostStartupResult res = initializeShellHost(host, 1, argv);
        CHECK(res.ok);
        CHECK(res.effectivePreset == ShellSettingsPreset::Default);
        CHECK(res.effectivePresetName == "default");
        CHECK(res.startupSummary.find("preset=default") != std::string::npos);
    }

    // 2. ShellHudViewState::weaponSlotBarText formats rebound slots 1..6 only in LiveHunt.
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "restart_test";
    entry.selection.title = "Restart Test";
    entry.selection.zoneFile = "restart.zon";
    driver.controller().setCatalog({entry});

    CHECK(buildShellHudViewState(driver).weaponSlotBarText.empty());
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(buildShellHudViewState(driver).weaponSlotBarText.empty());
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(buildShellHudViewState(driver).weaponSlotBarText.empty());
    CHECK(driver.completeLoad());

    driver.controller().shell().controls().bindings().bindKey(AppAction::Slot1, AppKey::Q);
    const auto liveView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveView.weaponSlotBarText.find("[Q] 1") != std::string::npos);
    CHECK(liveView.weaponSlotBarText.find("[6] 6") != std::string::npos);
    CHECK(liveView.weaponSlotBarText == formatWeaponSlotPromptBar(liveView.weaponSlotHints));

    // 3. ShellSessionDriver::restartHunt() from LiveHunt -> Loading, preserving contract & emitting HuntRestarted cue.
    ShellAudioCueTracker tracker;
    tracker.reset(driver);
    auto noop = [](double, const FrameInputSnapshot&) {};

    CHECK(driver.restartHunt("Reloading zone"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.controller().shell().router().selectedContract().contractId == "restart_test");
    CHECK(driver.loader().isActive());
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());

    const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto cues = tracker.collect(driver, step);
    bool sawRestartCue = false;
    bool sawEnterLoadingCue = false;
    for (const auto& cue : cues) {
        if (cue.id == ShellAudioCueId::HuntRestarted) sawRestartCue = true;
        if (cue.id == ShellAudioCueId::StateEnterLoading) sawEnterLoadingCue = true;
    }
    CHECK(sawRestartCue);
    CHECK(sawEnterLoadingCue);
    CHECK(std::strcmp(shellAudioCueName(ShellAudioCueId::HuntRestarted), "HuntRestarted") == 0);

    // Restart from PauseMenu.
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.restartHunt());
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.controller().shell().router().selectedContract().contractId == "restart_test");
    CHECK(driver.loader().isActive());

    // Restart from TrophySummary.
    CHECK(driver.completeLoad());
    pp::HuntSummary summary{};
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.restartHunt());
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().isActive());

    // Restart fails cleanly when already Loading or Exiting.
    CHECK(!driver.restartHunt());
    CHECK(driver.controller().shell().router().requestExit() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(!driver.restartHunt());
}

void testMenuRestartHuntAndOverlaySummary() {
    using namespace pp::app;
    auto noop = [](double, const FrameInputSnapshot&) {};

    ContractCatalogEntry entry{};
    entry.selection.contractId = "nav_restart_test";
    entry.selection.title = "Raptor Ridge";
    entry.selection.zoneFile = "ridge.z";
    entry.selection.missionKey = "RaptorRidge";

    ShellSessionDriver driver;
    driver.controller().setCatalog({entry});
    ShellAudioCueTracker tracker;
    tracker.reset(driver);

    // 1. MainMenu overlay summary.
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("MainMenu") != std::string::npos);
        CHECK(!view.promptBarText.empty());
        CHECK(summary.find(view.promptBarText) != std::string::npos);
    }

    // 2. ContractBriefing overlay summary includes headline.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("ContractBriefing") != std::string::npos);
        CHECK(summary.find("Raptor Ridge") != std::string::npos);
    }

    // 3. Loading overlay summary includes percentage and message.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.setLoadStageProgress(LoadStage::ZoneGeometry, 0.5f, "Loading terrain"));
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("Loading") != std::string::npos);
        CHECK(summary.find("Loading terrain") != std::string::npos);
    }

    // 4. LiveHunt overlay summary includes elapsed time, prompt bar, and weapon slot bar.
    CHECK(driver.completeLoad());
    driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("LiveHunt") != std::string::npos);
        CHECK(summary.find("0:00") != std::string::npos);
        CHECK(!view.weaponSlotBarText.empty());
        CHECK(summary.find(view.weaponSlotBarText) != std::string::npos);
        if (!view.promptBarText.empty()) {
            CHECK(summary.find(view.promptBarText) != std::string::npos);
        }
    }

    // 5. PauseMenu keyboard navigation to "Restart Hunt" -> Loading with auto-started loader & HuntRestarted cue.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    tracker.reset(driver);
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("PauseMenu") != std::string::npos);
        CHECK(summary.find("Raptor Ridge") != std::string::npos);
    }
    // Release any prior edge, then press Down to select "restart" (index 1).
    driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    RawFrameInput downInput{};
    downInput.setKey(AppKey::Down);
    const auto moveStep = driver.advanceFrame(1.0 / 60.0, downInput, noop);
    CHECK(moveStep.controller.stateAfter == AppState::PauseMenu);
    CHECK(driver.controller().menu().selectedItem() != nullptr);
    CHECK(driver.controller().menu().selectedItem()->id == "restart");

    // Release Down, then press Enter to confirm "restart".
    driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    RawFrameInput confirmInput{};
    confirmInput.setKey(AppKey::Enter);
    const auto restartStep = driver.advanceFrame(1.0 / 60.0, confirmInput, noop);
    CHECK(restartStep.controller.activatedItemId == "restart");
    CHECK(restartStep.controller.stateAfter == AppState::Loading);
    CHECK(restartStep.loadAutoStarted);
    CHECK(restartStep.settingsSynced);
    CHECK(driver.controller().elapsedHuntSeconds() == 0.0);
    CHECK(driver.loader().isActive());
    const auto restartCues = tracker.collect(driver, restartStep);
    bool sawRestartCue = false;
    for (const auto& cue : restartCues) {
        if (cue.id == ShellAudioCueId::HuntRestarted) {
            sawRestartCue = true;
        }
    }
    CHECK(sawRestartCue);

    // 6. Direct activateMenuItemId("restart_hunt") from PauseMenu cleans up dirty settings & restarts loader.
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    driver.settingsModel().setVerticalFovDegrees(85.0f);
    CHECK(driver.settingsModel().isDirty());
    CHECK(driver.activateMenuItemId("restart_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(!driver.settingsModel().isDirty());
    CHECK(driver.loader().isActive());

    // 7. TrophySummary overlay summary & gamepad navigation to "Replay Contract" -> Loading.
    CHECK(driver.completeLoad());
    pp::HuntSummary trophy{};
    trophy.missionId = "nav_restart_test";
    trophy.missionName = "Raptor Ridge";
    trophy.mapName = "ridge.z";
    trophy.status = pp::MissionStatus::Succeeded;
    CHECK(driver.controller().shell().router().completeHunt(trophy) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    {
        const auto view = buildShellHudViewState(driver);
        const std::string summary = formatShellHudOverlaySummary(view);
        CHECK(summary.find("TrophySummary") != std::string::npos);
        CHECK(summary.find("Raptor Ridge") != std::string::npos);
        CHECK(summary.find("Succeeded") != std::string::npos);
    }
    CHECK(driver.controller().menu().selectedItem() != nullptr);
    CHECK(driver.controller().menu().selectedItem()->id == "replay");

    // Gamepad confirm activates "replay" and restarts into Loading.
    driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    RawFrameInput padConfirm{};
    padConfirm.padConnected = true;
    padConfirm.setPad(AppPadBtn::South);
    const auto replayStep = driver.advanceFrame(1.0 / 60.0, padConfirm, noop);
    CHECK(replayStep.controller.activatedItemId == "replay");
    CHECK(replayStep.controller.stateAfter == AppState::Loading);
    CHECK(replayStep.loadAutoStarted);
    CHECK(driver.loader().isActive());

    // 8. Direct activateMenuItemId("restart_hunt") from TrophySummary also restarts cleanly.
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().completeHunt(trophy) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.activateMenuItemId("restart_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().isActive());
}

void testHostSnapshotPauseQuickSettingsAndCueHistory() {
    using namespace pp::app;
    auto noop = [](double, const FrameInputSnapshot&) {};

    // 1. AppShellWin32Host overlay summary & combined startup+overlay status snapshot.
    AppShellWin32Host host;
    const std::string preStartupSnap = host.formatFrameStatusSnapshot();
    CHECK(preStartupSnap.find("MainMenu") != std::string::npos);
    CHECK(preStartupSnap.find(" || ") == std::string::npos);

    const char* argv[] = {
        "app_shell",
        "--preset", "high_refresh_competitive",
        "--width", "1920",
        "--height", "1080",
        "--fov", "82",
        "--fps-cap", "240"
    };
    const ShellHostStartupResult startup = host.startup(11, argv);
    CHECK(startup.ok);
    CHECK(!host.startupSummary().empty());

    const std::string postStartupSnap = host.formatFrameStatusSnapshot();
    CHECK(postStartupSnap.find("preset=high_refresh_competitive") != std::string::npos);
    CHECK(postStartupSnap.find(" || MainMenu") != std::string::npos);
    CHECK(postStartupSnap.find(host.formatOverlaySummary()) != std::string::npos);

    // 2. ShellSessionDriver::restartHunt() + PauseSnapshot quick-settings round-trip.
    ContractCatalogEntry entry{};
    entry.selection.contractId = "pause_qs_roundtrip";
    entry.selection.title = "Canyon Stalk";
    entry.selection.zoneFile = "canyon.z";
    host.driver().controller().setCatalog({entry});

    const float baseYaw = host.driver().controller().shell().controls().settings().mouseYawDegPerCount;
    const float baseFov = host.driver().controller().shell().display().verticalFovDegrees;
    const bool baseInvert = host.driver().controller().shell().controls().settings().invertMouseY;

    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();

    // Apply quick-settings deltas directly in PauseMenu.
    PauseQuickSettingsDelta delta{};
    delta.mouseSensScaleDelta = 0.25f;
    delta.fovDegreesDelta = 8.0f;
    delta.toggleInvertMouseY = true;
    CHECK(applyPauseQuickSettingsDelta(host.driver().controller().shell(), delta));
    const auto pausedSnap = buildPauseSnapshot(host.driver().controller().shell(), 12.5);
    CHECK(std::fabs(pausedSnap.mouseYawDegPerCount - (baseYaw * 1.25f)) < 1e-4f);
    CHECK(std::fabs(pausedSnap.verticalFovDegrees - (baseFov + 8.0f)) < 1e-3f);
    CHECK(pausedSnap.invertMouseY == !baseInvert);

    // Dirty working-copy edits reverted via SettingsMenuModel do not persist across restartHunt().
    host.driver().syncSettingsFromShell();
    host.driver().settingsModel().setVerticalFovDegrees(baseFov);
    host.driver().settingsModel().setInvertMouseY(baseInvert);
    host.driver().settingsModel().setMouseSensitivity(baseYaw, host.driver().controller().shell().controls().settings().mousePitchDegPerCount);
    CHECK(host.driver().settingsModel().isDirty());
    host.driver().revertSettings();
    CHECK(!host.driver().settingsModel().isDirty());

    // Now re-stage baseline values, apply them cleanly, and verify resetToMainMenu() keeps clean baseline.
    host.driver().settingsModel().setVerticalFovDegrees(baseFov);
    host.driver().settingsModel().setInvertMouseY(baseInvert);
    const float basePitch = baseYaw;
    host.driver().settingsModel().setMouseSensitivity(baseYaw, basePitch);
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(host.driver().applySettings(&host.frameLimiter(), host.hostSession().startup.effectiveFpsCap));
    CHECK(host.driver().restartHunt("Clean restart"));
    CHECK(host.driver().controller().shell().router().state() == AppState::Loading);
    CHECK(!host.driver().settingsModel().isDirty());

    // Also verify dirty edits made after restart do not survive resetToMainMenu().
    host.driver().settingsModel().setVerticalFovDegrees(baseFov + 15.0f);
    host.driver().settingsModel().setInvertMouseY(!baseInvert);
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(host.driver().resetToMainMenu());
    CHECK(host.driver().controller().shell().router().state() == AppState::MainMenu);
    CHECK(!host.driver().settingsModel().isDirty());
    CHECK(std::fabs(host.driver().controller().shell().display().verticalFovDegrees - baseFov) < 1e-3f);
    CHECK(host.driver().controller().shell().controls().settings().invertMouseY == baseInvert);
    CHECK(std::fabs(host.driver().controller().shell().controls().settings().mouseYawDegPerCount - baseYaw) < 1e-4f);

    // 3. ShellAudioCueTracker bounded history & formatShellAudioCueHistory().
    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(3);
    tracker.reset(host.driver());
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    const auto s1 = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(host.driver(), s1);
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    const auto s2 = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(host.driver(), s2);
    CHECK(host.driver().completeLoad());
    const auto s3 = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(host.driver(), s3);

    CHECK(tracker.history().size() <= 3);
    CHECK(!tracker.history().empty());
    const std::string histWithDetail = formatShellAudioCueHistory(tracker.history(), true);
    const std::string histNoDetail = formatShellAudioCueHistory(tracker.history(), false);
    CHECK(!histWithDetail.empty());
    CHECK(!histNoDetail.empty());
    CHECK(histNoDetail.find('(') == std::string::npos);

    // Direct formatting check on explicit sequence.
    const std::vector<ShellAudioCueEvent> seq = {
        {ShellAudioCueId::MenuConfirm, AppState::ContractBriefing, LoadStage::Idle, "start_hunt"},
        {ShellAudioCueId::StateEnterLoading, AppState::Loading, LoadStage::ZoneGeometry, "Loading"},
        {ShellAudioCueId::LoadCompleted, AppState::LiveHunt, LoadStage::Completed, "Load complete"},
    };
    CHECK(formatShellAudioCueHistory(seq, true) ==
          "MenuConfirm(start_hunt) -> StateEnterLoading(Loading) -> LoadCompleted(Load complete)");
    CHECK(formatShellAudioCueHistory(seq, false) ==
          "MenuConfirm -> StateEnterLoading -> LoadCompleted");

    tracker.clearHistory();
    CHECK(tracker.history().empty());
    tracker.setMaxHistory(0);
    tracker.recordHistory(seq);
    CHECK(tracker.history().empty());
}

void testFrameDiagnosticsAndSanitizationBoundaries() {
    using namespace pp::app;

    // 1. formatWin32HostFrameReport() across pace/resize/displayChange/quit flags.
    {
        Win32HostFrameReport idle{};
        CHECK(formatWin32HostFrameReport(idle) == "pace=off");

        Win32HostFrameReport okReport{};
        okReport.pace.active = true;
        okReport.pace.targetFrameSeconds = 1.0 / 120.0;
        okReport.pace.elapsedSeconds = 0.003;
        okReport.pace.remainingSeconds = okReport.pace.targetFrameSeconds - 0.003;
        okReport.pace.sleepSeconds = 0.0038;
        okReport.displayResized = true;
        okReport.clientWidth = 2560;
        okReport.clientHeight = 1440;
        const std::string okText = formatWin32HostFrameReport(okReport);
        CHECK(okText.find("pace=ok(") != std::string::npos);
        CHECK(okText.find("rem=") != std::string::npos);
        CHECK(okText.find("sleep=") != std::string::npos);
        CHECK(okText.find("resized=2560x1440") != std::string::npos);
        CHECK(okText.find("displayChanged=1") == std::string::npos);
        CHECK(okText.find("quit=1") == std::string::npos);

        Win32HostFrameReport overReport{};
        overReport.pace.active = true;
        overReport.pace.overBudget = true;
        overReport.pace.targetFrameSeconds = 1.0 / 144.0;
        overReport.pace.elapsedSeconds = 0.010;
        overReport.displayChanged = true;
        overReport.shouldQuit = true;
        const std::string overText = formatWin32HostFrameReport(overReport);
        CHECK(overText.find("pace=OVER(") != std::string::npos);
        CHECK(overText.find("displayChanged=1") != std::string::npos);
        CHECK(overText.find("quit=1") != std::string::npos);
    }

    // 2. AppShellWin32Host::formatFrameDiagnostics() combines report + startup + overlay.
    {
        AppShellWin32Host host;
        const char* argv[] = {"app_shell", "--preset", "default", "--fps-cap", "60"};
        CHECK(host.startup(5, argv).ok);
        Win32HostFrameReport rep{};
        rep.pace = host.frameLimiter().evaluate(0.005);
        rep.displayResized = true;
        rep.clientWidth = 1280;
        rep.clientHeight = 720;
        const std::string diag = host.formatFrameDiagnostics(rep);
        CHECK(diag.find("resized=1280x720") != std::string::npos);
        CHECK(diag.find(" | ") != std::string::npos);
        CHECK(diag.find("preset=default") != std::string::npos);
        CHECK(diag.find(" || MainMenu") != std::string::npos);
    }

    // 3. Independent mouseYaw/mousePitch clamping & PauseQuickSettingsDelta boundaries.
    {
        AppShell shell;
        SettingsMenuModel model(shell);
        // Set asymmetric sensitivities via SettingsMenuModel: yaw clamped high, pitch clamped low.
        model.setMouseSensitivity(5.0f, 0.0001f);
        CHECK(std::fabs(model.working().sensitivity.mouseYawDegPerCount - 2.0f) < 1e-5f);
        CHECK(std::fabs(model.working().sensitivity.mousePitchDegPerCount - 0.005f) < 1e-5f);
        CHECK(model.apply(shell));
        CHECK(std::fabs(shell.controls().settings().mouseYawDegPerCount - 2.0f) < 1e-5f);
        CHECK(std::fabs(shell.controls().settings().mousePitchDegPerCount - 0.005f) < 1e-5f);

        // Set yaw near max (1.9f) and pitch moderate (0.2f), then scale +0.5f via quick delta:
        // yaw clamps independently at 2.0f while pitch scales cleanly to 0.3f.
        model.setMouseSensitivity(1.9f, 0.2f);
        model.setScopeZoomSensitivityMultiplier(0.95f);
        CHECK(model.apply(shell));

        PauseQuickSettingsDelta delta{};
        delta.mouseSensScaleDelta = 0.5f;
        delta.scopeSensDelta = 0.5f;
        CHECK(applyPauseQuickSettingsDelta(shell, delta));
        CHECK(std::fabs(shell.controls().settings().mouseYawDegPerCount - 2.0f) < 1e-5f);
        CHECK(std::fabs(shell.controls().settings().mousePitchDegPerCount - 0.3f) < 1e-5f);
        CHECK(std::fabs(shell.controls().settings().scopeZoomSensMultiplier - 1.0f) < 1e-5f);

        // Out-of-range / non-finite mouseSensScaleDelta and already-clamped scopeSensDelta return false.
        PauseQuickSettingsDelta noopDelta{};
        noopDelta.mouseSensScaleDelta = -0.99f; // factor 0.01 <= 0.05 -> ignored
        noopDelta.scopeSensDelta = 0.2f;        // already clamped at 1.0f
        CHECK(!applyPauseQuickSettingsDelta(shell, noopDelta));

        PauseQuickSettingsDelta nanDelta{};
        nanDelta.mouseSensScaleDelta = std::numeric_limits<float>::quiet_NaN();
        nanDelta.scopeSensDelta = std::numeric_limits<float>::infinity();
        nanDelta.fovDegreesDelta = std::numeric_limits<float>::quiet_NaN();
        CHECK(!applyPauseQuickSettingsDelta(shell, nanDelta));

        // FOV already at upper clamp (120 deg) returns false on positive delta.
        DisplayConfig disp = shell.display();
        disp.verticalFovDegrees = 120.0f;
        shell.setDisplay(sanitizeDisplayConfig(disp));
        PauseQuickSettingsDelta fovHi{};
        fovHi.fovDegreesDelta = 5.0f;
        CHECK(!applyPauseQuickSettingsDelta(shell, fovHi));
        // Negative delta moves back off clamp and returns true.
        PauseQuickSettingsDelta fovDown{};
        fovDown.fovDegreesDelta = -5.0f;
        CHECK(applyPauseQuickSettingsDelta(shell, fovDown));
        CHECK(std::fabs(shell.display().verticalFovDegrees - 115.0f) < 1e-3f);
    }
}

void testBudgetStatsCompactDiffAndCombinedWin32Messages() {
    using namespace pp::app;

    // 1. Win32FrameBudgetStats rolling counters & formatter.
    {
        Win32FrameBudgetStats stats;
        CHECK(stats.totalFrames == 0);
        CHECK(stats.pacedFrames == 0);
        CHECK(stats.overBudgetFrames == 0);
        CHECK(approxEq(stats.overBudgetRatio(), 0.0));
        CHECK(formatWin32FrameBudgetStats(stats) == "budget=off");

        FramePaceDecision inactive{};
        inactive.active = false;
        inactive.elapsedSeconds = 0.004;
        stats.record(inactive);
        CHECK(stats.totalFrames == 1);
        CHECK(stats.pacedFrames == 0);
        CHECK(approxEq(stats.maxElapsedSeconds, 0.004, 1e-6));
        CHECK(formatWin32FrameBudgetStats(stats) == "budget=off");

        FramePaceDecision ok{};
        ok.active = true;
        ok.overBudget = false;
        ok.targetFrameSeconds = 1.0 / 120.0;
        ok.elapsedSeconds = 0.005;
        stats.record(ok);

        FramePaceDecision over{};
        over.active = true;
        over.overBudget = true;
        over.targetFrameSeconds = 1.0 / 120.0;
        over.elapsedSeconds = 0.012;
        stats.record(over);

        CHECK(stats.totalFrames == 3);
        CHECK(stats.pacedFrames == 2);
        CHECK(stats.overBudgetFrames == 1);
        CHECK(approxEq(stats.overBudgetRatio(), 0.5, 1e-6));
        CHECK(approxEq(stats.maxElapsedSeconds, 0.012, 1e-6));
        CHECK(approxEq(stats.maxOverBudgetSeconds, 0.012 - (1.0 / 120.0), 1e-6));

        const std::string text = formatWin32FrameBudgetStats(stats);
        CHECK(text.find("budget=1/2(50.0%)") != std::string::npos);
        CHECK(text.find("max=12.00ms") != std::string::npos);
        CHECK(text.find("maxOver=") != std::string::npos);

        stats.reset();
        CHECK(stats.totalFrames == 0);
        CHECK(stats.pacedFrames == 0);
        CHECK(formatWin32FrameBudgetStats(stats) == "budget=off");
    }

    // 2. formatSettingsDiffCompact() and SettingsMenuModel::diffSummaryLine().
    {
        AppShell shell;
        SettingsMenuModel model(shell);
        CHECK(formatSettingsDiffCompact(model).empty());
        CHECK(model.diffSummaryLine().empty());

        model.setVerticalFovDegrees(75.0f);
        CHECK(formatSettingsDiffCompact(model, 0) == "1 change");
        CHECK(model.diffSummaryLine().find("display.cl_fov:") != std::string::npos);
        CHECK(model.diffSummaryLine().find("->75") != std::string::npos);
        CHECK(model.diffSummaryLine().find('\n') == std::string::npos);

        model.setResolution(2560, 1440);
        model.setRefreshHz(144);
        model.setVsync(false);
        CHECK(formatSettingsDiffCompact(model, 0) == "5 changes");

        const std::string truncated = model.diffSummaryLine(2);
        CHECK(truncated.find(", ") != std::string::npos);
        CHECK(truncated.find("(+3 more)") != std::string::npos);
        CHECK(truncated.find('\n') == std::string::npos);

        const std::string full = model.diffSummaryLine(10);
        CHECK(full.find("more)") == std::string::npos);

        model.revert();
        CHECK(model.diffSummaryLine().empty());

        model.setRefreshHz(144);
        CHECK(!model.diffSummaryLine().empty());
        CHECK(model.apply(shell));
        CHECK(model.diffSummaryLine().empty());
    }

    // 3. Combined WM_SIZE + WM_DISPLAYCHANGE + WM_KILLFOCUS in a single frame
    //    with AppShellWin32Host::stepFrame(...) and formatFrameDiagnostics(...).
    {
        AppShellWin32Host host;
        const char* argv[] = {"app_shell", "--preset", "high_refresh_competitive", "--fps-cap", "144"};
        CHECK(host.startup(5, argv).ok);
        CHECK(host.budgetStats().totalFrames == 0);

        auto noop = [](double, const FrameInputSnapshot&) {};

        // Step a healthy frame and an over-budget frame at 144 Hz.
        const auto okRep = host.stepFrame(1.0 / 144.0, 0.004, noop);
        CHECK(!okRep.pace.overBudget);
        const auto overRep = host.stepFrame(1.0 / 144.0, 0.011, noop);
        CHECK(overRep.pace.overBudget);
        CHECK(host.budgetStats().pacedFrames == 2);
        CHECK(host.budgetStats().overBudgetFrames == 1);

        // Queue a key press, then combine WM_SIZE + WM_DISPLAYCHANGE + WM_KILLFOCUS before next stepFrame.
        const auto keyDown = host.dispatchWindowMessage(win32_msg::kKeyDown, static_cast<std::uintptr_t>('W'), 0);
        CHECK(keyDown.handled);

        const std::intptr_t newSize = static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(1080u) << 16) | static_cast<std::uint32_t>(1920u));
        const auto sizeRes = host.dispatchWindowMessage(win32_window_msg::kSize, 0, newSize);
        CHECK(sizeRes.sizeChanged);
        CHECK(sizeRes.width == 1920 && sizeRes.height == 1080);

        const auto dispRes = host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, newSize);
        CHECK(dispRes.displayChanged);

        const auto focusRes = host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
        CHECK(focusRes.handled);
        CHECK(!host.windowPump().isFocused());

        const auto combined = host.stepFrame(1.0 / 144.0, 0.005, noop);
        CHECK(combined.displayResized);
        CHECK(combined.displayChanged);
        CHECK(combined.clientWidth == 1920);
        CHECK(combined.clientHeight == 1080);
        CHECK(combined.session.controller.frame.inputReleased);
        CHECK(host.driver().controller().shell().display().width == 1920);
        CHECK(host.driver().controller().shell().display().height == 1080);
        CHECK(host.budgetStats().pacedFrames == 3);
        CHECK(host.budgetStats().overBudgetFrames == 1);

        const std::string diag = host.formatFrameDiagnostics(combined);
        CHECK(diag.find("resized=1920x1080") != std::string::npos);
        CHECK(diag.find("displayChanged=1") != std::string::npos);
        CHECK(diag.find("budget=1/3(") != std::string::npos);
        CHECK(diag.find("max=11.00ms") != std::string::npos);
        CHECK(diag.find(" || MainMenu") != std::string::npos);

        // Next frame clears single-frame resize/displayChanged flags.
        const auto next = host.stepFrame(1.0 / 144.0, 0.004, noop);
        CHECK(!next.displayResized);
        CHECK(!next.displayChanged);

        host.resetBudgetStats();
        CHECK(host.budgetStats().totalFrames == 0);
        CHECK(host.formatFrameDiagnostics(next).find("budget=off") != std::string::npos);
    }
}

void testRollingBudgetBreakdownAndHudPendingDiff() {
    using namespace pp::app;

    // 1. Rolling-window spike stats and per-state breakdown.
    {
        Win32FrameBudgetStats stats;
        CHECK(formatWin32StateBudgetBreakdown(stats) == "none");
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.0));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.0));

        // Record a spike in Loading, then fill the recent window with healthy LiveHunt frames.
        FramePaceDecision loadSpike{};
        loadSpike.active = true;
        loadSpike.overBudget = true;
        loadSpike.targetFrameSeconds = 1.0 / 120.0;
        loadSpike.elapsedSeconds = 0.025;
        stats.record(loadSpike, AppState::Loading);

        CHECK(stats.stateStats(AppState::Loading).pacedFrames == 1);
        CHECK(stats.stateStats(AppState::Loading).overBudgetFrames == 1);
        CHECK(approxEq(stats.stateStats(AppState::Loading).maxElapsedSeconds, 0.025, 1e-6));
        CHECK(stats.stateStats(AppState::LiveHunt).pacedFrames == 0);
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.025, 1e-6));

        for (std::size_t i = 0; i < Win32FrameBudgetStats::kRecentWindowSize; ++i) {
            FramePaceDecision ok{};
            ok.active = true;
            ok.overBudget = false;
            ok.targetFrameSeconds = 1.0 / 120.0;
            ok.elapsedSeconds = (i == 0) ? 0.008 : 0.004;
            stats.record(ok, AppState::LiveHunt);
        }

        // Loading spike is preserved in cumulative/per-state stats, but evicted from the rolling window.
        CHECK(approxEq(stats.maxElapsedSeconds, 0.025, 1e-6));
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.008, 1e-6));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.004, 1e-6));
        CHECK(stats.stateStats(AppState::LiveHunt).pacedFrames == Win32FrameBudgetStats::kRecentWindowSize);
        CHECK(stats.stateStats(AppState::LiveHunt).overBudgetFrames == 0);

        const std::string formatted = formatWin32FrameBudgetStats(stats);
        CHECK(formatted.find("p95=4.00ms") != std::string::npos);

        const std::string breakdown = formatWin32StateBudgetBreakdown(stats);
        CHECK(breakdown.find("Loading=1/1(max=25.00ms)") != std::string::npos);
        CHECK(breakdown.find("LiveHunt=0/64(max=8.00ms)") != std::string::npos);
    }

    // 2. ShellHudViewState & PauseSnapshot automatically surface SettingsMenuModel::diffSummaryLine()
    //    when settingsOpen && settingsDirty.
    {
        ShellSessionDriver driver;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "hud_diff_01";
        entry.selection.title = "Pending Diff Hunt";
        entry.selection.zoneFile = "diff.zon";
        driver.controller().setCatalog({entry});

        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();

        // Clean pause view has no pending diff summary.
        auto view = buildShellHudViewState(driver);
        CHECK(view.hasActivePause);
        CHECK(view.settingsDiffSummary.empty());
        CHECK(view.pause.pendingSettingsDiff.empty());
        CHECK(formatShellHudStatusLine(view).find("pending=[") == std::string::npos);
        CHECK(formatShellHudOverlaySummary(view).find("pending:") == std::string::npos);

        // Open settings and make a dirty edit.
        CHECK(driver.openSettings());
        driver.settingsModel().setVerticalFovDegrees(85.0f);
        view = buildShellHudViewState(driver);
        CHECK(view.settingsOpen && view.settingsDirty);
        CHECK(view.settingsDiffSummary.find("display.cl_fov:") != std::string::npos);
        CHECK(view.pause.pendingSettingsDiff == view.settingsDiffSummary);
        CHECK(formatPauseSnapshotText(view.pause).find("Pending: " + view.settingsDiffSummary) != std::string::npos);
        CHECK(formatShellHudStatusLine(view).find("pending=[display.cl_fov:") != std::string::npos);
        CHECK(formatShellHudOverlaySummary(view).find(" | pending: display.cl_fov:") != std::string::npos);

        // Applying settings clears dirty state and removes pending diff from HUD/pause views.
        CHECK(driver.applySettings());
        view = buildShellHudViewState(driver);
        CHECK(!view.settingsDirty);
        CHECK(view.settingsDiffSummary.empty());
        CHECK(view.pause.pendingSettingsDiff.empty());
        CHECK(formatShellHudStatusLine(view).find("pending=[") == std::string::npos);
    }
}

void testHostBudgetSummaryAndPauseEscapeRevert() {
    using namespace pp::app;

    // 1. AppShellWin32Host::formatBudgetSummary() reports "budget=off" before paced frames
    //    and combines rolling budget stats with per-state breakdown afterwards.
    {
        AppShellWin32Host host;
        CHECK(host.formatBudgetSummary() == "budget=off");

        const char* argv[] = {"app_shell_test", "--refresh", "120", "--no-vsync"};
        const auto start = host.startup(4, argv);
        CHECK(start.ok && !start.exitEarly);

        ContractCatalogEntry entry{};
        entry.selection.contractId = "budget_sum_01";
        entry.selection.title = "Budget Summary Hunt";
        entry.selection.zoneFile = "sum.zon";
        host.driver().controller().setCatalog({entry});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());

        auto noop = [](double, const FrameInputSnapshot&) {};
        const auto repOk = host.stepFrame(1.0 / 120.0, 0.004, noop);
        CHECK(!repOk.pace.overBudget);
        const auto repOver = host.stepFrame(1.0 / 120.0, 0.012, noop);
        CHECK(repOver.pace.overBudget);

        const std::string summary = host.formatBudgetSummary();
        CHECK(summary.find("budget=1/2(") != std::string::npos);
        CHECK(summary.find("p95=") != std::string::npos);
        CHECK(summary.find("[LiveHunt=1/2(max=12.00ms)]") != std::string::npos);

        host.resetBudgetStats();
        CHECK(host.formatBudgetSummary() == "budget=off");
    }

    // 2. Dirty settings edits opened from PauseMenu auto-revert cleanly on Escape/cancel.
    {
        ShellSessionDriver driver;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "pause_revert_01";
        entry.selection.title = "Pause Revert Hunt";
        entry.selection.zoneFile = "revert.zon";
        driver.controller().setCatalog({entry});

        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();

        const float origFov = driver.controller().shell().display().verticalFovDegrees;
        const float origSens = driver.controller().shell().controls().settings().mouseYawDegPerCount;

        CHECK(driver.openSettings());
        CHECK(driver.controller().isSettingsOpen());
        driver.settingsModel().setVerticalFovDegrees(origFov + 20.0f);
        driver.settingsModel().setMouseSensitivity(origSens * 2.0f, origSens * 2.0f);
        CHECK(driver.settingsModel().isDirty());

        auto noop = [](double, const FrameInputSnapshot&) {};
        RawFrameInput escDown{};
        escDown.setKey(AppKey::Escape, true);
        const auto step = driver.advanceFrame(1.0 / 60.0, escDown, noop);

        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(step.settingsSynced);
        CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, origFov, 1e-4));
        CHECK(approxEq(driver.controller().shell().controls().settings().mouseYawDegPerCount, origSens, 1e-5));
        CHECK(approxEq(driver.settingsModel().working().display.verticalFovDegrees, origFov, 1e-4));
        CHECK(approxEq(driver.settingsModel().working().sensitivity.mouseYawDegPerCount, origSens, 1e-5));
    }
}

void testPauseCancelDistinctBindingsAndShutdownSummary() {
    using namespace pp::app;

    // 1. Distinct Pause vs Cancel bindings (e.g. M/Start vs Escape/East) while PauseMenu settings overlay is open.
    {
        ShellSessionDriver driver;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "pause_cancel_01";
        entry.selection.title = "Pause Cancel Test";
        entry.selection.zoneFile = "pc.zon";
        driver.controller().setCatalog({entry});

        CHECK(!driver.shouldSuppressPauseToggle());
        CHECK(driver.pauseAndCancelShareBinding()); // Default Pause and Cancel share Escape.

        // Rebind Pause to M + Start, keeping Cancel on Escape + East.
        ActionBindingTable& binds = driver.controller().shell().controls().bindings();
        binds.bindKey(AppAction::Pause, AppKey::M, false);
        binds.bindPad(AppAction::Pause, AppPadBtn::Start);
        binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
        binds.bindPad(AppAction::Cancel, AppPadBtn::East);
        CHECK(!driver.pauseAndCancelShareBinding());

        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(!driver.shouldSuppressPauseToggle());

        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(!driver.shouldSuppressPauseToggle());

        CHECK(driver.openSettings());
        CHECK(driver.shouldSuppressPauseToggle());
        const auto distinctKbHud = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(distinctKbHud.pauseToggleSuppressed);
        CHECK(!distinctKbHud.pauseAndCancelShareBinding);
        CHECK(distinctKbHud.promptBarText.find("[Esc] Close") != std::string::npos);
        CHECK(distinctKbHud.promptBarText.find("[M] Pause (Suppressed)") != std::string::npos);
        const auto distinctPadHud = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(distinctPadHud.promptBarText.find("[B] Close") != std::string::npos);
        CHECK(distinctPadHud.promptBarText.find("[Start] Pause (Suppressed)") != std::string::npos);
        driver.settingsModel().setVerticalFovDegrees(88.0f);
        CHECK(driver.settingsModel().isDirty());

        auto noop = [](double, const FrameInputSnapshot&) {};

        // Pressing Pause (Start / M) is suppressed: stays on PauseMenu with settings still open.
        RawFrameInput pausePad{};
        pausePad.padConnected = true;
        pausePad.setPad(AppPadBtn::Start, true);
        const auto pauseStep = driver.advanceFrame(1.0 / 60.0, pausePad, noop);
        CHECK(pauseStep.controller.pauseToggleSuppressed);
        CHECK(!pauseStep.controller.cancelled);
        CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
        CHECK(driver.controller().isSettingsOpen());
        CHECK(driver.settingsModel().isDirty());

        // Pressing Cancel (East) closes settings overlay and auto-reverts dirty edits.
        RawFrameInput cancelPad{};
        cancelPad.padConnected = true;
        cancelPad.setPad(AppPadBtn::East, true);
        const auto cancelStep = driver.advanceFrame(1.0 / 60.0, cancelPad, noop);
        CHECK(cancelStep.controller.pauseToggleSuppressed);
        CHECK(cancelStep.controller.cancelled);
        CHECK(cancelStep.settingsSynced);
        CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(!driver.shouldSuppressPauseToggle());
    }

    // 2. AppShellWin32Host shutdown summary helper reports saved/skipped status + final budget summary.
    {
        AppShellWin32Host hostNoSave;
        const char* argvNoSave[] = {"app_shell_test", "--refresh", "144", "--no-vsync"};
        const auto start1 = hostNoSave.startup(4, argvNoSave);
        CHECK(start1.ok && !start1.exitEarly);
        auto noop = [](double, const FrameInputSnapshot&) {};
        (void)hostNoSave.stepFrame(1.0 / 144.0, 0.004, noop);
        CHECK(hostNoSave.shutdown(false));
        CHECK(hostNoSave.lastShutdownSummary().find("shutdown settings=skipped ") == 0);
        CHECK(hostNoSave.lastShutdownSummary().find("budget=0/1(") != std::string::npos);

        // Re-running startup clears previous shutdown summary.
        const auto start2 = hostNoSave.startup(4, argvNoSave);
        CHECK(start2.ok && !start2.exitEarly);
        CHECK(hostNoSave.lastShutdownSummary().empty());

        const auto tmpIni = std::filesystem::temp_directory_path() / "pp_app_shell_shutdown_summary.ini";
        std::error_code ec;
        std::filesystem::remove(tmpIni, ec);
        const std::string iniArg = tmpIni.string();
        const char* argvSave[] = {"app_shell_test", "--refresh", "120", "--no-vsync", "--settings", iniArg.c_str()};
        AppShellWin32Host hostSave;
        const auto start3 = hostSave.startup(6, argvSave);
        CHECK(start3.ok && !start3.exitEarly);
        (void)hostSave.stepFrame(1.0 / 120.0, 0.015, noop);
        CHECK(hostSave.shutdown(true));
        CHECK(hostSave.lastShutdownSummary().find("shutdown settings=saved ") == 0);
        CHECK(hostSave.lastShutdownSummary().find("budget=1/1(") != std::string::npos);
        CHECK(hostSave.lastShutdownSummary().find("[MainMenu=1/1(max=15.00ms)]") != std::string::npos);
        std::filesystem::remove(tmpIni, ec);

        // Passing an existing directory as --settings forces save failure -> "shutdown settings=failed".
        const auto tmpDirPath = std::filesystem::temp_directory_path() / "pp_app_shell_shutdown_fail_dir";
        std::filesystem::create_directories(tmpDirPath, ec);
        const std::string dirArg = tmpDirPath.string();
        const char* argvFail[] = {"app_shell_test", "--refresh", "120", "--no-vsync", "--settings", dirArg.c_str()};
        AppShellWin32Host hostFail;
        const auto startFail = hostFail.startup(6, argvFail);
        CHECK(startFail.ok && !startFail.exitEarly);
        (void)hostFail.stepFrame(1.0 / 120.0, 0.004, noop);
        CHECK(!hostFail.shutdown(true));
        CHECK(hostFail.lastShutdownSummary().find("shutdown settings=failed ") == 0);
        CHECK(hostFail.lastShutdownSummary().find("budget=0/1(") != std::string::npos);
        std::filesystem::remove_all(tmpDirPath, ec);
    }
}

void testPauseSettingsFooterAndResetToMainMenuDirty() {
    using namespace pp::app;

    auto makeContract = []() {
        ContractCatalogEntry c{};
        c.selection.contractId = "footer_reset_hunt";
        c.selection.title = "Footer Reset Hunt";
        c.selection.zoneFile = "cretaceous13.zon";
        return c;
    };

    // 1. Clean & dirty pause settings footer with shared Escape/East bindings.
    {
        ShellSessionDriver driver;
        driver.controller().setCatalog({makeContract()});
        CHECK(buildShellHudViewState(driver).pauseSettingsFooterText.empty());

        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();

        // PauseMenu without settings open -> footer empty.
        CHECK(buildShellHudViewState(driver).pauseSettingsFooterText.empty());

        // Open settings (clean).
        CHECK(driver.openSettings());
        const auto cleanKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(cleanKb.pauseToggleSuppressed);
        CHECK(cleanKb.pauseAndCancelShareBinding);
        CHECK(cleanKb.pauseSettingsFooterText == "[Esc] Close");
        const auto cleanPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(cleanPad.pauseSettingsFooterText == "[B] Close");

        // Dirty settings -> includes Apply / Revert and compact diff.
        const float origFov = driver.controller().shell().display().verticalFovDegrees;
        driver.settingsModel().setVerticalFovDegrees(85.0f);
        const auto dirtyKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(dirtyKb.settingsDirty);
        CHECK(dirtyKb.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
        CHECK(dirtyKb.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
        CHECK(dirtyKb.pauseSettingsFooterText.find("display.cl_fov:") != std::string::npos);
        CHECK(dirtyKb.pauseSettingsFooterText == formatPauseSettingsFooter(dirtyKb));

        // resetToMainMenu() while open and dirty on PauseMenu clears overlay, dirty flag, and suppression.
        CHECK(driver.resetToMainMenu());
        CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(!driver.shouldSuppressPauseToggle());
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, origFov));
        const auto afterResetHud = buildShellHudViewState(driver);
        CHECK(afterResetHud.pauseSettingsFooterText.empty());
        CHECK(!afterResetHud.settingsOpen);
        CHECK(!afterResetHud.settingsDirty);
        CHECK(!afterResetHud.pauseToggleSuppressed);
    }

    // 2. Distinct Pause/Cancel bindings (M/Start vs Escape/East) show suppressed Pause in footer.
    {
        ShellSessionDriver driver;
        driver.controller().setCatalog({makeContract()});
        ActionBindingTable bindings = driver.controller().shell().controls().bindings();
        bindings.bindKey(AppAction::Pause, AppKey::M, true);
        bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
        bindings.bindKey(AppAction::Cancel, AppKey::Escape, true);
        bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
        driver.controller().shell().controls().bindings().setAll(bindings.all());
        driver.syncSettingsFromShell();

        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.openSettings());

        const auto cleanKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(!cleanKb.pauseAndCancelShareBinding);
        CHECK(cleanKb.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
        CHECK(cleanKb.pauseSettingsFooterText.find("[M] Pause (Suppressed)") != std::string::npos);
        CHECK(cleanKb.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

        driver.settingsModel().setVerticalFovDegrees(78.0f);
        const auto dirtyPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(dirtyPad.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
        CHECK(dirtyPad.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
        CHECK(dirtyPad.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
        CHECK(dirtyPad.pauseSettingsFooterText.find("display.cl_fov:") != std::string::npos);
        CHECK(formatPauseSettingsFooter(dirtyPad, " / ").find(" / [Start] Pause (Suppressed) / Apply / Revert") != std::string::npos);

        // Clean teardown from PauseMenu with distinct bindings and dirty overlay.
        CHECK(driver.resetToMainMenu());
        CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(!driver.shouldSuppressPauseToggle());
    }
}

void testHostPauseSettingsOverlayAndRestartDirty() {
    using namespace pp::app;

    auto makeContract = []() {
        ContractCatalogEntry c{};
        c.selection.contractId = "host_overlay_restart";
        c.selection.title = "Host Overlay Restart";
        c.selection.zoneFile = "cretaceous13.zon";
        return c;
    };

    // 1. AppShellWin32Host::formatOverlaySummary wires pauseSettingsFooterText
    //    for clean and dirty pause settings overlays without duplicate prompt/diff text.
    {
        AppShellWin32Host host;
        host.driver().controller().setCatalog({makeContract()});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();

        // PauseMenu with settings closed uses standard PauseMenu overlay summary.
        const std::string closedOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
        CHECK(closedOverlay.find("PauseMenu | Host Overlay Restart") == 0);
        CHECK(closedOverlay.find("Apply / Revert") == std::string::npos);

        // Open settings (clean, shared Escape/East bindings).
        CHECK(host.driver().openSettings());
        const std::string cleanKbOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
        CHECK(cleanKbOverlay == "PauseMenu | Host Overlay Restart | [Esc] Close");
        const std::string cleanPadOverlay = host.formatOverlaySummary(PromptDeviceFamily::Gamepad);
        CHECK(cleanPadOverlay == "PauseMenu | Host Overlay Restart | [B] Close");

        // Dirty settings include Apply / Revert + compact diff once (no "pending:" duplicate).
        host.driver().settingsModel().setVerticalFovDegrees(84.0f);
        const std::string dirtyOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
        CHECK(dirtyOverlay.find("PauseMenu | Host Overlay Restart | [Esc] Close") == 0);
        CHECK(dirtyOverlay.find("Apply / Revert") != std::string::npos);
        CHECK(dirtyOverlay.find("display.cl_fov:") != std::string::npos);
        CHECK(dirtyOverlay.find("pending:") == std::string::npos);
        const std::size_t firstEsc = dirtyOverlay.find("[Esc] Close");
        CHECK(firstEsc != std::string::npos);
        CHECK(dirtyOverlay.find("[Esc] Close", firstEsc + 1) == std::string::npos);

        // Distinct Pause/Cancel bindings include [M] Pause (Suppressed) in host overlay summary.
        ActionBindingTable bindings = host.driver().controller().shell().controls().bindings();
        bindings.bindKey(AppAction::Pause, AppKey::M, true);
        bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
        bindings.bindKey(AppAction::Cancel, AppKey::Escape, true);
        bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
        host.driver().controller().shell().controls().bindings().setAll(bindings.all());
        host.driver().syncSettingsFromShell();
        host.driver().settingsModel().setVerticalFovDegrees(79.0f);
        const std::string distinctOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
        CHECK(distinctOverlay.find("[Esc] Close") != std::string::npos);
        CHECK(distinctOverlay.find("[M] Pause (Suppressed)") != std::string::npos);
        CHECK(distinctOverlay.find("Apply / Revert") != std::string::npos);
        CHECK(distinctOverlay.find("display.cl_fov:") != std::string::npos);
    }

    // 2. ShellSessionDriver::restartHunt() while settings overlay is open and dirty on PauseMenu.
    {
        ShellSessionDriver driver;
        driver.controller().setCatalog({makeContract()});
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();

        CHECK(driver.openSettings());
        const float origFov = driver.controller().shell().display().verticalFovDegrees;
        driver.settingsModel().setVerticalFovDegrees(90.0f);
        CHECK(driver.controller().isSettingsOpen());
        CHECK(driver.settingsModel().isDirty());
        CHECK(driver.shouldSuppressPauseToggle());
        CHECK(!buildShellHudViewState(driver).pauseSettingsFooterText.empty());

        CHECK(driver.restartHunt());
        CHECK(driver.controller().shell().router().state() == AppState::Loading);
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(!driver.shouldSuppressPauseToggle());
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, origFov));
        const auto afterRestartHud = buildShellHudViewState(driver);
        CHECK(afterRestartHud.pauseSettingsFooterText.empty());
        CHECK(!afterRestartHud.settingsOpen);
        CHECK(!afterRestartHud.settingsDirty);
        CHECK(!afterRestartHud.pauseToggleSuppressed);
    }

    // 3. formatDisplaySummaryLine() shared across PauseSnapshot and ShellHostStartupResult.
    {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.width = 1920;
        disp.height = 1080;
        disp.refreshHz = 144;
        disp.mode = DisplayMode::BorderlessFullscreen;
        disp.vsync = false;
        disp.verticalFovDegrees = 72.5f;
        shell.setDisplay(disp);

        const std::string line = formatDisplaySummaryLine(disp);
        CHECK(line == "res=1920x1080@144Hz mode=BorderlessFullscreen vsync=off fov=72.5");

        const PauseSnapshot snap = buildPauseSnapshot(shell, 12.0);
        CHECK(formatPauseSnapshotText(snap).find("Display: " + line) != std::string::npos);

        ShellHostStartupResult startRes{};
        startRes.effectivePresetName = "high_refresh_competitive";
        startRes.effectiveFpsCap = 240;
        startRes.loadedSettings = true;
        startRes.loadedCatalog = false;
        const std::string startupLine = formatShellStartupSummary(startRes, disp);
        CHECK(startupLine.find(line) != std::string::npos);
        CHECK(startupLine.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(startupLine.find("fpsCap=240 settings=loaded catalog=none") != std::string::npos);
    }
}

void testPauseSettingsApplyRevertAndDisplayBoundaries() {
    using namespace pp::app;

    auto makeContract = []() {
        ContractCatalogEntry c{};
        c.selection.contractId = "pause_apply_revert";
        c.selection.title = "Pause Apply Revert";
        c.selection.zoneFile = "cretaceous13.zon";
        return c;
    };

    // 1. formatShellHudStatusLine() shares exact formatDisplaySummaryLine() segment.
    {
        ShellSessionDriver driver;
        DisplayConfig disp = driver.controller().shell().display();
        disp.width = 2560;
        disp.height = 1440;
        disp.refreshHz = 240;
        disp.mode = DisplayMode::Windowed;
        disp.vsync = false;
        disp.verticalFovDegrees = 82.0f;
        driver.controller().shell().setDisplay(disp);
        const auto view = buildShellHudViewState(driver);
        const std::string status = formatShellHudStatusLine(view);
        const std::string expectedDisp = formatDisplaySummaryLine(disp);
        CHECK(expectedDisp == "res=2560x1440@240Hz mode=Windowed vsync=off fov=82.0");
        CHECK(status.find(expectedDisp) != std::string::npos);
    }

    // 2. ShellSessionDriver::openSettings() / applySettings() / revertSettings() on PauseMenu
    //    with distinct Pause/Cancel bindings update pauseSettingsFooterText and host overlay live,
    //    and clear cleanly on Pause -> LiveHunt resume.
    {
        AppShellWin32Host host;
        auto& driver = host.driver();
        driver.controller().setCatalog({makeContract()});
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());

        // Configure distinct Pause (M / Start) and Cancel (Escape / East) bindings.
        ActionBindingTable bindings = driver.controller().shell().controls().bindings();
        bindings.bindKey(AppAction::Pause, AppKey::M, true);
        bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
        bindings.bindKey(AppAction::Cancel, AppKey::Escape, true);
        bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
        driver.controller().shell().controls().bindings().setAll(bindings.all());
        driver.syncSettingsFromShell();

        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();

        CHECK(driver.openSettings());
        CHECK(driver.shouldSuppressPauseToggle());
        CHECK(!driver.pauseAndCancelShareBinding());
        const auto openCleanHud = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(openCleanHud.pauseSettingsFooterText == "[Esc] Close  |  [M] Pause (Suppressed)");
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse) ==
              "PauseMenu | Pause Apply Revert | [Esc] Close  |  [M] Pause (Suppressed)");

        // Dirty -> Apply updates footer and host overlay back to clean.
        driver.settingsModel().setVerticalFovDegrees(78.0f);
        const auto dirtyHud = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(dirtyHud.settingsDirty);
        CHECK(dirtyHud.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
        CHECK(dirtyHud.pauseSettingsFooterText.find("display.cl_fov:") != std::string::npos);
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse).find("Apply / Revert") !=
              std::string::npos);

        CHECK(driver.applySettings());
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 78.0f));
        const auto afterApplyHud = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(!afterApplyHud.settingsDirty);
        CHECK(afterApplyHud.pauseSettingsFooterText == "[Esc] Close  |  [M] Pause (Suppressed)");
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse) ==
              "PauseMenu | Pause Apply Revert | [Esc] Close  |  [M] Pause (Suppressed)");

        // Dirty -> Revert restores applied value and clears dirty footer segment.
        driver.settingsModel().setVerticalFovDegrees(92.0f);
        CHECK(driver.settingsModel().isDirty());
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse).find("display.cl_fov:") !=
              std::string::npos);
        driver.revertSettings();
        CHECK(!driver.settingsModel().isDirty());
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 78.0f));
        CHECK(buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse).pauseSettingsFooterText ==
              "[Esc] Close  |  [M] Pause (Suppressed)");

        // Close settings and resume LiveHunt -> footer and suppression clear completely.
        driver.controller().closeSettings();
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.shouldSuppressPauseToggle());
        CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
        const auto liveHud = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(liveHud.pauseSettingsFooterText.empty());
        CHECK(!liveHud.settingsOpen);
        CHECK(!liveHud.settingsDirty);
        CHECK(!liveHud.pauseToggleSuppressed);
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse).find("Apply / Revert") ==
              std::string::npos);
        CHECK(host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse).find("Suppressed") ==
              std::string::npos);
    }

    // 3. Multi-monitor borderless/windowed & high-refresh mode matching boundary assertions.
    {
        // Secondary monitor to the left of primary (negative X origin).
        const RectPx leftBounds{-1920, 0, 0, 1080};
        const RectPx leftWork{-1920, 40, 0, 1080};

        DisplayConfig borderless{};
        borderless.mode = DisplayMode::BorderlessFullscreen;
        borderless.width = 1280;
        borderless.height = 720;
        const RectPx bLeft = computeWindowRect(borderless, leftWork, leftBounds);
        CHECK(bLeft.left == -1920 && bLeft.top == 0 && bLeft.width() == 1920 && bLeft.height() == 1080);

        DisplayConfig windowed{};
        windowed.mode = DisplayMode::Windowed;
        windowed.width = 1280;
        windowed.height = 720;
        const RectPx wLeft = computeWindowRect(windowed, leftWork, leftBounds);
        CHECK(wLeft.left == -1600 && wLeft.top == 200 && wLeft.width() == 1280 && wLeft.height() == 720);

        // Invalid monitorBounds falls back to valid workArea, then sanitized config size.
        const RectPx emptyRect{0, 0, 0, 0};
        const RectPx fallbackWork = computeWindowRect(borderless, leftWork, emptyRect);
        CHECK(fallbackWork.left == -1920 && fallbackWork.top == 40 &&
              fallbackWork.width() == 1920 && fallbackWork.height() == 1040);
        const RectPx fallbackSize = computeWindowRect(borderless, emptyRect, emptyRect);
        CHECK(fallbackSize.left == 0 && fallbackSize.top == 0 &&
              fallbackSize.width() == 1280 && fallbackSize.height() == 720);

        // Exact resolution at 60 Hz strictly beats 8px-off resolution at 144 Hz.
        DisplayModeDesc best{};
        const std::vector<DisplayModeDesc> resVsRefresh{
            {1920, 1072, 144, 32},
            {1920, 1080, 60, 32},
        };
        CHECK(chooseClosestDisplayMode(resVsRefresh, 1920, 1080, 144, best));
        CHECK(best.width == 1920 && best.height == 1080 && best.refreshHz == 60);

        // Equidistant refresh rate tie prefers the higher refresh rate.
        const std::vector<DisplayModeDesc> refreshTie{
            {1920, 1080, 60, 32},
            {1920, 1080, 144, 32},
        };
        CHECK(chooseClosestDisplayMode(refreshTie, 1920, 1080, 102, best));
        CHECK(best.refreshHz == 144);

        // Same resolution and refresh rate prefers higher bitsPerPixel.
        const std::vector<DisplayModeDesc> bppTie{
            {1920, 1080, 144, 16},
            {1920, 1080, 144, 32},
        };
        CHECK(chooseClosestDisplayMode(bppTie, 1920, 1080, 144, best));
        CHECK(best.bitsPerPixel == 32);

        // Sub-16bpp modes are rejected consistently with dedupeDisplayModes().
        const std::vector<DisplayModeDesc> lowBppOnly{
            {1920, 1080, 144, 8},
        };
        CHECK(!chooseClosestDisplayMode(lowBppOnly, 1920, 1080, 144, best));
    }
}

void testHostDisplaySummaryPauseCancelAndDisplayCaps() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // 1. Canonical formatDisplaySummaryLine() appears in both frame diagnostics and shutdown summary.
    {
        AppShellWin32Host host;
        DisplayConfig cfg = host.driver().controller().shell().display();
        cfg.width = 2560;
        cfg.height = 1440;
        cfg.refreshHz = 240;
        cfg.mode = DisplayMode::BorderlessFullscreen;
        cfg.vsync = false;
        cfg.verticalFovDegrees = 80.0f;
        host.driver().controller().shell().setDisplay(cfg);
        host.driver().syncSettingsFromShell();
        host.frameLimiter().configureFromDisplay(cfg, 0);

        const std::string expectedDisp = formatDisplaySummaryLine(cfg);
        const auto rep = host.stepFrame(1.0 / 240.0, 0.002, noopStep);
        const std::string diag = host.formatFrameDiagnostics(rep);
        CHECK(diag.find(expectedDisp) != std::string::npos);

        // Resizing via WM_SIZE updates the canonical display segment live.
        const std::intptr_t lParamSize = (static_cast<std::intptr_t>(1080) << 16) | 1920;
        host.dispatchWindowMessage(win32_window_msg::kSize, 0, lParamSize);
        const auto rep2 = host.stepFrame(1.0 / 240.0, 0.002, noopStep);
        const std::string expectedResized =
            formatDisplaySummaryLine(host.driver().controller().shell().display());
        CHECK(expectedResized.find("res=1920x1080@240Hz") != std::string::npos);
        CHECK(host.formatFrameDiagnostics(rep2).find(expectedResized) != std::string::npos);

        host.shutdown(false);
        CHECK(host.lastShutdownSummary().find(expectedResized) != std::string::npos);
    }

    // 2. ShellSessionDriver Pause vs Cancel on PauseMenu with open dirty settings:
    //    distinct bindings vs shared binding.
    {
        // 2a. Distinct bindings: Pause=M/Start, Cancel=Escape/East.
        ShellSessionDriver driver;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "pc_distinct";
        entry.selection.zoneFile = "ZoneA.zon";
        driver.controller().setCatalog({entry});
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.controller().activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());

        ActionBindingTable bindings = driver.controller().shell().controls().bindings();
        bindings.bindKey(AppAction::Pause, AppKey::M, false);
        bindings.bindKey(AppAction::Pause, AppKey::None, true);
        bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
        bindings.bindKey(AppAction::Cancel, AppKey::Escape, false);
        bindings.bindKey(AppAction::Cancel, AppKey::None, true);
        bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
        driver.controller().shell().controls().bindings().setAll(bindings.all());
        driver.syncSettingsFromShell();

        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.openSettings());
        driver.settingsModel().setVerticalFovDegrees(85.0f);
        CHECK(driver.settingsModel().isDirty());
        CHECK(driver.shouldSuppressPauseToggle());
        CHECK(!driver.pauseAndCancelShareBinding());

        // Pressing distinct Pause (M) suppresses unpause AND does NOT cancel settings overlay.
        RawFrameInput pauseOnly{};
        pauseOnly.setKey(AppKey::M, true);
        const auto pauseSuppressedRep = driver.advanceFrame(1.0 / 60.0, pauseOnly, noopStep);
        CHECK(pauseSuppressedRep.controller.pauseToggleSuppressed);
        CHECK(!pauseSuppressedRep.controller.cancelled);
        CHECK(pauseSuppressedRep.controller.settingsOpen);
        CHECK(pauseSuppressedRep.settingsDirty);
        CHECK(pauseSuppressedRep.controller.stateAfter == AppState::PauseMenu);
        driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);

        // Pressing distinct Cancel (Escape) closes settings overlay and reverts dirty edits.
        RawFrameInput cancelOnly{};
        cancelOnly.setKey(AppKey::Escape, true);
        const auto cancelRep = driver.advanceFrame(1.0 / 60.0, cancelOnly, noopStep);
        CHECK(cancelRep.controller.pauseToggleSuppressed);
        CHECK(cancelRep.controller.cancelled);
        CHECK(!cancelRep.controller.settingsOpen);
        CHECK(!cancelRep.settingsDirty);
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 60.0f));
        CHECK(cancelRep.controller.stateAfter == AppState::PauseMenu);
        driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);

        // Now Pause (M) unpauses cleanly to LiveHunt.
        const auto resumeRep = driver.advanceFrame(1.0 / 60.0, pauseOnly, noopStep);
        CHECK(!resumeRep.controller.pauseToggleSuppressed);
        CHECK(resumeRep.controller.stateAfter == AppState::LiveHunt);
    }
    {
        // 2b. Shared binding: Pause and Cancel both bound to Escape.
        ShellSessionDriver driver;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "pc_shared";
        entry.selection.zoneFile = "ZoneA.zon";
        driver.controller().setCatalog({entry});
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.controller().activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());

        auto all = driver.controller().shell().controls().bindings().all();
        auto& pauseBind = all[static_cast<std::size_t>(AppAction::Pause)];
        auto& cancelBind = all[static_cast<std::size_t>(AppAction::Cancel)];
        pauseBind.primaryKey = AppKey::Escape;
        pauseBind.secondaryKey = AppKey::None;
        cancelBind.primaryKey = AppKey::Escape;
        cancelBind.secondaryKey = AppKey::None;
        driver.controller().shell().controls().bindings().setAll(all);
        driver.syncSettingsFromShell();

        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.openSettings());
        driver.settingsModel().setVerticalFovDegrees(88.0f);
        CHECK(driver.settingsModel().isDirty());
        CHECK(driver.shouldSuppressPauseToggle());
        CHECK(driver.pauseAndCancelShareBinding());

        // First Escape closes settings & reverts dirty edits without leaving PauseMenu.
        RawFrameInput esc{};
        esc.setKey(AppKey::Escape, true);
        const auto closeRep = driver.advanceFrame(1.0 / 60.0, esc, noopStep);
        CHECK(closeRep.controller.pauseToggleSuppressed);
        CHECK(closeRep.controller.cancelled);
        CHECK(!closeRep.controller.settingsOpen);
        CHECK(!closeRep.settingsDirty);
        CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 60.0f));
        CHECK(closeRep.controller.stateAfter == AppState::PauseMenu);
        driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);

        // Second Escape (after release) unpauses cleanly to LiveHunt.
        const auto resumeRep = driver.advanceFrame(1.0 / 60.0, esc, noopStep);
        CHECK(!resumeRep.controller.pauseToggleSuppressed);
        CHECK(resumeRep.controller.stateAfter == AppState::LiveHunt);
    }

    // 3. High-refresh (240/360/500 Hz) and ultrawide aspectOverride sanitization & INI parsing.
    {
        AppSettings s{};
        const std::string ini360 =
            "[display]\n"
            "width=3440\n"
            "height=1440\n"
            "refreshHz=360\n"
            "vsync=false\n"
            "aspectOverride=2.388889\n";
        const auto r360 = parseAppSettings(ini360, s);
        CHECK(r360.ok && r360.appliedKeys == 5 && r360.malformedLines == 0);
        CHECK(s.display.refreshHz == 360);
        CHECK(s.display.isHighRefresh());
        CHECK(approxEq(s.display.aspectRatio(), 2.388889f, 1e-4));
        CHECK(s.display.horizontalFovDegrees() > 95.0f);

        FrameLimiter lim;
        lim.configureFromDisplay(s.display, 0);
        CHECK(lim.isActive());
        CHECK(lim.config().targetFps == 360);
        CHECK(approxEq(lim.targetFrameSeconds(), 1.0 / 360.0, 1e-6));

        // Super-ultrawide 32:9 passes cleanly.
        const std::string ini32x9 =
            "[display]\n"
            "refreshHz=999\n"
            "aspectOverride=3.555556\n";
        CHECK(parseAppSettings(ini32x9, s).ok);
        CHECK(s.display.refreshHz == 500);
        CHECK(approxEq(s.display.aspectOverride, 3.555556f, 1e-4));

        // Extreme refresh/aspect values clamp safely without NaN/Inf propagation.
        DisplayConfig lowExtreme{};
        lowExtreme.refreshHz = 10;
        lowExtreme.aspectOverride = 0.01f;
        const auto cleanLow = sanitizeDisplayConfig(lowExtreme);
        CHECK(cleanLow.refreshHz == 24);
        CHECK(approxEq(cleanLow.aspectOverride, 0.5f, 1e-5));

        DisplayConfig highExtreme{};
        highExtreme.aspectOverride = 99.0f;
        const auto cleanHigh = sanitizeDisplayConfig(highExtreme);
        CHECK(approxEq(cleanHigh.aspectOverride, 6.0f, 1e-5));

        DisplayConfig badAspect{};
        badAspect.aspectOverride = -2.0f;
        CHECK(approxEq(sanitizeDisplayConfig(badAspect).aspectOverride, 0.0f, 1e-6));
        badAspect.aspectOverride = std::numeric_limits<float>::quiet_NaN();
        CHECK(approxEq(sanitizeDisplayConfig(badAspect).aspectOverride, 0.0f, 1e-6));
        badAspect.aspectOverride = std::numeric_limits<float>::infinity();
        CHECK(approxEq(sanitizeDisplayConfig(badAspect).aspectOverride, 0.0f, 1e-6));
    }
}

void testResizeTransitionsCliOverridesAndBridgeEdgeConsumption() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // 1. WM_SIZE / WM_DISPLAYCHANGE transition reporting (old->new dimensions).
    {
        AppShellWin32Host host;
        DisplayConfig cfg = host.driver().controller().shell().display();
        cfg.width = 1280;
        cfg.height = 720;
        cfg.refreshHz = 144;
        host.driver().controller().shell().setDisplay(cfg);
        host.driver().syncSettingsFromShell();
        host.frameLimiter().configureFromDisplay(cfg, 0);

        // Two WM_SIZE messages in one frame batch: prev stays 1280x720, new becomes 2560x1440.
        const std::intptr_t midSize = (static_cast<std::intptr_t>(1080) << 16) | 1920;
        const std::intptr_t finalSize = (static_cast<std::intptr_t>(1440) << 16) | 2560;
        host.dispatchWindowMessage(win32_window_msg::kSize, 0, midSize);
        host.dispatchWindowMessage(win32_window_msg::kSize, 0, finalSize);
        host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, finalSize);

        const auto rep = host.stepFrame(1.0 / 144.0, 0.003, noopStep);
        CHECK(rep.displayResized);
        CHECK(rep.prevClientWidth == 1280 && rep.prevClientHeight == 720);
        CHECK(rep.clientWidth == 2560 && rep.clientHeight == 1440);
        CHECK(rep.displayChanged);
        CHECK(rep.displayChangeWidth == 2560 && rep.displayChangeHeight == 1440);

        const std::string line = formatWin32HostFrameReport(rep);
        CHECK(line.find("resized=2560x1440(from 1280x720)") != std::string::npos);
        CHECK(line.find("displayChanged=1(2560x1440)") != std::string::npos);

        const std::string diag = host.formatFrameDiagnostics(rep);
        CHECK(diag.find("resized=2560x1440(from 1280x720)") != std::string::npos);
        CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);

        // Next frame clears transition flags and dimensions.
        const auto next = host.stepFrame(1.0 / 144.0, 0.003, noopStep);
        CHECK(!next.displayResized);
        CHECK(!next.displayChanged);
        CHECK(next.prevClientWidth == 0 && next.prevClientHeight == 0);
        CHECK(next.displayChangeWidth == 0 && next.displayChangeHeight == 0);
    }

    // 2. ShellHostSession CLI overrides (--refresh/--mode/--vsync) + --settings INI persistence
    //    for high-refresh (240/360 Hz) and ultrawide (3440x1440) configs.
    {
        namespace fs = std::filesystem;
        const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_cli_persist_test.ini";
        std::error_code ec;
        fs::remove(iniPath, ec);

        // Seed an ultrawide 240Hz windowed INI file.
        AppSettings seed{};
        seed.display.width = 3440;
        seed.display.height = 1440;
        seed.display.refreshHz = 240;
        seed.display.mode = DisplayMode::Windowed;
        seed.display.vsync = true;
        seed.display.aspectOverride = 2.388889f;
        CHECK(saveAppSettingsFile(iniPath.string(), seed));

        // Override refresh->360, mode->borderless, vsync->off via CLI and persist on shutdown.
        const std::string iniStr = iniPath.string();
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--refresh", "360",
            "--mode", "borderless",
            "--no-vsync"
        };
        ShellHostSession session{};
        const auto startup = initializeShellHost(session, 8, argv);
        CHECK(startup.ok && !startup.exitEarly && startup.loadedSettings);
        CHECK(session.controller.shell().display().width == 3440);
        CHECK(session.controller.shell().display().height == 1440);
        CHECK(session.controller.shell().display().refreshHz == 360);
        CHECK(session.controller.shell().display().mode == DisplayMode::BorderlessFullscreen);
        CHECK(!session.controller.shell().display().vsync);
        CHECK(approxEq(session.controller.shell().display().aspectOverride, 2.388889f, 1e-4));
        CHECK(session.frameLimiter.isActive());
        CHECK(session.frameLimiter.config().targetFps == 360);
        CHECK(shutdownShellHost(session, true));

        // Reload and verify persisted high-refresh ultrawide values.
        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(iniPath.string(), reloaded).ok);
        CHECK(reloaded.display.width == 3440);
        CHECK(reloaded.display.height == 1440);
        CHECK(reloaded.display.refreshHz == 360);
        CHECK(reloaded.display.mode == DisplayMode::BorderlessFullscreen);
        CHECK(!reloaded.display.vsync);
        CHECK(approxEq(reloaded.display.aspectOverride, 2.388889f, 1e-4));

        fs::remove(iniPath, ec);
    }

    // 3. field_session_bridge edge-delta & released-input invariants.
    {
        FrameInputSnapshot releasedSnap{};
        releasedSnap.released = true;
        releasedSnap.primaryFire = true;
        releasedSnap.secondaryAim = true;
        releasedSnap.reloadPressed = true;
        const pp::FieldWeaponInput weaponOut = toFieldWeaponInput(releasedSnap, true, 1.0f);
        CHECK(!weaponOut.fireHeld);
        CHECK(!weaponOut.aimHeld);
        CHECK(!weaponOut.reloadHeld);

        // Multi-step frame applies look & zoomDelta only ONCE (matches 144/240 Hz step determinism).
        auto flatGround = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample g{};
            g.valid = true;
            g.groundY = 0.0f;
            g.hasNormal = true;
            g.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return g;
        };

        auto makeSession = [](const char* id) {
            pp::FieldSessionConfig sCfg{};
            sCfg.mission.missionId = id;
            pp::FieldObjectiveSpec obj{};
            obj.id = "obj_1";
            obj.targetCount = 1u;
            obj.reward = 100;
            sCfg.mission.objectives.push_back(obj);
            return pp::FieldSession(sCfg);
        };

        auto runMultiStep = [&](bool singleBigFrame) {
            AppShell shell;
            CHECK(shell.router().selectContract(ContractSelection{"bridge_audit", "Bridge Audit", "flat.z"}) == TransitionResult::Ok);
            CHECK(shell.router().startLoad() == TransitionResult::Ok);
            CHECK(shell.router().completeLoad() == TransitionResult::Ok);

            pp::GroundWalkState walk{};
            pp::FieldSession session = makeSession("bridge_audit");
            CHECK(session.isValid());

            RawFrameInput lookIn{};
            lookIn.mouseDeltaX = 10.0f;
            lookIn.mouseDeltaY = -4.0f;

            if (singleBigFrame) {
                const auto res = advanceAppShellWithFieldSession(
                    shell, walk, session, 3.0 / 60.0, lookIn, flatGround,
                    pp::GroundWalkConfig{}, false, false, 1.0f);
                CHECK(res.frame.stepsExecuted == 3);
            } else {
                const auto r1 = advanceAppShellWithFieldSession(
                    shell, walk, session, 1.0 / 60.0, lookIn, flatGround,
                    pp::GroundWalkConfig{}, false, false, 1.0f);
                CHECK(r1.frame.stepsExecuted == 1);
                const auto r2 = advanceAppShellWithFieldSession(
                    shell, walk, session, 1.0 / 60.0, RawFrameInput{}, flatGround,
                    pp::GroundWalkConfig{}, false, false, 0.0f);
                CHECK(r2.frame.stepsExecuted == 1);
                const auto r3 = advanceAppShellWithFieldSession(
                    shell, walk, session, 1.0 / 60.0, RawFrameInput{}, flatGround,
                    pp::GroundWalkConfig{}, false, false, 0.0f);
                CHECK(r3.frame.stepsExecuted == 1);
            }
            return std::pair<float, float>{walk.yaw, session.weaponState().effectiveZoom};
        };

        const auto big = runMultiStep(true);
        const auto split = runMultiStep(false);
        CHECK(approxEq(big.first, split.first, 1e-4));
        CHECK(approxEq(big.second, split.second, 1e-4));

        // Focus loss during LiveHunt drops movement/look/fire/reload and skips sim steps.
        AppShell shell;
        CHECK(shell.router().selectContract(ContractSelection{"bridge_focus", "Bridge Focus", "flat.z"}) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        pp::GroundWalkState walk{};
        pp::FieldSession session = makeSession("bridge_focus");
        CHECK(session.isValid());

        RawFrameInput unfocused{};
        unfocused.focused = false;
        unfocused.mouseDeltaX = 50.0f;
        unfocused.setKey(AppKey::W, true);
        unfocused.setKey(AppKey::R, true);
        unfocused.setMouse(AppMouseBtn::Left, true);
        const auto lost = advanceAppShellWithFieldSession(
            shell, walk, session, 1.0 / 60.0, unfocused, flatGround,
            pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(lost.frame.inputReleased);
        CHECK(!lost.walkedThisFrame);
        CHECK(!lost.steppedSessionThisFrame);
        CHECK(approxEq(walk.yaw, 0.0f, 1e-6));
        CHECK(approxEq(walk.x, 0.0f, 1e-6));
        CHECK(approxEq(walk.z, 0.0f, 1e-6));
    }
}

void testZoneWalkZoomEdgeCliPresetsAndUltrawideDisplay() {
    using namespace pp::app;

    // 1. advanceAppShellWithZoneWalkSession single-consumption zoomDelta/look at 144/240 Hz
    //    and focus-loss dropping in LiveHunt.
    {
        auto makeZoneWalk = []() {
            std::vector<char> bytes;
            auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
            auto pushU16 = [&](std::uint16_t v) {
                pushU8(static_cast<std::uint8_t>(v & 0xFFu));
                pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
            };
            auto pushU32 = [&](std::uint32_t v) {
                pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
                pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
            };
            auto pushF32 = [&](float v) {
                std::uint32_t bits = 0u;
                std::memcpy(&bits, &v, sizeof(bits));
                pushU32(bits);
            };
            auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
            auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

            pushRaw("SMAP", 4u);
            pushU16(0x0202u);
            pushU32(1u); pushU32(1u);
            pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
            pushZeros(14u); pushU32(0u);
            const char psName[] = "PlayerStart";
            pushU16(5u); pushU32(66u); pushU32(1u);
            pushU16(11u); pushRaw(psName, 11u);
            pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
            pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
            pushZeros(29u);
            pushU16(7u); pushU32(4u); pushU32(0u);
            pushU16(10u); pushU32(4u); pushU32(0u);
            pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
            pushU16(13u); pushU32(4u); pushU32(0u);
            pushU16(15u); pushU32(4u); pushU16(0u);
            pushU16(16u); pushU32(4u); pushU32(0u);
            pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
            pushU16(20u); pushU32(1u); pushU8(0u);
            pushU16(21u); pushU32(1u); pushU8(0u);
            pushU16(22u); pushU32(0u); pushU32(0u);
            pushU16(23u); pushU32(4u); pushU32(0u);
            pushU8(2u);

            pp::Reader reader(bytes);
            pp::ZoneMap map(reader);
            map.vertices = {
                {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
                {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
                {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
                {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
            };
            pp::ZoneMap::Triangle t0{};
            t0.code = 0x07u;
            t0.vertices = {0u, 2u, 1u};
            pp::ZoneMap::Triangle t1{};
            t1.code = 0x07u;
            t1.vertices = {0u, 3u, 2u};
            map.triangles = {t0, t1};

            pp::ZoneWalkSamplerOptions sOpts{};
            sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
            pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
            pp::ZonePlayerStartInfo start{};
            start.found = true;
            start.x = 50.0f;
            start.z = 50.0f;
            start.yawRadians = 0.0f;
            pp::ZoneWalkOptions wOpts{};
            wOpts.sampler = sOpts;
            wOpts.syncBoundsFromSampler = false;
            return pp::ZoneWalkSession(std::move(sampler), start, wOpts);
        };

        auto makeSession = [](const char* id) {
            pp::FieldSessionConfig sCfg{};
            sCfg.mission.missionId = id;
            pp::FieldObjectiveSpec obj{};
            obj.id = "obj_1";
            obj.targetCount = 1u;
            obj.reward = 100;
            sCfg.mission.objectives.push_back(obj);
            return pp::FieldSession(sCfg);
        };

        auto runAtHz = [&](int refreshHz, bool singleBigFrame) {
            AppShell shell;
            DisplayConfig disp = shell.display();
            disp.refreshHz = refreshHz;
            shell.setDisplay(disp);
            CHECK(shell.router().selectContract(ContractSelection{"zw_edge", "ZW Edge", "flat.z"}) == TransitionResult::Ok);
            CHECK(shell.router().startLoad() == TransitionResult::Ok);
            CHECK(shell.router().completeLoad() == TransitionResult::Ok);

            pp::ZoneWalkSession zw = makeZoneWalk();
            pp::FieldSession session = makeSession("zw_edge");
            CHECK(session.isValid());

            RawFrameInput lookIn{};
            lookIn.mouseDeltaX = 12.0f;
            lookIn.mouseDeltaY = -5.0f;

            if (singleBigFrame) {
                const auto res = advanceAppShellWithZoneWalkSession(
                    shell, zw, session, 3.0 / 60.0, lookIn, false, false, 1.0f);
                CHECK(res.frame.stepsExecuted == 3);
            } else {
                const auto r1 = advanceAppShellWithZoneWalkSession(
                    shell, zw, session, 1.0 / 60.0, lookIn, false, false, 1.0f);
                CHECK(r1.frame.stepsExecuted == 1);
                const auto r2 = advanceAppShellWithZoneWalkSession(
                    shell, zw, session, 1.0 / 60.0, RawFrameInput{}, false, false, 0.0f);
                CHECK(r2.frame.stepsExecuted == 1);
                const auto r3 = advanceAppShellWithZoneWalkSession(
                    shell, zw, session, 1.0 / 60.0, RawFrameInput{}, false, false, 0.0f);
                CHECK(r3.frame.stepsExecuted == 1);
            }
            return std::pair<float, float>{zw.controller().state().yaw, session.weaponState().effectiveZoom};
        };

        for (int hz : {144, 240}) {
            const auto big = runAtHz(hz, true);
            const auto split = runAtHz(hz, false);
            CHECK(approxEq(big.first, split.first, 1e-4));
            CHECK(approxEq(big.second, split.second, 1e-4));
        }

        // Focus loss drops movement, look, fire, reload, and zoomDelta on ZoneWalkSession bridge.
        AppShell shell;
        CHECK(shell.router().selectContract(ContractSelection{"zw_focus", "ZW Focus", "flat.z"}) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        pp::ZoneWalkSession zw = makeZoneWalk();
        pp::FieldSession session = makeSession("zw_focus");
        const float startYaw = zw.controller().state().yaw;
        const float startZoom = session.weaponState().effectiveZoom;

        RawFrameInput unfocused{};
        unfocused.focused = false;
        unfocused.mouseDeltaX = 40.0f;
        unfocused.setKey(AppKey::W, true);
        unfocused.setKey(AppKey::R, true);
        unfocused.setMouse(AppMouseBtn::Left, true);
        const auto lost = advanceAppShellWithZoneWalkSession(
            shell, zw, session, 1.0 / 60.0, unfocused, false, false, 2.0f);
        CHECK(lost.frame.inputReleased);
        CHECK(!lost.walkedThisFrame);
        CHECK(!lost.steppedSessionThisFrame);
        CHECK(approxEq(zw.controller().state().yaw, startYaw, 1e-6));
        CHECK(approxEq(session.weaponState().effectiveZoom, startZoom, 1e-6));
    }

    // 2. ShellHostSession --preset + --settings + --mode fullscreen / --fps-cap precedence
    //    and invalid CLI flag error messages.
    {
        namespace fs = std::filesystem;
        const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_preset_cli_test.ini";
        std::error_code ec;
        fs::remove(iniPath, ec);

        // Seed INI with custom resolution and aspectOverride.
        AppSettings seed{};
        seed.display.width = 2560;
        seed.display.height = 1440;
        seed.display.refreshHz = 60;
        seed.display.mode = DisplayMode::Windowed;
        seed.display.vsync = true;
        seed.display.verticalFovDegrees = 60.0f;
        CHECK(saveAppSettingsFile(iniPath.string(), seed));

        const std::string iniStr = iniPath.string();
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--mode", "fullscreen",
            "--fps-cap", "180"
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 9, argv);
        CHECK(res.ok && !res.exitEarly && res.loadedSettings);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        // Resolution preserved from INI, vsync/autoReload/toggleCrouch from preset,
        // mode and fps-cap from explicit CLI flags.
        CHECK(host.controller.shell().display().width == 2560);
        CHECK(host.controller.shell().display().height == 1440);
        CHECK(host.controller.shell().display().mode == DisplayMode::ExclusiveFullscreen);
        CHECK(!host.controller.shell().display().vsync);
        CHECK(!host.controller.shell().controls().settings().autoReload);
        CHECK(!host.controller.shell().controls().settings().toggleCrouch);
        CHECK(res.effectiveFpsCap == 180);
        CHECK(host.frameLimiter.isActive());
        CHECK(host.frameLimiter.config().targetFps == 180);
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=180") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);

        // --contract without --sss fails with clear error.
        const char* noSssArgv[] = {"app_shell", "--contract", "m01"};
        ShellHostSession noSssHost{};
        const auto noSssRes = initializeShellHost(noSssHost, 3, noSssArgv);
        CHECK(!noSssRes.ok && noSssRes.exitEarly);
        CHECK(noSssRes.message.find("--contract") != std::string::npos);
        CHECK(noSssRes.message.find("--sss") != std::string::npos);

        // Invalid CLI flag error messages.
        struct BadCase { const char* flag; const char* val; const char* expect; };
        const BadCase badCases[] = {
            {"--width", "100", "--width"},
            {"--height", "100", "--height"},
            {"--refresh", "10", "--refresh"},
            {"--fps-cap", "-5", "--fps-cap"},
            {"--fov", "150", "--fov"},
            {"--mode", "invalid_mode", "--mode"},
            {"--preset", "invalid_preset", "--preset"},
        };
        for (const auto& bc : badCases) {
            const char* badArgv[] = {"app_shell", bc.flag, bc.val};
            const ShellCliArgs parsed = parseShellCliArgs(3, badArgv);
            CHECK(!parsed.ok);
            CHECK(parsed.error.find(bc.expect) != std::string::npos);
        }
        {
            const char* missingVal[] = {"app_shell", "--refresh"};
            const ShellCliArgs parsed = parseShellCliArgs(2, missingVal);
            CHECK(!parsed.ok);
            CHECK(parsed.error.find("Missing value") != std::string::npos);
        }
        {
            const char* unknown[] = {"app_shell", "--bogus-flag"};
            const ShellCliArgs parsed = parseShellCliArgs(2, unknown);
            CHECK(!parsed.ok);
            CHECK(parsed.error.find("Unknown argument") != std::string::npos);
        }

        fs::remove(iniPath, ec);
    }

    // 3. win32_display.hpp ultrawide (3440x1440, 5120x1440) & mixed-DPI multi-monitor audit.
    {
        // Windowed 1280x720 centered on 3440x1440 ultrawide monitor with 40px taskbar.
        DisplayConfig win1280{};
        win1280.mode = DisplayMode::Windowed;
        win1280.width = 1280;
        win1280.height = 720;
        const RectPx uwBounds{0, 0, 3440, 1440};
        const RectPx uwWork{0, 0, 3440, 1400};
        const RectPx uwRect = computeWindowRect(win1280, uwWork, uwBounds);
        CHECK(uwRect.left == 1080 && uwRect.top == 340);
        CHECK(uwRect.width() == 1280 && uwRect.height() == 720);

        // Oversized 5120x1440 Windowed clamped cleanly inside a left negative-origin 1920x1080 monitor.
        DisplayConfig uw5120{};
        uw5120.mode = DisplayMode::Windowed;
        uw5120.width = 5120;
        uw5120.height = 1440;
        const RectPx leftBounds{-1920, 0, 0, 1080};
        const RectPx leftWork{-1920, 0, 0, 1040};
        const RectPx clamped = computeWindowRect(uw5120, leftWork, leftBounds);
        CHECK(clamped.left == -1920 && clamped.top == 0);
        CHECK(clamped.right == 0 && clamped.bottom == 1040);

        // Borderless fullscreen on negative-origin super-ultrawide monitor fills full monitorBounds.
        DisplayConfig borderless = uw5120;
        borderless.mode = DisplayMode::BorderlessFullscreen;
        const RectPx negUwBounds{-5120, 0, 0, 1440};
        const RectPx negUwWork{-5120, 0, 0, 1400};
        const RectPx fullRect = computeWindowRect(borderless, negUwWork, negUwBounds);
        CHECK(fullRect.left == -5120 && fullRect.top == 0);
        CHECK(fullRect.right == 0 && fullRect.bottom == 1440);

        // Invalid monitorWorkArea falls back cleanly to valid monitorBounds (no leaked invalid origin).
        const RectPx invalidWork{900, 700, 100, 100};
        const RectPx fallbackToBounds = computeWindowRect(win1280, invalidWork, uwBounds);
        CHECK(fallbackToBounds.left == 1080 && fallbackToBounds.top == 360);
        CHECK(fallbackToBounds.width() == 1280 && fallbackToBounds.height() == 720);

        // Both rects invalid fall back cleanly to {0, 0, width, height}.
        const RectPx bothInvalid = computeWindowRect(win1280, invalidWork, RectPx{0, 0, 0, 0});
        CHECK(bothInvalid.left == 0 && bothInvalid.top == 0);
        CHECK(bothInvalid.right == 1280 && bothInvalid.bottom == 720);

        // chooseClosestDisplayMode prefers exact ultrawide resolution and highest matching Hz/bpp.
        const std::vector<DisplayModeDesc> modes = {
            {1920, 1080, 240, 32},
            {3440, 1440, 144, 32},
            {3440, 1440, 240, 32},
            {3440, 1440, 240, 8},
            {5120, 1440, 120, 32},
            {5120, 1440, 240, 32},
        };
        DisplayModeDesc best{};
        CHECK(chooseClosestDisplayMode(modes, 3440, 1440, 240, best));
        CHECK(best.width == 3440 && best.height == 1440 && best.refreshHz == 240 && best.bitsPerPixel == 32);
        CHECK(chooseClosestDisplayMode(modes, 5120, 1440, 165, best));
        CHECK(best.width == 5120 && best.height == 1440 && best.refreshHz == 120 && best.bitsPerPixel == 32);
    }
}

void testCliInlineHelpAndHighRefresh360Pacing() {
    using namespace pp::app;

    // 1. ShellHostSession --help and -h return ok=true, exitEarly=true, and full usage text.
    {
        const char* helpLong[] = {"my_prey_host", "--help"};
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 2, helpLong);
        CHECK(res.ok && res.exitEarly);
        CHECK(res.message.find("Usage: my_prey_host") != std::string::npos);
        CHECK(res.message.find("--fps-cap") != std::string::npos);
        CHECK(res.message.find("--preset") != std::string::npos);
        CHECK(res.message.find("--headless") != std::string::npos);

        const char* helpShort[] = {"app_shell", "-h"};
        ShellHostSession host2{};
        const auto res2 = initializeShellHost(host2, 2, helpShort);
        CHECK(res2.ok && res2.exitEarly);
        CHECK(res2.message.find("Usage: app_shell") != std::string::npos);
    }

    // 2. --flag=value inline syntax across display, preset, --fps-cap, --no-vsync, and --headless.
    {
        const char* argv[] = {
            "app_shell",
            "--width=3440",
            "--height=1440",
            "--refresh=240",
            "--mode=borderless_fullscreen",
            "--no-vsync",
            "--fps-cap=360",
            "--fov=88.5",
            "--preset=high_refresh_competitive",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 10, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(host.cli.headless);
        CHECK(host.controller.shell().display().width == 3440);
        CHECK(host.controller.shell().display().height == 1440);
        CHECK(host.controller.shell().display().refreshHz == 240);
        CHECK(host.controller.shell().display().mode == DisplayMode::BorderlessFullscreen);
        CHECK(!host.controller.shell().display().vsync);
        CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 88.5f, 1e-4));
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(res.effectiveFpsCap == 360);
        CHECK(host.frameLimiter.isActive());
        CHECK(host.frameLimiter.config().targetFps == 360);
        CHECK(res.startupSummary.find("res=3440x1440@240Hz") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=360") != std::string::npos);
    }

    // Inline --flag=value with --vsync keeps FrameLimiter inactive even if --fps-cap is supplied.
    {
        const char* argv[] = {
            "app_shell",
            "--preset=controller_couch",
            "--vsync",
            "--fps-cap=120",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 4, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(host.controller.shell().display().vsync);
        CHECK(res.effectiveFpsCap == 120);
        CHECK(!host.frameLimiter.isActive());
    }

    // 3. FrameLimiter precision and edge-case clamping across 60/120/144/240/360 Hz.
    {
        const int rates[] = {60, 120, 144, 240, 360};
        for (int hz : rates) {
            FrameLimiterConfig cfg{};
            cfg.targetFps = hz;
            cfg.vsyncEnabled = false;
            cfg.spinGuardSeconds = 0.0015;
            FrameLimiter limiter(cfg);
            CHECK(limiter.isActive());

            const double target = 1.0 / static_cast<double>(hz);
            CHECK(approxEq(limiter.targetFrameSeconds(), target, 1e-9));

            // Fast frame: remaining = sleep + spin.
            const auto ok = limiter.evaluate(target * 0.25);
            CHECK(ok.active && !ok.overBudget);
            CHECK(approxEq(ok.remainingSeconds, target * 0.75, 1e-9));
            CHECK(approxEq(ok.sleepSeconds + ok.spinSeconds, ok.remainingSeconds, 1e-9));

            // Exact budget boundary counts as overBudget with zero remaining/sleep/spin.
            const auto exact = limiter.evaluate(target);
            CHECK(exact.active && exact.overBudget);
            CHECK(exact.remainingSeconds == 0.0 && exact.sleepSeconds == 0.0 && exact.spinSeconds == 0.0);

            // Negative and NaN/Inf elapsed clamp safely to 0.0.
            const auto neg = limiter.evaluate(-0.01);
            CHECK(neg.elapsedSeconds == 0.0 && !neg.overBudget);
            CHECK(approxEq(neg.remainingSeconds, target, 1e-9));

            const auto nanDec = limiter.evaluate(std::numeric_limits<double>::quiet_NaN());
            CHECK(nanDec.elapsedSeconds == 0.0 && !nanDec.overBudget);

            const auto infDec = limiter.evaluate(std::numeric_limits<double>::infinity());
            CHECK(infDec.elapsedSeconds == 0.0 && !infDec.overBudget);
        }

        // spinGuardSeconds clamped to [0.0, 0.02] and targetFps clamped to [0, 1000].
        FrameLimiter clamped(FrameLimiterConfig{5000, false, 1.0});
        CHECK(clamped.config().targetFps == 1000);
        CHECK(approxEq(clamped.config().spinGuardSeconds, 0.02, 1e-9));
        clamped.setConfig(FrameLimiterConfig{-10, false, -0.5});
        CHECK(clamped.config().targetFps == 0);
        CHECK(clamped.config().spinGuardSeconds == 0.0);
        CHECK(!clamped.isActive());
    }

    // 4. AppShellWin32Host::stepFrame 360 Hz pacing + pause/focus-loss spike clamping.
    {
        AppShellWin32Host host;
        ContractCatalogEntry entry{};
        entry.selection.contractId = "hz360";
        entry.selection.zoneFile = "flat.z";
        host.driver().controller().setCatalog({entry});

        DisplayConfig disp = host.driver().controller().shell().display();
        disp.refreshHz = 360;
        disp.vsync = false;
        host.driver().controller().shell().setDisplay(disp);
        host.frameLimiter().configureFromDisplay(disp, 360);

        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        host.driver().controller().shell().clock().reset();
        host.resetBudgetStats();

        const double dt = 1.0 / 360.0;
        int steps = 0;
        auto countStep = [&](double, const FrameInputSnapshot&) { ++steps; };

        for (int i = 0; i < 360; ++i) {
            const auto rep = host.stepFrame(dt, 0.0005, countStep);
            CHECK(rep.pace.active && !rep.pace.overBudget);
            CHECK(approxEq(rep.pace.targetFrameSeconds, dt, 1e-9));
            CHECK(rep.pace.sleepSeconds < 0.001); // 360 Hz uses pure QPC spin-wait
            CHECK(rep.session.controller.frame.interpolationAlpha >= 0.0);
            CHECK(rep.session.controller.frame.interpolationAlpha < 1.0);
        }
        // 1.0 second at 60 Hz fixed step => 60 steps (allow +/-1 for float rounding).
        CHECK(steps >= 59 && steps <= 61);
        CHECK(host.budgetStats().pacedFrames == 360);
        CHECK(host.budgetStats().overBudgetFrames == 0);

        // Over-budget spike combined with focus loss drops excess dt and releases input.
        host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
        const auto spikeBlur = host.stepFrame(2.5, 0.005, countStep);
        CHECK(spikeBlur.pace.active && spikeBlur.pace.overBudget);
        CHECK(spikeBlur.session.controller.frame.inputReleased);
        CHECK(spikeBlur.session.controller.frame.stepsExecuted == 0);
        CHECK(host.budgetStats().overBudgetFrames == 1);

        // While paused, a huge frame spike still executes 0 fixed steps and logs budget accurately.
        host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
        host.stepFrame(dt, 0.0005, countStep);
        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();
        const auto pauseSpike = host.stepFrame(10.0, 0.0005, countStep);
        CHECK(pauseSpike.session.controller.frame.stepsExecuted == 0);
        CHECK(pauseSpike.session.controller.frame.state == AppState::PauseMenu);
        CHECK(!pauseSpike.pace.overBudget);
    }
}

void testWin32CaptureHighDpiWheelSettingsCliAndCueOrdering() {
    using namespace pp::app;

    auto packWheel = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            static_cast<std::uint32_t>(static_cast<std::uint16_t>(delta)) << 16);
    };

    // 1. Win32InputAccumulator & Win32WindowPump: WM_CAPTURECHANGED & WM_KILLFOCUS reset
    // raw-mouse deltas / mouse buttons / wheel accumulator, and high-DPI wheel rounding.
    {
        Win32WindowPump pump;
        CHECK(pump.isFocused());

        // Hold W + Left mouse button + accumulate raw mouse delta.
        pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0);
        pump.dispatchMessage(win32_msg::kLButtonDown, 0, 0);
        pump.accumulator().addWin32RawMouseCounts(24, -12);

        // Two sub-notch wheel ticks (40 + 40 = 80 < 120) should NOT fire yet.
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(40), 0).handled);
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(40), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 80);
        const RawFrameInput sub = pump.consumeFrameInput();
        CHECK(!sub.hasMouse(AppMouseBtn::WheelUp));
        CHECK(!sub.hasMouse(AppMouseBtn::WheelDown));

        // Add another 60 (80 + 60 = 140 >= 120): fires WheelUp and preserves +20 remainder.
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 20);
        const RawFrameInput tick = pump.consumeFrameInput();
        CHECK(tick.hasMouse(AppMouseBtn::WheelUp));
        CHECK(!tick.hasMouse(AppMouseBtn::WheelDown));

        // Direction flip (-50) resets positive remainder instead of leaving stale +20.
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(-50), 0);
        CHECK(pump.accumulator().wheelDeltaRemainder() == -50);
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(-70), 0);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
        const RawFrameInput downTick = pump.consumeFrameInput();
        CHECK(downTick.hasMouse(AppMouseBtn::WheelDown));

        // WM_CAPTURECHANGED clears mouse buttons, raw deltas, and wheel remainder
        // while keeping focus and held keyboard keys intact.
        pump.accumulator().addWin32RawMouseCounts(15, 9);
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0);
        CHECK(pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0).handled);
        CHECK(pump.isFocused());
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
        const RawFrameInput afterCap = pump.consumeFrameInput();
        CHECK(afterCap.hasKey(AppKey::W));
        CHECK(!afterCap.hasMouse(AppMouseBtn::Left));
        CHECK(approxEq(afterCap.mouseDeltaX, 0.0, 1e-4));
        CHECK(approxEq(afterCap.mouseDeltaY, 0.0, 1e-4));

        // WM_KILLFOCUS clears held keys, mouse buttons, raw deltas, and wheel remainder.
        pump.dispatchMessage(win32_msg::kRButtonDown, 0, 0);
        pump.accumulator().addWin32RawMouseCounts(-30, 18);
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(-60), 0);
        CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0, 0).handled);
        CHECK(!pump.isFocused());
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
        const RawFrameInput afterKill = pump.consumeFrameInput();
        CHECK(!afterKill.focused);
        CHECK(!afterKill.hasKey(AppKey::W));
        CHECK(!afterKill.hasMouse(AppMouseBtn::Right));
        CHECK(approxEq(afterKill.mouseDeltaX, 0.0, 1e-4));
        CHECK(approxEq(afterKill.mouseDeltaY, 0.0, 1e-4));
    }

    // 2. AppShellWin32Host CLI smoke test: --settings=<path> inline syntax & shutdown(true) persistence.
    {
        const std::filesystem::path tmpPath =
            std::filesystem::temp_directory_path() / "pp_app_shell_inline_settings_smoke.ini";
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        const std::string settingsArg = std::string("--settings=") + tmpPath.string();

        // First launch: inline --settings=<path>, override display/FOV, persist via shutdown(true).
        {
            const char* argv[] = {
                "app_shell",
                settingsArg.c_str(),
                "--width=1920",
                "--height=1080",
                "--refresh=144",
                "--fov=88",
                "--headless",
            };
            AppShellWin32Host host;
            const auto startup = host.startup(7, argv);
            CHECK(startup.ok);
            CHECK(!startup.exitEarly);
            CHECK(startup.settingsPath == tmpPath.string());
            CHECK(!startup.loadedSettings);
            CHECK(host.driver().controller().shell().display().width == 1920);
            CHECK(host.driver().controller().shell().display().height == 1080);
            CHECK(host.driver().controller().shell().display().refreshHz == 144);
            CHECK(approxEq(host.driver().controller().shell().display().verticalFovDegrees, 88.0, 1e-4));

            // Mutate sensitivity before shutdown(true) to confirm round-trip persistence.
            host.driver().settingsModel().syncFromShell(host.driver().controller().shell());
            host.driver().settingsModel().setInvertMouseY(true);
            CHECK(host.driver().applySettings(&host.frameLimiter(), startup.effectiveFpsCap));
            CHECK(host.shutdown(true));
            CHECK(host.lastShutdownSummary().find("settings=saved") != std::string::npos);
            CHECK(std::filesystem::exists(tmpPath));
        }

        // Second launch: loads persisted INI via --settings=<path> with no display overrides.
        {
            const char* argv[] = {
                "app_shell",
                settingsArg.c_str(),
                "--headless",
            };
            AppShellWin32Host host2;
            const auto startup2 = host2.startup(3, argv);
            CHECK(startup2.ok);
            CHECK(startup2.loadedSettings);
            CHECK(host2.driver().controller().shell().display().width == 1920);
            CHECK(host2.driver().controller().shell().display().height == 1080);
            CHECK(host2.driver().controller().shell().display().refreshHz == 144);
            CHECK(approxEq(host2.driver().controller().shell().display().verticalFovDegrees, 88.0, 1e-4));
            CHECK(host2.driver().controller().shell().controls().settings().invertMouseY);
            CHECK(host2.shutdown(false));
        }

        std::filesystem::remove(tmpPath, ec);
    }

    // 3. ShellAudioCueTracker cue ordering on failLoad() and restartHunt() with bounded ring wrap.
    {
        auto noop = [](double, const FrameInputSnapshot&) {};
        ContractCatalogEntry c{};
        c.selection.contractId = "cue_order_hunt";
        c.selection.title = "Cue Order Hunt";
        c.selection.zoneFile = "test.zon";

        AppShellWin32Host host;
        host.driver().controller().setCatalog({c});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));

        ShellAudioCueTracker tracker;
        tracker.setMaxHistory(4);
        tracker.reset(host.driver());

        // Start Hunt -> Loading.
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        const auto sStart = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto startCues = tracker.collectAndRecord(host.driver(), sStart);
        CHECK(!startCues.empty());
        CHECK(startCues.front().id == ShellAudioCueId::StateEnterLoading);

        // failLoad() -> ContractBriefing + LoadFailed ordering.
        CHECK(host.driver().failLoad("bad zone crc"));
        const auto sFail = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto failCues = tracker.collectAndRecord(host.driver(), sFail);
        CHECK(failCues.size() >= 2);
        CHECK(failCues[0].id == ShellAudioCueId::StateEnterBriefing);
        CHECK(failCues[1].id == ShellAudioCueId::LoadFailed);
        CHECK(failCues[1].detail == "bad zone crc");

        // Enter LiveHunt, then restartHunt() -> StateEnterLoading + HuntRestarted ordering.
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        const auto sReload = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        tracker.collectAndRecord(host.driver(), sReload);
        CHECK(host.driver().completeLoad());
        const auto sLive = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        tracker.collectAndRecord(host.driver(), sLive);

        CHECK(host.driver().restartHunt("retry"));
        const auto sRestart = host.driver().advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto restartCues = tracker.collectAndRecord(host.driver(), sRestart);
        CHECK(restartCues.size() >= 2);
        CHECK(restartCues[0].id == ShellAudioCueId::StateEnterLoading);
        CHECK(restartCues[1].id == ShellAudioCueId::HuntRestarted);

        // Bounded history ring never exceeds maxHistory and retains the most recent cue.
        CHECK(tracker.history().size() == 4);
        CHECK(tracker.history().back().id == restartCues.back().id);
    }
}

void testMultiMonitorDpiBridgeReleaseAndRefreshSoak() {
    using namespace pp::app;

    // 1. Multi-monitor negative-origin window placement with taskbar offsets + DPI scaling helpers.
    {
        CHECK(approxEq(dpiScaleFactor(0), 1.0, 1e-6));
        CHECK(approxEq(dpiScaleFactor(-120), 1.0, 1e-6));
        CHECK(approxEq(dpiScaleFactor(96), 1.0, 1e-6));
        CHECK(approxEq(dpiScaleFactor(120), 1.25, 1e-6));
        CHECK(approxEq(dpiScaleFactor(144), 1.5, 1e-6));
        CHECK(approxEq(dpiScaleFactor(192), 2.0, 1e-6));
        CHECK(approxEq(dpiScaleFactor(24), 0.5, 1e-6));
        CHECK(approxEq(dpiScaleFactor(960), 4.0, 1e-6));
        CHECK(scalePxForDpi(100, 144) == 150);
        CHECK(scalePxForDpi(-40, 120) == -50);
        CHECK(scalePxForDpi(0, 192) == 0);

        const RectPx negBounds{-1920, -1080, 0, 0};
        const RectPx negLeftTaskbarWork{-1872, -1080, 0, 0};
        const RectPx negTopTaskbarWork{-1920, -1040, 0, 0};

        DisplayConfig borderless{};
        borderless.mode = DisplayMode::BorderlessFullscreen;
        borderless.width = 1280;
        borderless.height = 720;
        const RectPx borderlessRect = computeWindowRect(borderless, negLeftTaskbarWork, negBounds);
        CHECK(borderlessRect.left == -1920);
        CHECK(borderlessRect.top == -1080);
        CHECK(borderlessRect.right == 0);
        CHECK(borderlessRect.bottom == 0);

        DisplayConfig windowed{};
        windowed.mode = DisplayMode::Windowed;
        windowed.width = 1280;
        windowed.height = 720;
        const RectPx winLeftTaskbar = computeWindowRect(windowed, negLeftTaskbarWork, negBounds);
        CHECK(winLeftTaskbar.width() == 1280);
        CHECK(winLeftTaskbar.height() == 720);
        CHECK(winLeftTaskbar.left == -1872 + (1872 - 1280) / 2);
        CHECK(winLeftTaskbar.top == -1080 + (1080 - 720) / 2);
        CHECK(winLeftTaskbar.left >= negLeftTaskbarWork.left);

        const RectPx winTopTaskbar = computeWindowRect(windowed, negTopTaskbarWork, negBounds);
        CHECK(winTopTaskbar.width() == 1280);
        CHECK(winTopTaskbar.height() == 720);
        CHECK(winTopTaskbar.left == -1920 + (1920 - 1280) / 2);
        CHECK(winTopTaskbar.top == -1040 + (1040 - 720) / 2);
        CHECK(winTopTaskbar.top >= negTopTaskbarWork.top);

        // Oversized windowed config clamps to negative-origin work area without spilling onto taskbar.
        DisplayConfig oversized = windowed;
        oversized.width = 2560;
        oversized.height = 1440;
        const RectPx winClamped = computeWindowRect(oversized, negLeftTaskbarWork, negBounds);
        CHECK(winClamped.left == negLeftTaskbarWork.left);
        CHECK(winClamped.top == negLeftTaskbarWork.top);
        CHECK(winClamped.right == negLeftTaskbarWork.right);
        CHECK(winClamped.bottom == negLeftTaskbarWork.bottom);
    }

    // 2. field_session_bridge.hpp toFieldWeaponInput release-flag gating prevents residual trigger/zoom leaks.
    {
        FrameInputSnapshot releasedSnap{};
        releasedSnap.released = true;
        releasedSnap.primaryFire = true;
        releasedSnap.secondaryAim = true;
        releasedSnap.reloadPressed = true;

        const pp::FieldWeaponInput weapIn = toFieldWeaponInput(releasedSnap, true, 1.0f);
        CHECK(!weapIn.fireHeld);
        CHECK(!weapIn.aimHeld);
        CHECK(!weapIn.reloadHeld);
        CHECK(weapIn.zoomDelta == 0.0f);
        CHECK(!weapIn.focused);
    }

    // 3. field_session_bridge.hpp pause -> focus loss -> resume during active reload/zoom.
    {
        AppShell shell;
        ContractSelection contract{};
        contract.contractId = "bridge_pause_release";
        contract.zoneFile = "test.zon";
        CHECK(shell.router().selectContract(contract) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        CHECK(shell.router().state() == AppState::LiveHunt);

        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = "bridge_pause_release";
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 500;
        sCfg.mission.objectives.push_back(obj);
        pp::GroundWalkState walkState{};
        pp::FieldSession session(sCfg);
        auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
            pp::GroundSample s{};
            s.valid = true;
            s.groundY = 0.0f;
            s.hasNormal = true;
            s.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return s;
        };

        // Prime one active frame.
        RawFrameInput active{};
        active.focused = true;
        active.setKey(AppKey::R, true);
        active.mouseDeltaX = 12.0f;
        active.mouseDeltaY = -6.0f;
        const auto r1 = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, active, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(r1.frame.state == AppState::LiveHunt);
        CHECK(r1.steppedSessionThisFrame);
        const float yawAfterActive = walkState.yaw;

        // Pause frame with leftover mouse delta + zoomDelta.
        RawFrameInput pauseIn{};
        pauseIn.focused = true;
        pauseIn.setKey(AppKey::Escape, true);
        pauseIn.setKey(AppKey::R, true);
        pauseIn.mouseDeltaX = 40.0f;
        pauseIn.mouseDeltaY = -20.0f;
        const auto rPause = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, pauseIn, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(rPause.frame.state == AppState::PauseMenu);
        CHECK(!rPause.steppedSessionThisFrame);

        // Focus loss while paused.
        RawFrameInput unfocused{};
        unfocused.focused = false;
        unfocused.mouseDeltaX = 99.0f;
        const auto rBlur = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, unfocused, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(rBlur.frame.state == AppState::PauseMenu);
        CHECK(!rBlur.steppedSessionThisFrame);

        // Resume frame with mouse delta & zoomDelta injected during router release edge.
        RawFrameInput resumeIn{};
        resumeIn.focused = true;
        resumeIn.setKey(AppKey::Escape, true);
        resumeIn.setKey(AppKey::R, true);
        resumeIn.mouseDeltaX = 25.0f;
        resumeIn.mouseDeltaY = -15.0f;
        const auto rResume = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, resumeIn, flatSampler, pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(rResume.frame.state == AppState::LiveHunt);
        CHECK(rResume.frame.inputReleased);
        CHECK(approxEq(walkState.yaw, yawAfterActive, 1e-5));
    }

    // 4. AppShellWin32Host pause/resume high-refresh soak (60 -> 144 -> 240 Hz live switch).
    {
        AppShellWin32Host host;
        ContractCatalogEntry c{};
        c.selection.contractId = "refresh_soak";
        c.selection.title = "Refresh Soak";
        c.selection.zoneFile = "soak.zon";
        host.driver().controller().setCatalog({c});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        host.resetBudgetStats();

        auto noop = [](double, const FrameInputSnapshot&) {};
        const int rates[3] = {60, 144, 240};
        for (int rIdx = 0; rIdx < 3; ++rIdx) {
            const int hz = rates[rIdx];
            host.driver().settingsModel().syncFromShell(host.driver().controller().shell());
            host.driver().settingsModel().setRefreshHz(hz);
            host.driver().settingsModel().setVsync(false);
            (void)host.applyWorkingSettings();
            if (rIdx == 0) {
                host.frameLimiter().configureFromDisplay(host.driver().controller().shell().display());
            }
            CHECK(host.driver().controller().shell().display().refreshHz == hz);

            const double frameDt = 1.0 / static_cast<double>(hz);
            const double workDt = frameDt * 0.5;
            for (int f = 0; f < 10; ++f) {
                const auto rep = host.stepFrame(frameDt, workDt, noop);
                CHECK(rep.pace.active);
                CHECK(!rep.pace.overBudget);
                CHECK(approxEq(rep.pace.targetFrameSeconds, frameDt, 1e-6));
                CHECK(rep.session.controller.frame.interpolationAlpha >= 0.0);
                CHECK(rep.session.controller.frame.interpolationAlpha < 1.0);
            }

            // Pause one frame, then resume cleanly without losing refresh config.
            CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
            host.driver().controller().syncAfterExternalTransition();
            const auto pausedRep = host.stepFrame(frameDt, workDt, noop);
            CHECK(pausedRep.session.controller.stateAfter == AppState::PauseMenu);
            CHECK(pausedRep.session.controller.frame.stepsExecuted == 0);
            CHECK(host.driver().controller().shell().router().resume() == TransitionResult::Ok);
            host.driver().controller().syncAfterExternalTransition();
            const auto resumeRep = host.stepFrame(frameDt, workDt, noop);
            CHECK(resumeRep.session.controller.stateAfter == AppState::LiveHunt);
        }

        const auto& stats = host.budgetStats();
        CHECK(stats.totalFrames == 36);
        CHECK(stats.pacedFrames == 36);
        CHECK(stats.overBudgetFrames == 0);
        CHECK(stats.byState[static_cast<std::size_t>(AppState::LiveHunt)].pacedFrames == 33);
        CHECK(stats.byState[static_cast<std::size_t>(AppState::PauseMenu)].pacedFrames == 3);
        CHECK(stats.recentCount == 36);
        CHECK(stats.worstRecentElapsedSeconds() > 0.0);
        const std::string breakdown = formatWin32StateBudgetBreakdown(stats);
        CHECK(breakdown.find("LiveHunt") != std::string::npos);
        CHECK(breakdown.find("PauseMenu") != std::string::npos);
    }
}

void testDpiChangedAndDisplayChangePump() {
    using namespace pp::app;

    auto packU16Pair = [](std::uint16_t lo, std::uint16_t hi) -> std::uintptr_t {
        return static_cast<std::uintptr_t>((static_cast<std::uint32_t>(hi) << 16) | lo);
    };

    // 1. Direct Win32WindowPump WM_DPICHANGED + WM_DISPLAYCHANGE dispatch.
    {
        Win32WindowPump pump;
        const auto dpiRes = pump.dispatchMessage(
            win32_window_msg::kDpiChanged,
            packU16Pair(144, 144),
            0);
        CHECK(dpiRes.handled);
        CHECK(dpiRes.dpiChanged);
        CHECK(!dpiRes.displayChanged);
        CHECK(dpiRes.dpiX == 144);
        CHECK(dpiRes.dpiY == 144);
        CHECK(approxEq(dpiScaleFactor(dpiRes.dpiX), 1.5f, 1e-5f));
        CHECK(scalePxForDpi(100, dpiRes.dpiX) == 150);

        const auto dispRes = pump.dispatchMessage(
            win32_window_msg::kDisplayChange,
            32,
            static_cast<std::intptr_t>(packU16Pair(2560, 1440)));
        CHECK(dispRes.handled);
        CHECK(dispRes.displayChanged);
        CHECK(!dispRes.dpiChanged);
        CHECK(dispRes.width == 2560);
        CHECK(dispRes.height == 1440);
    }

    // 2. AppShellWin32Host coalesces multiple WM_DPICHANGED messages before stepFrame,
    //    preserves prevDpi across the frame, logs transition, and clears single-frame flags.
    {
        AppShellWin32Host host;
        const char* argv[] = {"app_shell_dpi", "--refresh", "120", "--no-vsync"};
        CHECK(host.startup(4, argv).ok);
        CHECK(host.windowDpi() == kWin32DefaultDpi);
        CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5f));

        // Simulate dragging across 96 -> 120 -> 144 DPI before the next frame ticks.
        CHECK(host.dispatchWindowMessage(win32_window_msg::kDpiChanged, packU16Pair(120, 120), 0).dpiChanged);
        CHECK(host.dispatchWindowMessage(win32_window_msg::kDpiChanged, packU16Pair(144, 144), 0).dpiChanged);
        CHECK(host.dispatchWindowMessage(
            win32_window_msg::kDisplayChange,
            32,
            static_cast<std::intptr_t>(packU16Pair(3840, 2160))).displayChanged);

        CHECK(host.windowDpi() == 144);
        CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

        auto noop = [](double, const FrameInputSnapshot&) {};
        const auto rep = host.stepFrame(1.0 / 120.0, 0.004, noop);
        CHECK(rep.dpiChanged);
        CHECK(rep.prevDpi == 96);
        CHECK(rep.dpiX == 144);
        CHECK(rep.dpiY == 144);
        CHECK(rep.displayChanged);
        CHECK(rep.displayChangeWidth == 3840);
        CHECK(rep.displayChangeHeight == 2160);

        const std::string line = formatWin32HostFrameReport(rep);
        CHECK(line.find("displayChanged=1(3840x2160)") != std::string::npos);
        CHECK(line.find("dpi=144(from 96,scale=1.50)") != std::string::npos);

        // Next frame clears single-frame DPI/displayChanged flags while keeping windowDpi().
        const auto next = host.stepFrame(1.0 / 120.0, 0.004, noop);
        CHECK(!next.dpiChanged);
        CHECK(!next.displayChanged);
        CHECK(host.windowDpi() == 144);
        CHECK(formatWin32HostFrameReport(next).find("dpi=") == std::string::npos);

        // Re-running startup resets tracked DPI back to kWin32DefaultDpi.
        CHECK(host.startup(4, argv).ok);
        CHECK(host.windowDpi() == kWin32DefaultDpi);
        CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5f));
    }

#ifdef _WIN32
    // Verify null HWND fallback returns kWin32DefaultDpi safely.
    CHECK(queryWindowDpi(nullptr) == kWin32DefaultDpi);
#endif
}

void testWin32RawMouseScaleAndFirstFrameAfterLoad() {
    using namespace pp::app;

    // 1. Win32InputAccumulator raw mouse scale clamping, non-finite guarding, and +Y inversion.
    {
        Win32InputAccumulator acc;
        CHECK(approxEq(acc.rawMouseScale(), 1.0f, 1e-6f));

        // Clamp bounds & non-finite reset.
        acc.setRawMouseScale(0.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05f, 1e-6f));
        acc.setRawMouseScale(-5.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05f, 1e-6f));
        acc.setRawMouseScale(99.0f);
        CHECK(approxEq(acc.rawMouseScale(), 10.0f, 1e-6f));
        acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
        CHECK(approxEq(acc.rawMouseScale(), 1.0f, 1e-6f));
        acc.setRawMouseScale(std::numeric_limits<float>::infinity());
        CHECK(approxEq(acc.rawMouseScale(), 1.0f, 1e-6f));

        // Valid scale + RAWMOUSE (+Y down -> +Y up) + NaN/Inf rejection.
        acc.setRawMouseScale(0.5f);
        acc.addWin32RawMouseCounts(20, -10);
        acc.addRawMouseDelta(std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity());
        const RawFrameInput out = acc.consumeFrameInput();
        CHECK(approxEq(out.mouseDeltaX, 10.0f, 1e-5f));
        CHECK(approxEq(out.mouseDeltaY, 5.0f, 1e-5f));
        const RawFrameInput cleared = acc.consumeFrameInput();
        CHECK(approxEq(cleared.mouseDeltaX, 0.0f, 1e-6f));
        CHECK(approxEq(cleared.mouseDeltaY, 0.0f, 1e-6f));
    }

    // 2. dpiScaleFactor parity with bounds & queryWindowDpi default.
    {
        CHECK(approxEq(dpiScaleFactor(0), 1.0f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(-96), 1.0f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(24), 0.5f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(96), 1.0f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(144), 1.5f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(192), 2.0f, 1e-6f));
        CHECK(approxEq(dpiScaleFactor(960), 4.0f, 1e-6f));
#ifdef _WIN32
        CHECK(approxEq(dpiScaleFactor(queryWindowDpi(nullptr)), 1.0f, 1e-6f));
#endif
    }

    // 3. First-frame-after-load semantics:
    //    - When at least one frame steps in Loading, the startLoad() release flag is consumed,
    //      so the very first LiveHunt frame accepts intentional movement/look/fire/zoom.
    //    - When completeLoad() is called immediately without stepping Loading, the pending
    //      release flag guards that first frame and drops look/weapon/zoom deltas.
    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };
    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "first_frame";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 500;
    sCfg.mission.objectives.push_back(obj);

    pp::app::ContractSelection c{};
    c.contractId = "first_frame";
    c.title = "First Frame";
    c.zoneFile = "first.zon";

    {
        pp::app::AppShell shell;
        pp::GroundWalkState walk{};
        pp::FieldSession session(sCfg);
        CHECK(session.isValid());
        CHECK(shell.router().selectContract(c) == pp::app::TransitionResult::Ok);
        CHECK(shell.router().startLoad() == pp::app::TransitionResult::Ok);

        // Step once during Loading to consume the startLoad() release flag.
        pp::app::RawFrameInput idle{};
        pp::app::advanceAppShellWithFieldSession(shell, walk, session, 1.0 / 60.0, idle, flatSampler);
        CHECK(shell.router().completeLoad() == pp::app::TransitionResult::Ok);

        pp::app::RawFrameInput firstLive{};
        firstLive.focused = true;
        firstLive.setKey(pp::app::AppKey::W, true);
        firstLive.mouseDeltaX = 16.0f;
        const auto res = pp::app::advanceAppShellWithFieldSession(
            shell, walk, session, 1.0 / 60.0, firstLive, flatSampler);
        CHECK(res.frame.state == pp::app::AppState::LiveHunt);
        CHECK(!res.frame.inputReleased);
        CHECK(res.walkedThisFrame);
        CHECK(walk.z > 0.0f || walk.x != 0.0f || walk.yaw != 0.0f);
        CHECK(std::fabs(walk.yaw) > 1e-5f);
    }

    {
        pp::app::AppShell shell;
        pp::GroundWalkState walk{};
        pp::FieldSession session(sCfg);
        CHECK(session.isValid());
        CHECK(shell.router().selectContract(c) == pp::app::TransitionResult::Ok);
        CHECK(shell.router().startLoad() == pp::app::TransitionResult::Ok);
        // No frame stepped during Loading -> startLoad() release flag is still pending.
        CHECK(shell.router().completeLoad() == pp::app::TransitionResult::Ok);

        pp::app::RawFrameInput firstLive{};
        firstLive.focused = true;
        firstLive.setKey(pp::app::AppKey::W, true);
        firstLive.setMouse(pp::app::AppMouseBtn::Left, true);
        firstLive.mouseDeltaX = 32.0f;
        const auto res = pp::app::advanceAppShellWithFieldSession(
            shell, walk, session, 1.0 / 60.0, firstLive, flatSampler,
            pp::GroundWalkConfig{}, false, false, 1.5f);
        CHECK(res.frame.state == pp::app::AppState::LiveHunt);
        CHECK(res.frame.inputReleased);
        CHECK(approxEq(walk.yaw, 0.0f, 1e-6f));
    }
}

void testWin32WindowMinimizeAndRestore() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // 1. Win32WindowPump flags WM_SIZE minimize (SIZE_MINIMIZED or 0x0) without losing dimensions.
    {
        Win32WindowPump pump;
        const auto minZero = pump.dispatchMessage(
            win32_window_msg::kSize, win32_window_msg::kSizeRestored, 0);
        CHECK(minZero.handled);
        CHECK(minZero.sizeChanged);
        CHECK(minZero.minimized);
        CHECK(minZero.width == 0 && minZero.height == 0);

        const std::intptr_t lParam1280x720 = (static_cast<std::intptr_t>(720) << 16) | 1280;
        const auto minFlag = pump.dispatchMessage(
            win32_window_msg::kSize, win32_window_msg::kSizeMinimized, lParam1280x720);
        CHECK(minFlag.handled);
        CHECK(minFlag.sizeChanged);
        CHECK(minFlag.minimized);

        const auto restored = pump.dispatchMessage(
            win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1280x720);
        CHECK(restored.handled);
        CHECK(restored.sizeChanged);
        CHECK(!restored.minimized);
        CHECK(restored.width == 1280 && restored.height == 720);
    }

    // 2. AppShellWin32Host ignores minimized WM_SIZE for display config & prevClient* tracking.
    {
        AppShellWin32Host host;
        DisplayConfig cfg = host.driver().controller().shell().display();
        cfg.width = 1600;
        cfg.height = 900;
        cfg.refreshHz = 144;
        host.driver().controller().shell().setDisplay(cfg);
        host.driver().syncSettingsFromShell();
        CHECK(!host.isMinimized());

        // Minimize directly: display stays 1600x900, displayResized stays false.
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
        CHECK(host.isMinimized());
        CHECK(host.driver().controller().shell().display().width == 1600);
        CHECK(host.driver().controller().shell().display().height == 900);
        const auto minRep = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
        CHECK(!minRep.displayResized);
        CHECK(minRep.prevClientWidth == 0 && minRep.prevClientHeight == 0);

        // Resize to 1920x1080, then minimize (0x0), then restore to 1920x1080 before stepping:
        // prevClient* must remain 1600x900 and isMinimized() clears on restore.
        const std::intptr_t lParam1920x1080 = (static_cast<std::intptr_t>(1080) << 16) | 1920;
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1920x1080);
        CHECK(!host.isMinimized());
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, 0);
        CHECK(host.isMinimized());
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1920x1080);
        CHECK(!host.isMinimized());

        const auto rep = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
        CHECK(rep.displayResized);
        CHECK(rep.prevClientWidth == 1600 && rep.prevClientHeight == 900);
        CHECK(rep.clientWidth == 1920 && rep.clientHeight == 1080);
        CHECK(host.driver().controller().shell().display().width == 1920);
        CHECK(host.driver().controller().shell().display().height == 1080);
        const std::string diag = formatWin32HostFrameReport(rep);
        CHECK(diag.find("resized=1920x1080(from 1600x900)") != std::string::npos);
    }
}

void testAudioCueReplayToQuitToMenuHistory() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_replay_seq";
    entry.selection.title = "Cue Replay Seq";
    entry.selection.zoneFile = "ZoneReplay.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    // Finish first hunt into TrophySummary.
    pp::HuntSummary summary{};
    summary.status = pp::MissionStatus::Succeeded;
    summary.elapsedSeconds = 12.0;
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::TrophySummary);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);
    CHECK(tracker.maxHistory() == 4);
    CHECK(tracker.history().empty());

    // Step 1: TrophySummary -> replay -> Loading.
    ShellSessionStepReport replayStep{};
    CHECK(driver.activateMenuItemId("replay"));
    replayStep.controller.activatedItemId = "replay";
    replayStep.controller.stateAfter = driver.controller().shell().router().state();
    const auto replayCues = tracker.collectAndRecord(driver, replayStep);
    CHECK(!replayCues.empty());
    bool sawConfirmReplay = false;
    bool sawEnterLoading = false;
    bool sawHuntRestarted = false;
    for (const auto& ev : replayCues) {
        if (ev.id == ShellAudioCueId::MenuConfirm && ev.detail == "replay") sawConfirmReplay = true;
        if (ev.id == ShellAudioCueId::StateEnterLoading) sawEnterLoading = true;
        if (ev.id == ShellAudioCueId::HuntRestarted) sawHuntRestarted = true;
    }
    CHECK(sawConfirmReplay);
    CHECK(sawEnterLoading);
    CHECK(sawHuntRestarted);

    // Step 2: Advance load through completion into LiveHunt.
    CHECK(driver.completeLoad());
    ShellSessionStepReport loadDoneStep{};
    loadDoneStep.controller.stateAfter = driver.controller().shell().router().state();
    const auto loadDoneCues = tracker.collectAndRecord(driver, loadDoneStep);
    bool sawEnterLiveHunt = false;
    bool sawLoadCompleted = false;
    for (const auto& ev : loadDoneCues) {
        if (ev.id == ShellAudioCueId::StateEnterLiveHunt) sawEnterLiveHunt = true;
        if (ev.id == ShellAudioCueId::LoadCompleted) sawLoadCompleted = true;
    }
    CHECK(sawEnterLiveHunt);
    CHECK(sawLoadCompleted);

    // Step 3: LiveHunt -> PauseMenu via Escape.
    RawFrameInput pauseIn{};
    pauseIn.setKey(AppKey::Escape, true);
    const auto pauseStep = driver.advanceFrame(1.0 / 60.0, pauseIn, noopStep);
    CHECK(pauseStep.controller.stateAfter == AppState::PauseMenu);
    const auto pauseCues = tracker.collectAndRecord(driver, pauseStep);
    bool sawEnterPause = false;
    for (const auto& ev : pauseCues) {
        if (ev.id == ShellAudioCueId::StateEnterPauseMenu) sawEnterPause = true;
    }
    CHECK(sawEnterPause);

    // Step 4: PauseMenu -> QuitToMenu -> MainMenu.
    CHECK(driver.activateMenuItemId("main_menu"));
    ShellSessionStepReport quitMenuStep{};
    quitMenuStep.controller.activatedItemId = "main_menu";
    quitMenuStep.controller.stateAfter = driver.controller().shell().router().state();
    CHECK(quitMenuStep.controller.stateAfter == AppState::MainMenu);
    const auto quitCues = tracker.collectAndRecord(driver, quitMenuStep);
    bool sawEnterMainMenu = false;
    for (const auto& ev : quitCues) {
        if (ev.id == ShellAudioCueId::StateEnterMainMenu) sawEnterMainMenu = true;
    }
    CHECK(sawEnterMainMenu);

    // Verify bounded history eviction kept exactly the newest 4 cues.
    CHECK(tracker.history().size() == 4);
    const std::string histText = formatShellAudioCueHistory(tracker.history(), true);
    CHECK(histText.find("StateEnterMainMenu") != std::string::npos);
    CHECK(histText.find("MenuConfirm(replay)") == std::string::npos);

    tracker.clearHistory();
    CHECK(tracker.history().empty());
}

void testCliInvalidOverridePreservesIniAndDisplaySummary() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path tmpIni = fs::temp_directory_path() / "pp_app_shell_cli_invalid_fallback.ini";

    // Write valid persisted INI settings first.
    AppSettings persisted{};
    persisted.display.width = 2560;
    persisted.display.height = 1440;
    persisted.display.refreshHz = 165;
    persisted.display.mode = DisplayMode::Windowed;
    persisted.display.vsync = true;
    persisted.display.verticalFovDegrees = 75.0f;
    CHECK(saveAppSettingsFile(tmpIni, persisted));

    // 1. Valid earlier flags followed by an invalid flag must NOT mutate persisted DisplayConfig or fpsCap.
    {
        const char* badArgv[] = {
            "app_shell",
            "--width=1920",
            "--height=1080",
            "--fps-cap=120",
            "--fov=999",
        };
        const ShellCliArgs badCli = parseShellCliArgs(5, badArgv);
        CHECK(!badCli.ok);
        CHECK(badCli.error.find("--fov") != std::string::npos);

        DisplayConfig disp = persisted.display;
        int fpsCap = 60;
        applyCliOverrides(badCli, disp, fpsCap);
        CHECK(disp.width == 2560);
        CHECK(disp.height == 1440);
        CHECK(disp.refreshHz == 165);
        CHECK(disp.mode == DisplayMode::Windowed);
        CHECK(disp.vsync);
        CHECK(approxEq(disp.verticalFovDegrees, 75.0f));
        CHECK(fpsCap == 60);
    }

    // 2. initializeShellHost with invalid CLI fails cleanly without modifying persisted INI.
    {
        const std::string iniStr = tmpIni.string();
        const char* hostBadArgv[] = {
            "app_shell",
            "--settings",
            iniStr.c_str(),
            "--mode=not_a_mode",
        };
        ShellHostSession session;
        const auto res = initializeShellHost(session, 4, hostBadArgv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(res.message.find("--mode") != std::string::npos);

        AppSettings reloaded{};
        const auto parseRes = loadAppSettingsFile(tmpIni, reloaded);
        CHECK(parseRes.ok);
        CHECK(reloaded.display.width == 2560);
        CHECK(reloaded.display.height == 1440);
        CHECK(reloaded.display.refreshHz == 165);
        CHECK(reloaded.display.mode == DisplayMode::Windowed);
        CHECK(reloaded.display.vsync);
        CHECK(approxEq(reloaded.display.verticalFovDegrees, 75.0f));
    }

    // 3. Valid startup loading persisted INI emits canonical formatDisplaySummaryLine() in startupSummary.
    {
        const std::string iniStr = tmpIni.string();
        const char* goodArgv[] = {
            "app_shell",
            "--settings",
            iniStr.c_str(),
            "--fps-cap=165",
        };
        ShellHostSession session;
        const auto res = initializeShellHost(session, 4, goodArgv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.loadedSettings);
        const std::string expectedDisp = formatDisplaySummaryLine(session.controller.shell().display());
        CHECK(res.startupSummary.find(expectedDisp) != std::string::npos);
        CHECK(res.startupSummary.find("res=2560x1440@165Hz") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=165") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
    }

    std::error_code ec;
    fs::remove(tmpIni, ec);
}

void testWin32InterleavedDisplayDpiMinimizeDiagnostics() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width=1280", "--height=720", "--refresh=144", "--no-vsync"};
    CHECK(host.startup(5, argv).ok);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(!host.isMinimized());

    // Batch 1: WM_DISPLAYCHANGE -> WM_DPICHANGED -> WM_SIZE(minimized) -> WM_SIZE(restored 1600x900)
    const std::intptr_t lParam1920x1080 = (static_cast<std::intptr_t>(1080) << 16) | 1920;
    const std::intptr_t lParam1600x900 = (static_cast<std::intptr_t>(900) << 16) | 1600;
    const std::uintptr_t wParamDpi144 = (static_cast<std::uintptr_t>(144) << 16) | 144u;

    host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, lParam1920x1080);
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, wParamDpi144, 0);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
    CHECK(host.isMinimized());
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1600x900);
    CHECK(!host.isMinimized());

    const auto rep = host.stepFrame(1.0 / 144.0, 0.003, noopStep);
    CHECK(rep.displayResized);
    CHECK(rep.displayChanged);
    CHECK(rep.dpiChanged);
    CHECK(rep.prevClientWidth == 1280 && rep.prevClientHeight == 720);
    CHECK(rep.clientWidth == 1600 && rep.clientHeight == 900);
    CHECK(rep.displayChangeWidth == 1920 && rep.displayChangeHeight == 1080);
    CHECK(rep.prevDpi == 96 && rep.dpiX == 144 && rep.dpiY == 144);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));
    CHECK(host.driver().controller().shell().display().width == 1600);
    CHECK(host.driver().controller().shell().display().height == 900);

    // Verify exact token order in formatWin32HostFrameReport() and formatFrameDiagnostics().
    const std::string repText = formatWin32HostFrameReport(rep);
    const std::size_t posPace = repText.find("pace=ok(");
    const std::size_t posResize = repText.find("resized=1600x900(from 1280x720)");
    const std::size_t posDisp = repText.find("displayChanged=1(1920x1080)");
    const std::size_t posDpi = repText.find("dpi=144(from 96,scale=1.50)");
    CHECK(posPace != std::string::npos);
    CHECK(posResize != std::string::npos && posPace < posResize);
    CHECK(posDisp != std::string::npos && posResize < posDisp);
    CHECK(posDpi != std::string::npos && posDisp < posDpi);

    const std::string diag = host.formatFrameDiagnostics(rep);
    const std::size_t dResize = diag.find("resized=1600x900(from 1280x720)");
    const std::size_t dDisp = diag.find("displayChanged=1(1920x1080)");
    const std::size_t dDpi = diag.find("dpi=144(from 96,scale=1.50)");
    const std::size_t dBudget = diag.find("budget=0/1(");
    const std::size_t dSummary = diag.find("res=1600x900@144Hz");
    const std::size_t dPipe = diag.find(" | ");
    CHECK(dResize != std::string::npos);
    CHECK(dDisp != std::string::npos && dResize < dDisp);
    CHECK(dDpi != std::string::npos && dDisp < dDpi);
    CHECK(dBudget != std::string::npos && dDpi < dBudget);
    CHECK(dSummary != std::string::npos && dBudget < dSummary);
    CHECK(dPipe != std::string::npos && dSummary < dPipe);

    // Batch 2: restore to 1920x1080 followed immediately by minimize(0x0) in the same batch.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1920x1080);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
    CHECK(host.isMinimized());
    const auto rep2 = host.stepFrame(1.0 / 144.0, 0.003, noopStep);
    CHECK(rep2.displayResized);
    CHECK(!rep2.displayChanged);
    CHECK(!rep2.dpiChanged);
    CHECK(rep2.prevClientWidth == 1600 && rep2.prevClientHeight == 900);
    CHECK(rep2.clientWidth == 1920 && rep2.clientHeight == 1080);
    CHECK(host.isMinimized());
}

void testAudioCuePauseSettingsAndMaxHistoryBoundaries() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_pause_settings";
    entry.selection.title = "Pause Settings Cue Test";
    entry.selection.zoneFile = "ZoneCue.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    // 1. maxHistory == 0 records nothing while collectAndRecord still returns live events.
    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(0);
    tracker.reset(driver);
    CHECK(driver.openSettings());
    ShellSessionStepReport openStep{};
    openStep.controller.stateAfter = AppState::PauseMenu;
    const auto openCues = tracker.collectAndRecord(driver, openStep);
    CHECK(openCues.size() == 1);
    CHECK(openCues[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(tracker.history().empty());

    // 2. Full PauseMenu sequence with sufficient history:
    //    SettingsOpened -> SettingsApplied -> SettingsReverted -> SettingsClosed.
    tracker.setMaxHistory(8);
    tracker.clearHistory();
    driver.controller().closeSettings();
    tracker.reset(driver);

    CHECK(driver.openSettings());
    const auto sOpen = tracker.collectAndRecord(driver, openStep);
    CHECK(sOpen.size() == 1 && sOpen[0].id == ShellAudioCueId::SettingsOpened);

    driver.settingsModel().setVerticalFovDegrees(82.0f);
    CHECK(driver.applySettings());
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsAppliedCue(AppState::PauseMenu, "fov=82")});

    driver.settingsModel().setVerticalFovDegrees(95.0f);
    driver.revertSettings();
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsRevertedCue(AppState::PauseMenu, "fov=95")});

    driver.controller().closeSettings();
    ShellSessionStepReport closeStep{};
    closeStep.controller.stateAfter = AppState::PauseMenu;
    const auto sClose = tracker.collectAndRecord(driver, closeStep);
    CHECK(sClose.size() == 1 && sClose[0].id == ShellAudioCueId::SettingsClosed);

    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(tracker.history()[1].id == ShellAudioCueId::SettingsApplied);
    CHECK(tracker.history()[2].id == ShellAudioCueId::SettingsReverted);
    CHECK(tracker.history()[3].id == ShellAudioCueId::SettingsClosed);
    CHECK(formatShellAudioCueHistory(tracker.history(), false) ==
          "SettingsOpened -> SettingsApplied -> SettingsReverted -> SettingsClosed");

    // 3. Shrinking maxHistory to 1 keeps only the single newest cue.
    tracker.setMaxHistory(1);
    CHECK(tracker.maxHistory() == 1);
    CHECK(tracker.history().size() == 1);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsClosed);

    // Recording another cue at maxHistory == 1 replaces the single slot.
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsAppliedCue(AppState::PauseMenu, "final")});
    CHECK(tracker.history().size() == 1);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsApplied);
    CHECK(tracker.history()[0].detail == "final");

    // Shrinking maxHistory to 0 clears the retained history.
    tracker.setMaxHistory(0);
    CHECK(tracker.history().empty());
}

void testSettingsResetDefaultsAndPresetDiffFromIni() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path tmpIni = fs::temp_directory_path() / "pp_app_shell_preset_reset_diff.ini";

    // Persist a custom INI with non-default displayMode, cl_fov, resolution, and binding.
    AppSettings persisted{};
    persisted.display.mode = DisplayMode::ExclusiveFullscreen;
    persisted.display.width = 2560;
    persisted.display.height = 1440;
    persisted.display.refreshHz = 120;
    persisted.display.vsync = true;
    persisted.display.verticalFovDegrees = 78.0f;
    ActionBindingTable customBinds;
    customBinds.setAll(persisted.bindings);
    customBinds.bindKey(AppAction::Crouch, AppKey::C, false);
    persisted.bindings = customBinds.all();
    CHECK(saveAppSettingsFile(tmpIni, persisted));

    AppSettings loaded{};
    CHECK(loadAppSettingsFile(tmpIni, loaded).ok);
    AppShell shell;
    applySettings(shell, loaded);
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());
    CHECK(collectSettingsDiff(model).empty());

    // 1. Applying HighRefreshCompetitive changes displayMode & cl_fov while preserving resolution & custom binding.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    CHECK(model.working().display.mode == DisplayMode::BorderlessFullscreen);
    CHECK(model.working().display.width == 2560 && model.working().display.height == 1440);
    CHECK(approxEq(model.working().display.verticalFovDegrees, 90.0f));
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Crouch)].primaryKey == AppKey::C);

    const std::string presetDiff = formatSettingsDiff(model);
    CHECK(presetDiff.find("display.mode: ExclusiveFullscreen -> BorderlessFullscreen") != std::string::npos);
    CHECK(presetDiff.find("display.cl_fov: 78.0 -> 90.0") != std::string::npos);
    CHECK(presetDiff.find("display.width:") == std::string::npos);
    CHECK(presetDiff.find("bind.Crouch:") == std::string::npos);

    // 2. resetWorkingToDefaults() diffs all customized fields back to factory defaults
    //    without mutating committed() until apply().
    model.resetWorkingToDefaults();
    CHECK(model.isDirty());
    const AppSettings defaults{};
    CHECK(model.committed().display.mode == DisplayMode::ExclusiveFullscreen);
    CHECK(approxEq(model.committed().display.verticalFovDegrees, 78.0f));
    CHECK(model.working().display.mode == defaults.display.mode);
    CHECK(approxEq(model.working().display.verticalFovDegrees, defaults.display.verticalFovDegrees));

    const std::string resetDiff = formatSettingsDiff(model);
    CHECK(resetDiff.find("display.mode: ExclusiveFullscreen -> ") != std::string::npos);
    CHECK(resetDiff.find("display.cl_fov: 78.0 -> ") != std::string::npos);
    CHECK(resetDiff.find("display.width: 2560 -> ") != std::string::npos);
    CHECK(resetDiff.find("bind.Crouch:") != std::string::npos);
    const std::string compact = model.diffSummaryLine(2);
    CHECK(compact.find("(+") != std::string::npos);
    CHECK(compact.find(" more)") != std::string::npos);

    // 3. revert() restores persisted INI state cleanly.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(collectSettingsDiff(model).empty());
    CHECK(model.working().display.mode == DisplayMode::ExclusiveFullscreen);
    CHECK(approxEq(model.working().display.verticalFovDegrees, 78.0f));

    // 4. applySettingsPreset(Default) behaves identically to resetWorkingToDefaults(),
    //    and apply(shell) commits it cleanly.
    applySettingsPreset(model, ShellSettingsPreset::Default);
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(shell.display().mode == defaults.display.mode);
    CHECK(approxEq(shell.display().verticalFovDegrees, defaults.display.verticalFovDegrees));

    std::error_code ec;
    fs::remove(tmpIni, ec);
}

void testHostShutdownSummarySavedSkippedFailed() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path tmpIni = fs::temp_directory_path() / "pp_app_shell_shutdown_summary.ini";
    const fs::path badDir = fs::temp_directory_path() / "pp_app_shell_dir_as_ini_1218";
    const fs::path oldNested = fs::temp_directory_path() / "pp_app_shell_nonexistent_dir_1218";
    std::error_code ec;
    fs::remove_all(oldNested, ec);
    fs::remove_all(badDir, ec);
    fs::create_directories(badDir, ec);
    fs::remove(tmpIni, ec);

    // 1. Valid INI path + persistSettings=true -> settings=saved + display summary + budget breakdown.
    {
        AppSettings seed{};
        seed.display.width = 1280;
        seed.display.height = 720;
        seed.display.refreshHz = 60;
        seed.display.verticalFovDegrees = 65.0f;
        CHECK(saveAppSettingsFile(tmpIni.string(), seed));

        const std::string iniArg = tmpIni.string();
        const char* argv[] = {"app_shell", "--settings", iniArg.c_str(), "--refresh", "144", "--no-vsync"};
        AppShellWin32Host host;
        const auto startRes = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
        CHECK(startRes.ok && !startRes.exitEarly && host.isInitialized());
        CHECK(host.lastShutdownSummary().empty());

        // Step one frame so budget breakdown contains a state bucket.
        auto noop = [](double, const FrameInputSnapshot&) {};
        host.stepFrame(1.0 / 144.0, 0.002, noop);

        // Mutate live FOV before shutdown so persistence can be verified.
        host.driver().settingsModel().setVerticalFovDegrees(88.0f);
        CHECK(host.applyWorkingSettings());

        const std::string expectedDisplay =
            formatDisplaySummaryLine(host.driver().controller().shell().display());
        const bool saved = host.shutdown(true);
        CHECK(saved);
        CHECK(!host.isInitialized());

        const std::string summary = host.lastShutdownSummary();
        CHECK(summary.find("shutdown settings=saved ") == 0);
        CHECK(summary.find("[MainMenu=0/1(") != std::string::npos);
        CHECK(summary.find(expectedDisplay) != std::string::npos);

        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(tmpIni.string(), reloaded).ok);
        CHECK(approxEq(reloaded.display.verticalFovDegrees, 88.0f));
    }

    // 2. Valid INI path + persistSettings=false -> settings=skipped and file left untouched.
    {
        const std::string iniArg = tmpIni.string();
        const char* argv[] = {"app_shell", "--settings", iniArg.c_str()};
        AppShellWin32Host host;
        const auto startRes = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
        CHECK(startRes.ok && host.isInitialized());
        // Startup clears previous shutdown summary.
        CHECK(host.lastShutdownSummary().empty());

        host.driver().settingsModel().setVerticalFovDegrees(72.0f);
        CHECK(host.applyWorkingSettings());

        const std::string expectedDisplay =
            formatDisplaySummaryLine(host.driver().controller().shell().display());
        CHECK(host.shutdown(false));
        const std::string summary = host.lastShutdownSummary();
        CHECK(summary.find("shutdown settings=skipped ") == 0);
        CHECK(summary.find("budget=off ") != std::string::npos);
        CHECK(summary.find(expectedDisplay) != std::string::npos);

        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(tmpIni.string(), reloaded).ok);
        CHECK(approxEq(reloaded.display.verticalFovDegrees, 88.0f));
    }

    // 3. No INI path + persistSettings=true -> settings=skipped.
    {
        const char* argv[] = {"app_shell", "--width", "1920", "--height", "1080"};
        AppShellWin32Host host;
        CHECK(host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv).ok);
        CHECK(host.shutdown(true));
        const std::string summary = host.lastShutdownSummary();
        CHECK(summary.find("shutdown settings=skipped ") == 0);
        CHECK(summary.find("res=1920x1080") != std::string::npos);
    }

    // 4. Existing directory used as INI path + persistSettings=true -> settings=failed.
    {
        const std::string badIniArg = badDir.string();
        const char* argv[] = {"app_shell", "--settings", badIniArg.c_str()};
        AppShellWin32Host host;
        CHECK(host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv).ok);
        const bool saved = host.shutdown(true);
        CHECK(!saved);
        const std::string summary = host.lastShutdownSummary();
        CHECK(summary.find("shutdown settings=failed ") == 0);
        CHECK(summary.find("budget=off ") != std::string::npos);
        CHECK(summary.find(formatDisplaySummaryLine(host.driver().controller().shell().display())) !=
              std::string::npos);
    }

    fs::remove(tmpIni, ec);
    fs::remove_all(badDir, ec);
}

void testHost240HzLoadingSpikeIsolation() {
    using namespace pp::app;

    const char* argv[] = {
        "app_shell",
        "--width", "1920",
        "--height", "1080",
        "--refresh", "240",
        "--no-vsync",
        "--fps-cap", "240",
    };

    AppShellWin32Host host;
    const auto startRes = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    CHECK(startRes.ok && !startRes.exitEarly && host.isInitialized());
    CHECK(host.frameLimiter().isActive());
    CHECK(host.frameLimiter().config().targetFps == 240);
    CHECK(!host.frameLimiter().config().vsyncEnabled);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "pace_240_iso";
    entry.selection.title = "240Hz Spike Isolation";
    entry.selection.zoneFile = "Zone240.zon";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().controller().activateMenuItemId("start_hunt"));
    CHECK(host.driver().controller().shell().router().state() == AppState::Loading);

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Two severe Loading spikes well over the 4.17 ms (240 Hz) budget.
    const auto loadRep1 = host.stepFrame(1.0 / 240.0, 0.025, noop);
    const auto loadRep2 = host.stepFrame(1.0 / 240.0, 0.040, noop);
    CHECK(loadRep1.pace.active && loadRep1.pace.overBudget);
    CHECK(loadRep2.pace.active && loadRep2.pace.overBudget);
    CHECK(loadRep1.session.controller.stateAfter == AppState::Loading);
    CHECK(loadRep2.session.controller.stateAfter == AppState::Loading);

    // Finish load and run 10 steady LiveHunt frames under 4.17 ms.
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);
    for (int i = 0; i < 10; ++i) {
        const auto liveRep = host.stepFrame(1.0 / 240.0, (i % 2 == 0) ? 0.0020 : 0.0030, noop);
        CHECK(liveRep.pace.active && !liveRep.pace.overBudget);
        CHECK(liveRep.session.controller.stateAfter == AppState::LiveHunt);
    }

    // Verify Loading spikes are strictly isolated from LiveHunt bucket.
    const auto loadStats = host.budgetStats().stateStats(AppState::Loading);
    const auto liveStats = host.budgetStats().stateStats(AppState::LiveHunt);
    CHECK(loadStats.pacedFrames == 2 && loadStats.overBudgetFrames == 2);
    CHECK(approxEq(loadStats.maxElapsedSeconds, 0.040, 1e-6));
    CHECK(liveStats.pacedFrames == 10 && liveStats.overBudgetFrames == 0);
    CHECK(approxEq(liveStats.maxElapsedSeconds, 0.0030, 1e-6));

    const std::string breakdown = formatWin32StateBudgetBreakdown(host.budgetStats());
    CHECK(breakdown.find("Loading=2/2(max=40.00ms)") != std::string::npos);
    CHECK(breakdown.find("LiveHunt=0/10(max=3.00ms)") != std::string::npos);

    const std::string budgetSummary = host.formatBudgetSummary();
    CHECK(budgetSummary.find("budget=2/12(") == 0);
    CHECK(budgetSummary.find("[" + breakdown + "]") != std::string::npos);

    // Reset clears both global stats and per-state buckets.
    host.resetBudgetStats();
    CHECK(host.budgetStats().pacedFrames == 0);
    CHECK(formatWin32StateBudgetBreakdown(host.budgetStats()) == "none");
    CHECK(host.formatBudgetSummary() == "budget=off");
}

void testPromptHintsReboundPauseCancelSuppressed() {
    using namespace pp::app;

    AppShellWin32Host host;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "prompt_pause_cancel";
    entry.selection.title = "Pause Prompt Hint Test";
    entry.selection.zoneFile = "ZoneHints.zon";
    host.driver().controller().setCatalog({entry});

    // Rebind Pause and Cancel to distinct keyboard keys and distinct gamepad buttons.
    auto& binds = host.driver().controller().shell().controls().bindings();
    binds.bindKey(AppAction::Pause, AppKey::Tab, false);
    binds.bindPad(AppAction::Pause, AppPadBtn::Start);
    binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
    binds.bindPad(AppAction::Cancel, AppPadBtn::East);
    host.driver().syncSettingsFromShell();

    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().controller().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    CHECK(host.driver().openSettings());
    CHECK(host.driver().controller().shouldSuppressPauseToggle());
    CHECK(!host.driver().controller().pauseAndCancelShareBinding());

    // Direct helper checks for KeyboardMouse, Gamepad, and Auto.
    const auto kbDirect = buildPauseSettingsPromptHints(binds, false, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbDirect.size() == 2);
    CHECK(kbDirect[0].label == "Close" && kbDirect[0].preferredLabel == "Esc");
    CHECK(kbDirect[1].label == "Pause (Suppressed)" && kbDirect[1].preferredLabel == "Tab");

    const auto padDirect = buildPauseSettingsPromptHints(binds, false, PromptDeviceFamily::Gamepad);
    CHECK(padDirect.size() == 2);
    CHECK(padDirect[0].label == "Close" && padDirect[0].preferredLabel == "B");
    CHECK(padDirect[1].label == "Pause (Suppressed)" && padDirect[1].preferredLabel == "Start");

    // HUD view-state & overlay summary checks while dirty in PauseMenu settings overlay.
    host.driver().settingsModel().setVerticalFovDegrees(84.0f);
    const ShellHudViewState kbView = host.buildOverlayViewState(PromptDeviceFamily::KeyboardMouse);
    CHECK(kbView.pauseToggleSuppressed);
    CHECK(!kbView.pauseAndCancelShareBinding);
    CHECK(kbView.promptBarText == "[Esc] Close  |  [Tab] Pause (Suppressed)");
    CHECK(kbView.pauseSettingsFooterText.find("[Esc] Close  |  [Tab] Pause (Suppressed)  |  Apply / Revert (") == 0);
    CHECK(kbView.pauseSettingsFooterText.find("display.cl_fov:") != std::string::npos);

    const ShellHudViewState padView = host.buildOverlayViewState(PromptDeviceFamily::Gamepad);
    CHECK(padView.promptBarText == "[B] Close  |  [Start] Pause (Suppressed)");
    CHECK(padView.pauseSettingsFooterText.find("[B] Close  |  [Start] Pause (Suppressed)  |  Apply / Revert (") == 0);

    const std::string kbOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
    CHECK(kbOverlay.find("PauseMenu | Pause Prompt Hint Test | [Esc] Close  |  [Tab] Pause (Suppressed)") == 0);

    const std::string padOverlay = host.formatOverlaySummary(PromptDeviceFamily::Gamepad);
    CHECK(padOverlay.find("PauseMenu | Pause Prompt Hint Test | [B] Close  |  [Start] Pause (Suppressed)") == 0);

    // When Pause is unbound on keyboard and only bound on gamepad, Auto falls back cleanly.
    binds.bindKey(AppAction::Pause, AppKey::None, false);
    const auto autoHints = buildPauseSettingsPromptHints(binds, false, PromptDeviceFamily::Auto);
    CHECK(autoHints.size() == 2);
    CHECK(autoHints[0].preferredLabel == "Esc");
    CHECK(autoHints[1].preferredLabel == "Start");
}

void testHudStatusAndOverlayPendingDiffAlignment() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_diff_align";
    entry.selection.title = "HUD Diff Alignment";
    entry.selection.zoneFile = "ZoneDiff.zon";
    driver.controller().setCatalog({entry});

    DisplayConfig disp = driver.controller().shell().display();
    disp.width = 1920;
    disp.height = 1080;
    disp.refreshHz = 144;
    disp.mode = DisplayMode::BorderlessFullscreen;
    disp.vsync = false;
    disp.verticalFovDegrees = 70.0f;
    driver.controller().shell().setDisplay(disp);
    driver.syncSettingsFromShell();

    const std::string expectedDisplay = formatDisplaySummaryLine(disp);

    // 1. MainMenu open & dirty settings overlay.
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(85.0f);
    driver.settingsModel().setInvertMouseY(true);
    CHECK(driver.settingsModel().isDirty());

    const ShellHudViewState mainDirty = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(mainDirty.state == AppState::MainMenu);
    CHECK(mainDirty.settingsOpen && mainDirty.settingsDirty);
    CHECK(!mainDirty.settingsDiffSummary.empty());

    const std::string mainStatus = formatShellHudStatusLine(mainDirty);
    const std::string mainOverlay = formatShellHudOverlaySummary(mainDirty);
    CHECK(mainStatus.find(expectedDisplay) != std::string::npos);
    CHECK(mainStatus.find("pending=[" + mainDirty.settingsDiffSummary + "]") != std::string::npos);
    CHECK(mainOverlay.find("pending: " + mainDirty.settingsDiffSummary) != std::string::npos);

    // Revert clears diff text from both formatters.
    driver.revertSettings();
    const ShellHudViewState mainClean = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(mainClean.settingsDiffSummary.empty());
    CHECK(formatShellHudStatusLine(mainClean).find("pending=[") == std::string::npos);
    CHECK(formatShellHudOverlaySummary(mainClean).find("pending:") == std::string::npos);
    driver.controller().closeSettings();

    // 2. PauseMenu open & dirty settings overlay.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();

    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(90.0f);
    const ShellHudViewState pauseDirty = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(pauseDirty.state == AppState::PauseMenu);
    CHECK(pauseDirty.hasActivePause);
    CHECK(pauseDirty.settingsOpen && pauseDirty.settingsDirty);
    CHECK(!pauseDirty.settingsDiffSummary.empty());
    CHECK(pauseDirty.pause.pendingSettingsDiff == pauseDirty.settingsDiffSummary);
    bool foundPendingLine = false;
    for (const auto& line : pauseDirty.pause.summaryLines) {
        if (line == "Pending: " + pauseDirty.settingsDiffSummary) {
            foundPendingLine = true;
            break;
        }
    }
    CHECK(foundPendingLine);

    const std::string pauseStatus = formatShellHudStatusLine(pauseDirty);
    const std::string pauseOverlay = formatShellHudOverlaySummary(pauseDirty);
    CHECK(pauseStatus.find(expectedDisplay) != std::string::npos);
    CHECK(pauseStatus.find("pending=[" + pauseDirty.settingsDiffSummary + "]") != std::string::npos);
    CHECK(pauseOverlay.find("pending: " + pauseDirty.settingsDiffSummary) != std::string::npos);
    CHECK(pauseOverlay.find("PauseMenu | HUD Diff Alignment") == 0);
}

void testWin32HighDpiWheelFlipAndCaptureChanged() {
    using namespace pp::app;

    AppShellWin32Host host;
    const auto makeWheelWParam = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(static_cast<std::uint16_t>(delta)) << 16;
    };

    // Focus window, hold W & D movement keys, and hold Left & Right mouse buttons.
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'D', 0);
    host.dispatchWindowMessage(win32_msg::kLButtonDown, 0, 0);
    host.dispatchWindowMessage(win32_msg::kRButtonDown, 0, 0);
    host.dispatchWindowMessage(win32_msg::kMouseMove, 0, (100 << 16) | 100);
    host.dispatchWindowMessage(win32_msg::kMouseMove, 0, (112 << 16) | 94);

    // High-DPI positive sub-notch accumulation: +40, +40, +60 -> +140 (WheelUp + remainder +20).
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(40), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 40);
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(40), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 80);
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(60), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 20);

    const RawFrameInput afterUp = host.windowPump().accumulator().consumeFrameInput();
    CHECK(afterUp.hasMouse(AppMouseBtn::WheelUp));
    CHECK(!afterUp.hasMouse(AppMouseBtn::WheelDown));
    CHECK(afterUp.hasKey(AppKey::W) && afterUp.hasKey(AppKey::D));
    CHECK(afterUp.hasMouse(AppMouseBtn::Left) && afterUp.hasMouse(AppMouseBtn::Right));

    // Reversing direction resets residual (+20 -> discarded, becomes -50), then -80 triggers WheelDown (-10 left).
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(-50), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == -50);
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(-80), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == -10);

    const RawFrameInput afterDown = host.windowPump().accumulator().consumeFrameInput();
    CHECK(!afterDown.hasMouse(AppMouseBtn::WheelUp));
    CHECK(afterDown.hasMouse(AppMouseBtn::WheelDown));

    // Queue a non-zero mouse delta and negative wheel residual, then fire WM_CAPTURECHANGED.
    host.dispatchWindowMessage(win32_msg::kMouseMove, 0, (125 << 16) | 88);
    host.dispatchWindowMessage(win32_msg::kMouseWheel, makeWheelWParam(-35), 0);
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == -45);

    host.dispatchWindowMessage(win32_msg::kCaptureChanged, 0, 0);
    CHECK(host.windowPump().accumulator().isFocused());
    CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 0);

    const RawFrameInput afterCapture = host.windowPump().accumulator().consumeFrameInput();
    CHECK(afterCapture.focused);
    CHECK(afterCapture.hasKey(AppKey::W) && afterCapture.hasKey(AppKey::D));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Left));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Right));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Middle));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::WheelUp));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::WheelDown));
    CHECK(approxEq(afterCapture.mouseDeltaX, 0.0f, 1e-6));
    CHECK(approxEq(afterCapture.mouseDeltaY, 0.0f, 1e-6));
}

void testHighRefreshClockAlphaMonotonicityAndPauseZeroDrift() {
    using namespace pp::app;

    constexpr double kFixedDt = 1.0 / 60.0;
    const std::array<int, 4> kRates{60, 120, 144, 240};

    for (const int hz : kRates) {
        AppShell shell;
        ClockConfig cfg{};
        cfg.fixedStepSeconds = kFixedDt;
        cfg.maxFrameDtSeconds = 0.1;
        cfg.maxStepsPerFrame = 8;
        shell.clock().setConfig(cfg);

        DisplayConfig disp = shell.display();
        disp.refreshHz = hz;
        shell.setDisplay(disp);

        CHECK(shell.router().selectContract(ContractSelection{"clock_mono", "Clock Mono", "ZoneC.zon"}) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        CHECK(shell.router().state() == AppState::LiveHunt);

        const double frameDt = 1.0 / static_cast<double>(hz);
        double prevAlpha = -1.0;
        std::uint64_t prevTotalSteps = 0;

        for (int frame = 0; frame < hz; ++frame) {
            int stepped = 0;
            RawFrameInput in{};
            in.focused = true;
            const auto rep = shell.advanceFrame(frameDt, in, [&](double, const FrameInputSnapshot&) {
                ++stepped;
            });
            CHECK(rep.interpolationAlpha >= 0.0 && rep.interpolationAlpha < 1.0);
            if (stepped == 0 && frame > 0) {
                CHECK(rep.interpolationAlpha >= prevAlpha - 1e-12);
            }
            prevAlpha = rep.interpolationAlpha;
            CHECK(shell.clock().totalFixedSteps() == prevTotalSteps + static_cast<std::uint64_t>(stepped));
            prevTotalSteps = shell.clock().totalFixedSteps();
        }

        // Verify simTimeSeconds matches totalFixedSteps * fixedStepSeconds with zero drift.
        const double expectedSimTime =
            static_cast<double>(shell.clock().totalFixedSteps()) * kFixedDt;
        CHECK(approxEq(shell.clock().simTimeSeconds(), expectedSimTime, 1e-12));

        // Repeated pause/unpause cycles after partial sub-tick frames discard residual cleanly.
        for (int cycle = 0; cycle < 5; ++cycle) {
            RawFrameInput in{};
            in.focused = true;
            int stepsDuringLive = 0;
            (void)shell.advanceFrame(kFixedDt * 0.45, in, [&](double, const FrameInputSnapshot&) {
                ++stepsDuringLive;
            });
            CHECK(stepsDuringLive == 0);
            CHECK(shell.clock().accumulatorSeconds() > 0.0);

            CHECK(shell.router().requestPause() == TransitionResult::Ok);
            int stepsPaused = 0;
            const auto pauseRep = shell.advanceFrame(0.05, in, [&](double, const FrameInputSnapshot&) {
                ++stepsPaused;
            });
            CHECK(stepsPaused == 0);
            CHECK(approxEq(shell.clock().accumulatorSeconds(), 0.0, 1e-15));
            CHECK(approxEq(pauseRep.interpolationAlpha, 0.0, 1e-15));

            CHECK(shell.router().resume() == TransitionResult::Ok);
            const auto afterResumeSteps = shell.clock().totalFixedSteps();
            // A tiny resume frame (0.45 * fixedDt) must not combine with discarded pre-pause residual.
            int stepsAfterResume = 0;
            (void)shell.advanceFrame(kFixedDt * 0.45, in, [&](double, const FrameInputSnapshot&) {
                ++stepsAfterResume;
            });
            CHECK(stepsAfterResume == 0);
            CHECK(shell.clock().totalFixedSteps() == afterResumeSteps);
        }

        const double finalExpectedSimTime =
            static_cast<double>(shell.clock().totalFixedSteps()) * kFixedDt;
        CHECK(approxEq(shell.clock().simTimeSeconds(), finalExpectedSimTime, 1e-12));
    }
}

void testAudioCueLifecycleOrderingAndMaxHistoryOne() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_lifecycle_order";
    entry.selection.title = "Cue Lifecycle Order";
    entry.selection.zoneFile = "ZoneLifecycle.zon";
    driver.controller().setCatalog({entry});

    // Helper verifying exact cue ID sequence and maxHistory=1 eviction on every step.
    auto checkCuesAndMaxOne = [](ShellAudioCueTracker& fullTracker,
                                 ShellAudioCueTracker& singleTracker,
                                 const ShellSessionDriver& drv,
                                 const ShellSessionStepReport& step,
                                 const std::vector<ShellAudioCueId>& expectedIds) {
        const auto got = fullTracker.collectAndRecord(drv, step);
        const auto gotSingle = singleTracker.collectAndRecord(drv, step);
        CHECK(got.size() == expectedIds.size());
        CHECK(gotSingle.size() == expectedIds.size());
        for (std::size_t i = 0; i < expectedIds.size() && i < got.size(); ++i) {
            CHECK(got[i].id == expectedIds[i]);
            CHECK(gotSingle[i].id == expectedIds[i]);
        }
        if (!expectedIds.empty()) {
            CHECK(singleTracker.history().size() == 1);
            CHECK(singleTracker.history()[0].id == expectedIds.back());
        }
    };

    ShellAudioCueTracker fullTracker;
    fullTracker.setMaxHistory(32);
    fullTracker.reset(driver);

    ShellAudioCueTracker singleTracker;
    singleTracker.setMaxHistory(1);
    singleTracker.reset(driver);
    CHECK(singleTracker.maxHistory() == 1);

    // 1. MainMenu -> SettingsOpened.
    CHECK(driver.openSettings());
    ShellSessionStepReport openStep{};
    openStep.controller.stateAfter = AppState::MainMenu;
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, openStep,
                       {ShellAudioCueId::SettingsOpened});

    // 2. SettingsApplied + SettingsReverted synthetic cues recorded via recordHistory.
    driver.settingsModel().setVerticalFovDegrees(85.0f);
    CHECK(driver.applySettings());
    const std::vector<ShellAudioCueEvent> appliedCue{
        ShellAudioCueTracker::makeSettingsAppliedCue(AppState::MainMenu, "fov=85")};
    fullTracker.recordHistory(appliedCue);
    singleTracker.recordHistory(appliedCue);
    CHECK(singleTracker.history().size() == 1);
    CHECK(singleTracker.history()[0].id == ShellAudioCueId::SettingsApplied);

    driver.settingsModel().setVerticalFovDegrees(70.0f);
    driver.revertSettings();
    const std::vector<ShellAudioCueEvent> revertedCue{
        ShellAudioCueTracker::makeSettingsRevertedCue(AppState::MainMenu, "fov")};
    fullTracker.recordHistory(revertedCue);
    singleTracker.recordHistory(revertedCue);
    CHECK(singleTracker.history().size() == 1);
    CHECK(singleTracker.history()[0].id == ShellAudioCueId::SettingsReverted);

    // 3. SettingsClosed.
    driver.controller().closeSettings();
    ShellSessionStepReport closeStep{};
    closeStep.controller.stateAfter = AppState::MainMenu;
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, closeStep,
                       {ShellAudioCueId::SettingsClosed});

    // 4. MainMenu -> ContractBriefing.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    ShellSessionStepReport briefStep{};
    briefStep.controller.activatedItemId = "select_contract";
    briefStep.controller.stateAfter = driver.controller().shell().router().state();
    CHECK(briefStep.controller.stateAfter == AppState::ContractBriefing);
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, briefStep,
                       {ShellAudioCueId::MenuConfirm, ShellAudioCueId::StateEnterBriefing});

    // 5. ContractBriefing -> Loading.
    CHECK(driver.activateMenuItemId("start_hunt"));
    ShellSessionStepReport loadStartStep{};
    loadStartStep.controller.activatedItemId = "start_hunt";
    loadStartStep.controller.stateAfter = driver.controller().shell().router().state();
    CHECK(loadStartStep.controller.stateAfter == AppState::Loading);
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, loadStartStep,
                       {ShellAudioCueId::MenuConfirm,
                        ShellAudioCueId::StateEnterLoading,
                        ShellAudioCueId::LoadStageAdvanced});

    // 6. Loading -> LiveHunt.
    CHECK(driver.completeLoad());
    ShellSessionStepReport loadDoneStep{};
    loadDoneStep.controller.stateAfter = driver.controller().shell().router().state();
    CHECK(loadDoneStep.controller.stateAfter == AppState::LiveHunt);
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, loadDoneStep,
                       {ShellAudioCueId::StateEnterLiveHunt, ShellAudioCueId::LoadCompleted});

    // 7. LiveHunt -> PauseMenu via Escape.
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    const auto pauseStep = driver.advanceFrame(1.0 / 60.0, pauseIn, noopStep);
    CHECK(pauseStep.controller.stateAfter == AppState::PauseMenu);
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, pauseStep,
                       {ShellAudioCueId::StateEnterPauseMenu});

    // 8. PauseMenu -> restart_hunt -> Loading (HuntRestarted).
    CHECK(driver.activateMenuItemId("restart_hunt"));
    ShellSessionStepReport restartStep{};
    restartStep.controller.activatedItemId = "restart_hunt";
    restartStep.controller.stateAfter = driver.controller().shell().router().state();
    CHECK(restartStep.controller.stateAfter == AppState::Loading);
    checkCuesAndMaxOne(fullTracker, singleTracker, driver, restartStep,
                       {ShellAudioCueId::MenuConfirm,
                        ShellAudioCueId::StateEnterLoading,
                        ShellAudioCueId::HuntRestarted,
                        ShellAudioCueId::LoadStageAdvanced});

    // Verify full ordered cue history string contains the expected sequence in order.
    const std::string hist = formatShellAudioCueHistory(fullTracker.history(), false);
    const char* orderedTokens[] = {
        "SettingsOpened",
        "SettingsApplied",
        "SettingsReverted",
        "SettingsClosed",
        "StateEnterBriefing",
        "StateEnterLoading",
        "StateEnterLiveHunt",
        "LoadCompleted",
        "StateEnterPauseMenu",
        "HuntRestarted",
    };
    std::size_t cursor = 0;
    for (const char* tok : orderedTokens) {
        const std::size_t pos = hist.find(tok, cursor);
        CHECK(pos != std::string::npos);
        if (pos != std::string::npos) {
            cursor = pos + std::strlen(tok);
        }
    }

    // singleTracker still holds only the final cue and clears cleanly.
    CHECK(singleTracker.history().size() == 1);
    CHECK(singleTracker.history()[0].id == ShellAudioCueId::LoadStageAdvanced);
    singleTracker.clearHistory();
    CHECK(singleTracker.history().empty());
}

void testWin32DirtyPauseOverlayDpiDisplayMinimizeConsistency() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    AppShellWin32Host host;
    const char* argv[] = {
        "app_shell", "--width=1280", "--height=720", "--refresh=120", "--no-vsync"};
    CHECK(host.startup(5, argv).ok);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "pause_dirty_dpi";
    entry.selection.title = "Pause Dirty DPI";
    entry.selection.zoneFile = "ZoneDpi.zon";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);

    // Open PauseMenu settings overlay and dirty vertical FOV (without applying yet).
    CHECK(host.driver().openSettings());
    host.driver().settingsModel().setVerticalFovDegrees(88.0f);
    CHECK(host.driver().settingsModel().isDirty());
    const std::string expectedDiff = host.driver().settingsModel().diffSummaryLine();
    CHECK(!expectedDiff.empty());

    // Deliver WM_DPICHANGED + WM_DISPLAYCHANGE + WM_SIZE(minimized) while PauseMenu settings are dirty.
    const std::uintptr_t wParamDpi144 = (static_cast<std::uintptr_t>(144) << 16) | 144u;
    const std::intptr_t lParam2560x1440 = (static_cast<std::intptr_t>(1440) << 16) | 2560;
    const std::intptr_t lParam1600x900 = (static_cast<std::intptr_t>(900) << 16) | 1600;

    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, wParamDpi144, 0);
    host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, lParam2560x1440);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);

    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));
    CHECK(host.isMinimized());
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    const auto minRep = host.stepFrame(1.0 / 120.0, 0.003, noopStep);
    CHECK(minRep.dpiChanged);
    CHECK(minRep.displayChanged);
    CHECK(!minRep.displayResized);
    CHECK(host.isMinimized());

    const std::string minDispSummary =
        formatDisplaySummaryLine(host.driver().controller().shell().display());
    const std::string minDiag = host.formatFrameDiagnostics(minRep);
    CHECK(minDiag.find(minDispSummary) != std::string::npos);
    CHECK(minDiag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
    CHECK(minDiag.find("displayChanged=1(2560x1440)") != std::string::npos);

    const auto minView = host.buildOverlayViewState(PromptDeviceFamily::KeyboardMouse);
    CHECK(minView.settingsOpen);
    CHECK(minView.settingsDirty);
    CHECK(minView.settingsDiffSummary == expectedDiff);
    CHECK(minView.pause.pendingSettingsDiff == expectedDiff);
    const std::string minOverlay = host.formatOverlaySummary(PromptDeviceFamily::KeyboardMouse);
    CHECK(minOverlay.find(expectedDiff) != std::string::npos);

    // Restore window to 1600x900: display summary updates canonically while dirty diff persists.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1600x900);
    CHECK(!host.isMinimized());
    const auto restoreRep = host.stepFrame(1.0 / 120.0, 0.003, noopStep);
    CHECK(restoreRep.displayResized);
    CHECK(restoreRep.prevClientWidth == 1280 && restoreRep.prevClientHeight == 720);
    CHECK(restoreRep.clientWidth == 1600 && restoreRep.clientHeight == 900);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));
    CHECK(host.driver().settingsModel().isDirty());

    const std::string restoreDispSummary =
        formatDisplaySummaryLine(host.driver().controller().shell().display());
    CHECK(restoreDispSummary.find("res=1600x900@120Hz") != std::string::npos);
    const std::string restoreDiag = host.formatFrameDiagnostics(restoreRep);
    CHECK(restoreDiag.find(restoreDispSummary) != std::string::npos);
    CHECK(restoreDiag.find("resized=1600x900(from 1280x720)") != std::string::npos);
    const auto restoreView = host.buildOverlayViewState(PromptDeviceFamily::KeyboardMouse);
    CHECK(restoreView.settingsDirty);
    CHECK(restoreView.settingsDiffSummary == expectedDiff);
}

void testSettingsPresetsResetDefaultsAndIniRoundTrip() {
    using namespace pp::app;

    const ShellSettingsPreset presets[] = {
        ShellSettingsPreset::HighRefreshCompetitive,
        ShellSettingsPreset::ControllerCouch,
    };

    for (ShellSettingsPreset preset : presets) {
        // Seed base shell with an intentionally shared binding (Pause == Cancel == Escape)
        // and an unbound secondary action (ToggleRadar = None).
        AppShell baseShell;
        auto seeded = baseShell.controls().bindings().all();
        const auto pauseIdx = static_cast<std::size_t>(AppAction::Pause);
        const auto cancelIdx = static_cast<std::size_t>(AppAction::Cancel);
        const auto radarIdx = static_cast<std::size_t>(AppAction::ToggleRadar);
        seeded[pauseIdx] = ActionBinding{AppAction::Pause, AppKey::Escape, AppKey::None, AppMouseBtn::None, AppPadBtn::Start};
        seeded[cancelIdx] = ActionBinding{AppAction::Cancel, AppKey::Escape, AppKey::None, AppMouseBtn::None, AppPadBtn::East};
        seeded[radarIdx] = ActionBinding{AppAction::ToggleRadar, AppKey::None, AppKey::None, AppMouseBtn::None, AppPadBtn::None};
        baseShell.controls().bindings().setAll(seeded);

        SettingsMenuModel model;
        model.syncFromShell(baseShell);
        CHECK(!model.isDirty());

        // Apply preset -> verify non-empty diff matching buildShellSettingsPreset()
        // and verify shared/unbound action slots were not mutated.
        applySettingsPreset(model, preset);
        CHECK(model.isDirty());
        const AppSettings expectedTarget = buildShellSettingsPreset(preset, model.committed());
        const auto diffAfterPreset = collectSettingsDiff(model);
        SettingsMenuModel expectedModel;
        AppShell expectedShell;
        applySettings(expectedShell, model.committed());
        expectedModel.syncFromShell(expectedShell);
        expectedModel.setDisplayMode(expectedTarget.display.mode);
        expectedModel.setResolution(expectedTarget.display.width, expectedTarget.display.height);
        expectedModel.setRefreshHz(expectedTarget.display.refreshHz);
        expectedModel.setVsync(expectedTarget.display.vsync);
        expectedModel.setVerticalFovDegrees(expectedTarget.display.verticalFovDegrees);
        expectedModel.setMouseSensitivity(expectedTarget.sensitivity.mouseYawDegPerCount,
                                          expectedTarget.sensitivity.mousePitchDegPerCount);
        expectedModel.setScopeZoomSensitivityMultiplier(
            expectedTarget.sensitivity.scopeZoomSensMultiplier);
        expectedModel.setDeadzones(expectedTarget.sensitivity.moveDeadzone,
                                   expectedTarget.sensitivity.lookDeadzone);
        expectedModel.setToggleCrouch(expectedTarget.sensitivity.toggleCrouch);
        expectedModel.setToggleSprint(expectedTarget.sensitivity.toggleSprint);
        expectedModel.setAutoReload(expectedTarget.sensitivity.autoReload);
        const auto expectedDiff = collectSettingsDiff(expectedModel);
        CHECK(!diffAfterPreset.empty());
        CHECK(diffAfterPreset.size() == expectedDiff.size());
        for (std::size_t i = 0; i < diffAfterPreset.size() && i < expectedDiff.size(); ++i) {
            CHECK(diffAfterPreset[i].key == expectedDiff[i].key);
            CHECK(diffAfterPreset[i].fromValue == expectedDiff[i].fromValue);
            CHECK(diffAfterPreset[i].toValue == expectedDiff[i].toValue);
        }

        const auto& presetBindings = model.working().bindings;
        CHECK(presetBindings[pauseIdx].primaryKey == AppKey::Escape);
        CHECK(presetBindings[cancelIdx].primaryKey == AppKey::Escape);
        CHECK(presetBindings[pauseIdx].pad == AppPadBtn::Start);
        CHECK(presetBindings[cancelIdx].pad == AppPadBtn::East);
        CHECK(presetBindings[radarIdx].primaryKey == AppKey::None);
        CHECK(presetBindings[radarIdx].secondaryKey == AppKey::None);
        CHECK(presetBindings[radarIdx].mouse == AppMouseBtn::None);
        CHECK(presetBindings[radarIdx].pad == AppPadBtn::None);

        // Apply to shell and INI round-trip into a fresh shell & model.
        CHECK(model.apply(baseShell));
        CHECK(!model.isDirty());
        const std::string iniText = serializeAppSettings(captureSettings(baseShell));
        AppSettings parsed{};
        const auto parseRes = parseAppSettings(iniText, parsed);
        CHECK(parseRes.ok);

        AppShell reloadedShell;
        applySettings(reloadedShell, parsed);
        SettingsMenuModel compareModel;
        compareModel.syncFromShell(baseShell);
        SettingsMenuModel reloadedVerifyModel;
        reloadedVerifyModel.syncFromShell(reloadedShell);
        CHECK(collectSettingsDiff(compareModel).empty());
        CHECK(serializeAppSettings(captureSettings(baseShell)) ==
              serializeAppSettings(captureSettings(reloadedShell)));

        // Reset working copy to factory defaults -> diff matches AppSettings{} exactly.
        SettingsMenuModel reloadedModel;
        reloadedModel.syncFromShell(reloadedShell);
        reloadedModel.resetWorkingToDefaults();
        CHECK(reloadedModel.isDirty());
        const AppSettings factoryDefaults = sanitizeAppSettings(AppSettings{});
        const auto resetDiff = collectSettingsDiff(reloadedModel);
        CHECK(!resetDiff.empty());
        CHECK(reloadedModel.working().display.refreshHz == factoryDefaults.display.refreshHz);
        CHECK(reloadedModel.working().display.mode == factoryDefaults.display.mode);
        CHECK(reloadedModel.working().display.vsync == factoryDefaults.display.vsync);
        CHECK(approxEq(reloadedModel.working().display.verticalFovDegrees,
                       factoryDefaults.display.verticalFovDegrees, 1e-5f));

        // Confirm default reset restores ToggleRadar back to its default key binding.
        CHECK(reloadedModel.working().bindings[radarIdx].primaryKey ==
              factoryDefaults.bindings[radarIdx].primaryKey);
    }
}

void testPauseSettingsFooterDeviceSwitchDistinctBindings() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "footer_dev_switch";
    entry.selection.title = "Footer Device Switch";
    entry.selection.zoneFile = "ZoneFooter.zon";
    driver.controller().setCatalog({entry});

    // Rebind Pause (M / Start) and Cancel (Escape / East) to distinct slots.
    auto bindings = driver.controller().shell().controls().bindings().all();
    bindings[static_cast<std::size_t>(AppAction::Pause)] =
        ActionBinding{AppAction::Pause, AppKey::M, AppKey::None, AppMouseBtn::None, AppPadBtn::Start};
    bindings[static_cast<std::size_t>(AppAction::Cancel)] =
        ActionBinding{AppAction::Cancel, AppKey::Escape, AppKey::None, AppMouseBtn::None, AppPadBtn::East};
    driver.controller().shell().controls().bindings().setAll(bindings);
    driver.syncSettingsFromShell();

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    CHECK(driver.shouldSuppressPauseToggle());
    CHECK(!driver.pauseAndCancelShareBinding());

    // Clean state: exact parity for both device families.
    const auto cleanKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto cleanPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(cleanKb.pauseSettingsFooterText == "[Esc] Close  |  [M] Pause (Suppressed)");
    CHECK(cleanPad.pauseSettingsFooterText == "[B] Close  |  [Start] Pause (Suppressed)");
    CHECK(cleanKb.pauseSettingsFooterText == formatPauseSettingsFooter(cleanKb));
    CHECK(cleanPad.pauseSettingsFooterText == formatPauseSettingsFooter(cleanPad));
    CHECK(cleanKb.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
    CHECK(cleanPad.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

    // Dirty state: switch between KeyboardMouse and Gamepad while edits are unsaved.
    driver.settingsModel().setVerticalFovDegrees(86.0f);
    CHECK(driver.settingsModel().isDirty());
    const std::string expectedDiff = driver.settingsModel().diffSummaryLine();
    CHECK(!expectedDiff.empty());

    const auto dirtyKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto dirtyPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    const std::string expectedKb =
        "[Esc] Close  |  [M] Pause (Suppressed)  |  Apply / Revert (" + expectedDiff + ")";
    const std::string expectedPad =
        "[B] Close  |  [Start] Pause (Suppressed)  |  Apply / Revert (" + expectedDiff + ")";
    CHECK(dirtyKb.pauseSettingsFooterText == expectedKb);
    CHECK(dirtyPad.pauseSettingsFooterText == expectedPad);
    CHECK(dirtyKb.pauseSettingsFooterText == formatPauseSettingsFooter(dirtyKb));
    CHECK(dirtyPad.pauseSettingsFooterText == formatPauseSettingsFooter(dirtyPad));
    CHECK(dirtyKb.pause.pendingSettingsDiff == expectedDiff);
    CHECK(dirtyPad.pause.pendingSettingsDiff == expectedDiff);

    // Custom separator parity.
    CHECK(formatPauseSettingsFooter(dirtyKb, " / ") ==
          "[Esc] Close / [M] Pause (Suppressed) / Apply / Revert (" + expectedDiff + ")");
    CHECK(formatPauseSettingsFooter(dirtyPad, " / ") ==
          "[B] Close / [Start] Pause (Suppressed) / Apply / Revert (" + expectedDiff + ")");

    // Revert restores clean footer text across both device families.
    driver.revertSettings();
    CHECK(!driver.settingsModel().isDirty());
    CHECK(buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse).pauseSettingsFooterText ==
          "[Esc] Close  |  [M] Pause (Suppressed)");
    CHECK(buildShellHudViewState(driver, PromptDeviceFamily::Gamepad).pauseSettingsFooterText ==
          "[B] Close  |  [Start] Pause (Suppressed)");
}

void testWin32FocusLossCaptureChangedDuringLiveHunt() {
    using namespace pp::app;

    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--refresh=120", "--no-vsync"};
    CHECK(host.startup(3, argv).ok);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "focus_capture_hunt";
    entry.selection.title = "Focus Capture Hunt";
    entry.selection.zoneFile = "ZoneFocus.zon";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

    // Start firing/aiming with a partial high-DPI wheel delta (+60 < 120).
    const std::uintptr_t wheelPlus60 =
        static_cast<std::uintptr_t>(static_cast<std::uint16_t>(60)) << 16;
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    host.dispatchWindowMessage(win32_msg::kLButtonDown, 0, 0);
    host.dispatchWindowMessage(win32_msg::kRButtonDown, 0, 0);
    host.dispatchWindowMessage(win32_msg::kMouseWheel, wheelPlus60, 0);
    CHECK(host.windowPump().isFocused());

    // Focus loss followed by WM_CAPTURECHANGED clears all buttons & wheel remainder.
    const auto focusLossBefore = host.driver().controller().shell().diagnostics().focusLossEvents;
    host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
    host.dispatchWindowMessage(win32_msg::kCaptureChanged, 0, 0);
    CHECK(!host.windowPump().isFocused());

    int fixedSteps = 0;
    FrameInputSnapshot lastSnap{};
    auto captureStep = [&](double, const FrameInputSnapshot& snap) {
        ++fixedSteps;
        lastSnap = snap;
    };
    const auto lossRep = host.stepFrame(1.0 / 120.0, 0.002, captureStep);
    CHECK(lossRep.session.controller.stateAfter == AppState::LiveHunt);
    CHECK(host.driver().controller().shell().diagnostics().focusLossEvents == focusLossBefore + 1);
    CHECK(lossRep.session.controller.frame.inputReleased);
    CHECK(lossRep.session.controller.frame.input.released);
    CHECK(!lossRep.session.controller.frame.input.primaryFire);
    CHECK(!lossRep.session.controller.frame.input.secondaryAim);
    CHECK(lossRep.session.controller.frame.stepsExecuted == 0);
    CHECK(fixedSteps == 0);
    CHECK(!lastSnap.primaryFire);
    CHECK(!lastSnap.secondaryAim);

    // Regain focus: ensure no sticky buttons and no carried-over +60 wheel remainder.
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    CHECK(host.windowPump().isFocused());
    host.dispatchWindowMessage(win32_msg::kMouseWheel, wheelPlus60, 0);
    const RawFrameInput firstAfterRefocus = host.windowPump().consumeFrameInput();
    CHECK(firstAfterRefocus.focused);
    CHECK(!firstAfterRefocus.hasMouse(AppMouseBtn::Left));
    CHECK(!firstAfterRefocus.hasMouse(AppMouseBtn::Right));
    CHECK(!firstAfterRefocus.hasMouse(AppMouseBtn::WheelUp)); // Would be true if old +60 had persisted.
    CHECK(!firstAfterRefocus.hasMouse(AppMouseBtn::WheelDown));

    // Second +60 now completes a single full notch (WheelUp).
    host.dispatchWindowMessage(win32_msg::kMouseWheel, wheelPlus60, 0);
    const RawFrameInput secondAfterRefocus = host.windowPump().consumeFrameInput();
    CHECK(secondAfterRefocus.hasMouse(AppMouseBtn::WheelUp));
}

void testShellHostPresetCliOverridesAndFrameLimiter() {
    using namespace pp::app;

    // 1. high_refresh_competitive overridden by --fps-cap=165.
    {
        ShellHostSession session;
        const char* argv[] = {"app_shell", "--preset=high_refresh_competitive", "--fps-cap=165"};
        const auto res = initializeShellHost(session, 3, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(res.effectivePresetName == "high_refresh_competitive");
        CHECK(res.effectiveFpsCap == 165);
        CHECK(!session.controller.shell().display().vsync);
        CHECK(session.controller.shell().display().refreshHz == 240);
        CHECK(session.frameLimiter.isActive());
        CHECK(approxEq(session.frameLimiter.targetFrameSeconds(), 1.0 / 165.0, 1e-6));
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("vsync=off") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=165") != std::string::npos);
    }

    // 2. high_refresh_competitive overridden by --vsync.
    {
        ShellHostSession session;
        const char* argv[] = {"app_shell", "--preset=high_refresh_competitive", "--vsync"};
        const auto res = initializeShellHost(session, 3, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(session.controller.shell().display().vsync);
        CHECK(!session.frameLimiter.isActive());
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("vsync=on") != std::string::npos);
    }

    // 3. controller_couch default (60 Hz, vsync=on).
    {
        ShellHostSession session;
        const char* argv[] = {"app_shell", "--preset=controller_couch"};
        const auto res = initializeShellHost(session, 2, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(session.controller.shell().display().vsync);
        CHECK(session.controller.shell().display().refreshHz == 60);
        CHECK(!session.frameLimiter.isActive());
        CHECK(res.effectiveFpsCap == 0);
        CHECK(res.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(res.startupSummary.find("vsync=on") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=0") != std::string::npos);
    }

    // 4. controller_couch overridden by --no-vsync --fps-cap=120.
    {
        ShellHostSession session;
        const char* argv[] = {"app_shell", "--preset=controller_couch", "--no-vsync", "--fps-cap=120"};
        const auto res = initializeShellHost(session, 4, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(res.effectiveFpsCap == 120);
        CHECK(!session.controller.shell().display().vsync);
        CHECK(session.controller.shell().display().refreshHz == 60);
        CHECK(session.frameLimiter.isActive());
        CHECK(approxEq(session.frameLimiter.targetFrameSeconds(), 1.0 / 120.0, 1e-6));
        CHECK(res.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(res.startupSummary.find("vsync=off") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=120") != std::string::npos);
    }
}

void testShellControllerMouseHoverOverrideWithEdges() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Empty catalog: hovering disabled index 0 ("select_contract") must not steal focus.
    {
        ShellController ctrl;
        CHECK(ctrl.shell().router().state() == AppState::MainMenu);
        CHECK(ctrl.menu().itemCount() >= 3);
        CHECK(!ctrl.menu().items()[0].enabled);
        const int beforeIdx = ctrl.menu().selectedIndex();
        CHECK(beforeIdx == 1);
        RawFrameInput raw{};
        raw.focused = true;
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, raw, noop, 1.0f, 1.0f, 0, true);
        CHECK(rep.stateAfter == AppState::MainMenu);
        CHECK(rep.activatedItemId.empty());
        CHECK(ctrl.menu().selectedIndex() == beforeIdx);
    }

    ContractCatalogEntry entry{};
    entry.selection.contractId = "hover_override_hunt";
    entry.selection.title = "Hover Override Hunt";
    entry.selection.zoneFile = "ZoneHover.zon";

    // MainMenu: hover index 1 ("settings") + Down edge moves focus from 1 -> 2 ("exit").
    {
        ShellController ctrl;
        ctrl.setCatalog({entry});
        CHECK(ctrl.menu().selectedIndex() == 0);

        RawFrameInput down{};
        down.focused = true;
        down.setKey(AppKey::Down, true);
        const auto rep1 = ctrl.advanceFrame(1.0 / 60.0, down, noop, 1.0f, 1.0f, 1, false);
        CHECK(rep1.stateAfter == AppState::MainMenu);
        CHECK(rep1.activatedItemId.empty());
        CHECK(ctrl.menu().selectedIndex() == 2);

        // Hover index 0 ("select_contract") + confirmClick while holding Down activates item 0
        // immediately and transitions to ContractBriefing without moving to index 1.
        RawFrameInput release{};
        release.focused = true;
        (void)ctrl.advanceFrame(1.0 / 60.0, release, noop);
        const auto rep2 = ctrl.advanceFrame(1.0 / 60.0, down, noop, 1.0f, 1.0f, 0, true);
        CHECK(rep2.stateChanged);
        CHECK(rep2.stateAfter == AppState::ContractBriefing);
        CHECK(rep2.activatedItemId == "select_contract");
    }

    // ContractBriefing: hover index 1 ("back") + Confirm (Enter) activates "back" -> MainMenu.
    {
        ShellController ctrl;
        ctrl.setCatalog({entry});
        CHECK(ctrl.selectCatalogContractByIndex(0));
        CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
        CHECK(ctrl.menu().selectedIndex() == 0);

        RawFrameInput confirm{};
        confirm.focused = true;
        confirm.setKey(AppKey::Enter, true);
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, confirm, noop, 1.0f, 1.0f, 1, false);
        CHECK(rep.stateChanged);
        CHECK(rep.stateAfter == AppState::MainMenu);
        CHECK(rep.activatedItemId == "back");
    }

    // ContractBriefing: Cancel (Escape) takes precedence over hover + confirmClick.
    {
        ShellController ctrl;
        ctrl.setCatalog({entry});
        CHECK(ctrl.selectCatalogContractByIndex(0));
        CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);

        RawFrameInput cancel{};
        cancel.focused = true;
        cancel.setKey(AppKey::Escape, true);
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, cancel, noop, 1.0f, 1.0f, 0, true);
        CHECK(rep.cancelled);
        CHECK(rep.stateChanged);
        CHECK(rep.stateAfter == AppState::MainMenu);
        CHECK(rep.activatedItemId.empty());
    }
}

void testFieldSessionBridgeReleasedGatesWeaponDuring240HzPause() {
    using namespace pp::app;

    // 1. Direct toFieldWeaponInput gating on released & focused.
    {
        FrameInputSnapshot active{};
        active.primaryFire = true;
        active.secondaryAim = true;
        active.reloadPressed = true;
        active.released = false;

        const pp::FieldWeaponInput ok = toFieldWeaponInput(active, true, 0.75f);
        CHECK(ok.fireHeld);
        CHECK(ok.aimHeld);
        CHECK(ok.reloadHeld);
        CHECK(approxEq(ok.zoomDelta, 0.75f));
        CHECK(ok.focused);

        const pp::FieldWeaponInput unfocused = toFieldWeaponInput(active, false, 0.75f);
        CHECK(!unfocused.fireHeld);
        CHECK(!unfocused.aimHeld);
        CHECK(!unfocused.reloadHeld);
        CHECK(approxEq(unfocused.zoomDelta, 0.0f));
        CHECK(!unfocused.focused);

        FrameInputSnapshot releasedSnap = active;
        releasedSnap.released = true;
        const pp::FieldWeaponInput rel = toFieldWeaponInput(releasedSnap, true, 0.75f);
        CHECK(!rel.fireHeld);
        CHECK(!rel.aimHeld);
        CHECK(!rel.reloadHeld);
        CHECK(approxEq(rel.zoomDelta, 0.0f));
        CHECK(!rel.focused);
    }

    // 2. Multi-step 240 Hz frame transitioning into PauseMenu gates trigger/zoomDelta/focused.
    {
        AppShell shell;
        ClockConfig clk{};
        clk.fixedStepSeconds = 1.0 / 240.0;
        clk.maxFrameDtSeconds = 0.05;
        clk.maxStepsPerFrame = 8;
        shell.clock().setConfig(clk);

        ContractSelection c{};
        c.contractId = "bridge_240hz_pause";
        c.title = "Bridge 240Hz Pause";
        c.zoneFile = "Zone240.zon";
        CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        CHECK(shell.router().consumeInputRelease());

        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = "bridge_240hz_pause";
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 500;
        sCfg.mission.objectives.push_back(obj);
        pp::FieldSession session(sCfg);
        CHECK(session.isValid());

        pp::GroundWalkState walkState{};
        pp::GroundWalkConfig walkCfg{};
        auto flatGround = [](float, float) {
            pp::GroundSample gs{};
            gs.valid = true;
            gs.groundY = 0.0f;
            gs.hasNormal = true;
            gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
            return gs;
        };

        // Frame 1: 4 fixed steps at 240 Hz (1/60s dt) while active and firing/aiming/reloading.
        RawFrameInput activeIn{};
        activeIn.focused = true;
        activeIn.setMouse(AppMouseBtn::Left, true);
        activeIn.setMouse(AppMouseBtn::Right, true);
        activeIn.setKey(AppKey::R, true);
        const auto activeRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, activeIn, flatGround, walkCfg, false, false, 0.5f);
        CHECK(activeRes.frame.state == AppState::LiveHunt);
        CHECK(activeRes.frame.stepsExecuted == 4);
        CHECK(activeRes.steppedSessionThisFrame);
        CHECK(!activeRes.frame.inputReleased);
        CHECK(!activeRes.frame.input.released);

        // Frame 2: press Pause (Escape) on the next 4-step 240 Hz frame while still holding fire/aim/reload.
        RawFrameInput pauseIn = activeIn;
        pauseIn.setKey(AppKey::Escape, true);
        const auto pauseRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, pauseIn, flatGround, walkCfg, false, false, 0.5f);
        CHECK(pauseRes.frame.state == AppState::PauseMenu);
        CHECK(pauseRes.frame.inputReleased);
        CHECK(pauseRes.frame.input.released);
        CHECK(pauseRes.frame.stepsExecuted == 0);
        CHECK(!pauseRes.walkedThisFrame);
        CHECK(!pauseRes.steppedSessionThisFrame);

        const pp::FieldWeaponInput gated = toFieldWeaponInput(pauseRes.frame.input, pauseIn.focused, 0.5f);
        CHECK(!gated.fireHeld);
        CHECK(!gated.aimHeld);
        CHECK(!gated.reloadHeld);
        CHECK(approxEq(gated.zoomDelta, 0.0f));
        CHECK(!gated.focused);
    }
}

void testWin32CloseAndDestroyMidLoadingWithAudioCuesAndPersist() {
    using namespace pp::app;

    auto runCase = [](std::uint32_t exitMsg, const char* iniName, float customFov) {
        const auto tmpIni = std::filesystem::temp_directory_path() / iniName;
        std::error_code ec;
        std::filesystem::remove(tmpIni, ec);
        const std::string iniArg = tmpIni.string();

        AppShellWin32Host host;
        const char* argv[] = {"app_shell", "--refresh=120", "--no-vsync", "--settings", iniArg.c_str()};
        const auto start = host.startup(5, argv);
        CHECK(start.ok && !start.exitEarly);

        DisplayConfig cfg = host.driver().controller().shell().display();
        cfg.verticalFovDegrees = customFov;
        host.driver().controller().shell().setDisplay(cfg);
        host.driver().syncSettingsFromShell();

        ContractCatalogEntry entry{};
        entry.selection.contractId = "exit_mid_loading";
        entry.selection.title = "Exit Mid Loading";
        entry.selection.zoneFile = "ZoneExit.zon";
        host.driver().controller().setCatalog({entry});

        ShellAudioCueTracker tracker;
        tracker.setMaxHistory(32);
        tracker.reset(host.driver());

        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().controller().shell().router().state() == AppState::Loading);

        auto noop = [](double, const FrameInputSnapshot&) {};
        const auto loadRep = host.stepFrame(1.0 / 120.0, 0.002, noop);
        tracker.collectAndRecord(host.driver(), loadRep.session);
        CHECK(host.driver().loader().stage() != LoadStage::Idle);

        // Dispatch WM_CLOSE or WM_DESTROY mid-Loading.
        const auto msgRes = host.dispatchWindowMessage(exitMsg, 0, 0);
        CHECK(msgRes.handled);
        CHECK(host.shouldQuit());
        CHECK(host.driver().controller().shell().router().state() == AppState::Exiting);

        const auto exitRep = host.stepFrame(1.0 / 120.0, 0.002, noop);
        CHECK(exitRep.shouldQuit);
        tracker.collectAndRecord(host.driver(), exitRep.session);

        bool sawLoadingCue = false;
        bool sawExitingCue = false;
        for (const auto& ev : tracker.history()) {
            if (ev.id == ShellAudioCueId::StateEnterLoading) {
                sawLoadingCue = true;
            } else if (ev.id == ShellAudioCueId::StateEnterExiting) {
                sawExitingCue = true;
            }
        }
        CHECK(sawLoadingCue);
        CHECK(sawExitingCue);

        // shutdown(true) persists settings cleanly.
        CHECK(host.shutdown(true));
        CHECK(host.lastShutdownSummary().find("shutdown settings=saved ") == 0);

        AppSettings loaded{};
        const auto loadRes = loadAppSettingsFile(tmpIni, loaded);
        CHECK(loadRes.ok);
        CHECK(approxEq(loaded.display.verticalFovDegrees, customFov));

        std::filesystem::remove(tmpIni, ec);
    };

    runCase(win32_window_msg::kClose, "pp_app_shell_close_mid_load.ini", 81.5f);
    runCase(win32_window_msg::kDestroy, "pp_app_shell_destroy_mid_load.ini", 87.0f);
}

void testPauseAndTrophyHoverOverrideWithEdgesAndDisabledSkip() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};

    ContractCatalogEntry entry{};
    entry.selection.contractId = "pause_trophy_hover";
    entry.selection.title = "Pause Trophy Hover";
    entry.selection.zoneFile = "ZoneHover2.zon";

    auto enterPause = [&](ShellController& ctrl) {
        ctrl.setCatalog({entry});
        CHECK(ctrl.selectCatalogContractByIndex(0));
        CHECK(ctrl.activateMenuItemId("start_hunt"));
        CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
        CHECK(ctrl.shell().router().requestPause() == TransitionResult::Ok);
        ctrl.syncAfterExternalTransition();
        CHECK(ctrl.shell().router().state() == AppState::PauseMenu);
    };

    auto enterTrophy = [&](ShellController& ctrl) {
        ctrl.setCatalog({entry});
        CHECK(ctrl.selectCatalogContractByIndex(0));
        CHECK(ctrl.activateMenuItemId("start_hunt"));
        CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
        pp::HuntSummary summary{};
        summary.status = pp::MissionStatus::Succeeded;
        summary.elapsedSeconds = 25.0;
        CHECK(ctrl.shell().router().completeHunt(summary) == TransitionResult::Ok);
        ctrl.syncAfterExternalTransition();
        CHECK(ctrl.shell().router().state() == AppState::TrophySummary);
    };

    // PauseMenu: disabled item ("restart", index 1) rejects hover and is skipped by Down/Up.
    {
        ShellController ctrl;
        enterPause(ctrl);
        CHECK(ctrl.menu().itemCount() == 4);
        CHECK(ctrl.menu().items()[1].id == "restart");
        CHECK(ctrl.menu().setItemEnabled(1, false));
        CHECK(ctrl.menu().selectedIndex() == 0);

        RawFrameInput neutral{};
        neutral.focused = true;
        const auto hoverDisabled = ctrl.advanceFrame(1.0 / 60.0, neutral, noop, 1.0f, 1.0f, 1, true);
        CHECK(hoverDisabled.stateAfter == AppState::PauseMenu);
        CHECK(hoverDisabled.activatedItemId.empty());
        CHECK(ctrl.menu().selectedIndex() == 0);

        // Down from 0 skips disabled 1 -> lands on 2 ("main_menu").
        RawFrameInput down{};
        down.focused = true;
        down.setKey(AppKey::Down, true);
        (void)ctrl.advanceFrame(1.0 / 60.0, down, noop);
        CHECK(ctrl.menu().selectedIndex() == 2);

        // Release edge, then Up from 2 skips disabled 1 -> lands back on 0 ("resume").
        (void)ctrl.advanceFrame(1.0 / 60.0, neutral, noop);
        RawFrameInput up{};
        up.focused = true;
        up.setKey(AppKey::Up, true);
        (void)ctrl.advanceFrame(1.0 / 60.0, up, noop);
        CHECK(ctrl.menu().selectedIndex() == 0);

        // Hover index 2 ("main_menu") + Down moves to index 3 ("exit").
        (void)ctrl.advanceFrame(1.0 / 60.0, neutral, noop);
        const auto hoverAndDown = ctrl.advanceFrame(1.0 / 60.0, down, noop, 1.0f, 1.0f, 2, false);
        CHECK(hoverAndDown.stateAfter == AppState::PauseMenu);
        CHECK(ctrl.menu().selectedIndex() == 3);

        // Hover index 0 ("resume") + confirmClick while holding Down activates "resume" -> LiveHunt.
        (void)ctrl.advanceFrame(1.0 / 60.0, neutral, noop);
        const auto hoverClick = ctrl.advanceFrame(1.0 / 60.0, down, noop, 1.0f, 1.0f, 0, true);
        CHECK(hoverClick.stateChanged);
        CHECK(hoverClick.stateAfter == AppState::LiveHunt);
        CHECK(hoverClick.activatedItemId == "resume");
    }

    // PauseMenu: Pause/Escape unpauses in AppShell before MenuNav runs, overriding hover + confirmClick on "exit" (index 3).
    {
        ShellController ctrl;
        enterPause(ctrl);
        RawFrameInput cancel{};
        cancel.focused = true;
        cancel.setKey(AppKey::Escape, true);
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, cancel, noop, 1.0f, 1.0f, 3, true);
        CHECK(!rep.cancelled);
        CHECK(rep.stateChanged);
        CHECK(rep.stateAfter == AppState::LiveHunt);
        CHECK(rep.activatedItemId.empty());
    }

    // TrophySummary: disabled item ("briefing", index 1) rejects hover and is skipped.
    {
        ShellController ctrl;
        enterTrophy(ctrl);
        CHECK(ctrl.menu().itemCount() == 3);
        CHECK(ctrl.menu().items()[1].id == "briefing");
        CHECK(ctrl.menu().setItemEnabled(1, false));
        CHECK(ctrl.menu().selectedIndex() == 0);

        RawFrameInput neutral{};
        neutral.focused = true;
        const auto hoverDisabled = ctrl.advanceFrame(1.0 / 60.0, neutral, noop, 1.0f, 1.0f, 1, true);
        CHECK(hoverDisabled.stateAfter == AppState::TrophySummary);
        CHECK(hoverDisabled.activatedItemId.empty());
        CHECK(ctrl.menu().selectedIndex() == 0);

        // Hover index 0 ("replay") + Confirm (Enter) activates "replay" -> Loading.
        RawFrameInput confirm{};
        confirm.focused = true;
        confirm.setKey(AppKey::Enter, true);
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, confirm, noop, 1.0f, 1.0f, 0, false);
        CHECK(rep.stateChanged);
        CHECK(rep.stateAfter == AppState::Loading);
        CHECK(rep.activatedItemId == "replay");
    }

    // TrophySummary: Cancel (Escape) takes precedence over hover + confirmClick on "replay".
    {
        ShellController ctrl;
        enterTrophy(ctrl);
        RawFrameInput cancel{};
        cancel.focused = true;
        cancel.setKey(AppKey::Escape, true);
        const auto rep = ctrl.advanceFrame(1.0 / 60.0, cancel, noop, 1.0f, 1.0f, 0, true);
        CHECK(rep.cancelled);
        CHECK(rep.stateChanged);
        CHECK(rep.stateAfter == AppState::MainMenu);
        CHECK(rep.activatedItemId.empty());
    }
}

void testZoneWalkBridgeDropsDeltasOnFocusLossAndReleased144Hz() {
    using namespace pp::app;

    // Minimal valid ZoneWalkSession over a flat 100x100 quad.
    auto makeZoneWalk = []() {
        std::vector<char> bytes;
        auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
        auto pushU16 = [&](std::uint16_t v) {
            pushU8(static_cast<std::uint8_t>(v & 0xFFu));
            pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        };
        auto pushU32 = [&](std::uint32_t v) {
            pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
            pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
        };
        auto pushF32 = [&](float v) {
            std::uint32_t bits = 0u;
            std::memcpy(&bits, &v, sizeof(bits));
            pushU32(bits);
        };
        auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
        auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

        pushRaw("SMAP", 4u);
        pushU16(0x0202u);
        pushU32(1u); pushU32(1u);
        pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(14u); pushU32(0u);
        const char psName[] = "PlayerStart";
        pushU16(5u); pushU32(66u); pushU32(1u);
        pushU16(11u); pushRaw(psName, 11u);
        pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
        pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(29u);
        pushU16(7u); pushU32(4u); pushU32(0u);
        pushU16(10u); pushU32(4u); pushU32(0u);
        pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
        pushU16(13u); pushU32(4u); pushU32(0u);
        pushU16(15u); pushU32(4u); pushU16(0u);
        pushU16(16u); pushU32(4u); pushU32(0u);
        pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
        pushU16(20u); pushU32(1u); pushU8(0u);
        pushU16(21u); pushU32(1u); pushU8(0u);
        pushU16(22u); pushU32(0u); pushU32(0u);
        pushU16(23u); pushU32(4u); pushU32(0u);
        pushU8(2u);

        pp::Reader reader(bytes);
        pp::ZoneMap map(reader);
        map.vertices = {
            {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
        };
        pp::ZoneMap::Triangle t0{};
        t0.code = 0x07u;
        t0.vertices = {0u, 2u, 1u};
        pp::ZoneMap::Triangle t1{};
        t1.code = 0x07u;
        t1.vertices = {0u, 3u, 2u};
        map.triangles = {t0, t1};

        pp::ZoneWalkSamplerOptions sOpts{};
        sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
        pp::ZonePlayerStartInfo start{};
        start.found = true;
        start.x = 50.0f;
        start.z = 50.0f;
        start.yawRadians = 0.0f;
        pp::ZoneWalkOptions wOpts{};
        wOpts.sampler = sOpts;
        wOpts.syncBoundsFromSampler = false;
        return pp::ZoneWalkSession(std::move(sampler), start, wOpts);
    };

    AppShell shell;
    ClockConfig clk{};
    clk.fixedStepSeconds = 1.0 / 144.0;
    clk.maxFrameDtSeconds = 0.05;
    clk.maxStepsPerFrame = 8;
    shell.clock().setConfig(clk);

    ContractSelection c{};
    c.contractId = "zw_144_drop";
    c.title = "ZoneWalk 144 Drop";
    c.zoneFile = "Zone144.zon";
    CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().consumeInputRelease());

    pp::ZoneWalkSession zoneWalk = makeZoneWalk();
    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "zw_144_drop";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_zw";
    obj.targetCount = 1u;
    obj.reward = 250;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    // Frame 1: 4 fixed steps at 144 Hz (1/36 s dt) with non-zero look/reload/zoomDelta.
    const float yaw0 = zoneWalk.controller().state().yaw;
    RawFrameInput activeIn{};
    activeIn.focused = true;
    activeIn.mouseDeltaX = 120.0f;
    activeIn.mouseDeltaY = -20.0f;
    activeIn.setKey(AppKey::R, true);
    activeIn.setMouse(AppMouseBtn::Right, true);
    const auto f1 = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 1.0 / 36.0, activeIn, false, false, 0.75f);
    CHECK(f1.frame.state == AppState::LiveHunt);
    CHECK(f1.frame.stepsExecuted == 4);
    CHECK(f1.walkedThisFrame);
    CHECK(f1.steppedSessionThisFrame);
    const float yawAfterF1 = zoneWalk.controller().state().yaw;
    CHECK(yawAfterF1 != yaw0);
    const float pitchAfterF1 = zoneWalk.controller().state().pitch;

    // Frame 2: Focus loss drops look/reload/zoomDelta and executes 0 steps.
    RawFrameInput lostFocusIn = activeIn;
    lostFocusIn.focused = false;
    lostFocusIn.setMouse(AppMouseBtn::Left, true);
    const auto f2 = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 1.0 / 36.0, lostFocusIn, false, false, 1.5f);
    CHECK(f2.frame.state == AppState::LiveHunt);
    CHECK(f2.frame.inputReleased);
    CHECK(f2.frame.input.released);
    CHECK(f2.frame.stepsExecuted == 0);
    CHECK(!f2.walkedThisFrame);
    CHECK(!f2.steppedSessionThisFrame);
    CHECK(approxEq(zoneWalk.controller().state().yaw, yawAfterF1, 1e-6f));
    CHECK(approxEq(zoneWalk.controller().state().pitch, pitchAfterF1, 1e-6f));
    const pp::FieldWeaponInput gatedLost = toFieldWeaponInput(f2.frame.input, lostFocusIn.focused, 1.5f);
    CHECK(!gatedLost.fireHeld && !gatedLost.aimHeld && !gatedLost.reloadHeld && !gatedLost.focused);
    CHECK(approxEq(gatedLost.zoomDelta, 0.0f));

    // Frame 3: Refocus + Pause edge (snap.released = true) drops look/reload/zoomDelta.
    RawFrameInput pauseIn = activeIn;
    pauseIn.focused = true;
    pauseIn.setMouse(AppMouseBtn::Left, true);
    pauseIn.setKey(AppKey::Escape, true);
    const auto f3 = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 1.0 / 36.0, pauseIn, false, false, 1.5f);
    CHECK(f3.frame.state == AppState::PauseMenu);
    CHECK(f3.frame.inputReleased);
    CHECK(f3.frame.input.released);
    CHECK(f3.frame.stepsExecuted == 0);
    CHECK(!f3.walkedThisFrame);
    CHECK(!f3.steppedSessionThisFrame);
    CHECK(approxEq(zoneWalk.controller().state().yaw, yawAfterF1, 1e-6f));
    CHECK(approxEq(zoneWalk.controller().state().pitch, pitchAfterF1, 1e-6f));
    const pp::FieldWeaponInput gatedPause = toFieldWeaponInput(f3.frame.input, pauseIn.focused, 1.5f);
    CHECK(!gatedPause.fireHeld && !gatedPause.aimHeld && !gatedPause.reloadHeld && !gatedPause.focused);
    CHECK(approxEq(gatedPause.zoomDelta, 0.0f));
}

void testShellHostMalformedIniFallbackWithPresetAndCli() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path badIni = fs::temp_directory_path() / "pp_app_shell_malformed_host.ini";
    const fs::path missingIni = fs::temp_directory_path() / "pp_app_shell_missing_host_9876.ini";
    std::error_code ec;
    fs::remove(missingIni, ec);

    // Write deliberately malformed INI content.
    {
        std::ofstream ofs(badIni, std::ios::binary | std::ios::trunc);
        CHECK(static_cast<bool>(ofs));
        ofs << "NOT_A_VALID_SECTION\n"
               "[display\n"
               "width=not_a_number\n"
               "height=-999\n"
               "mode=QuantumFullscreen\n"
               "cl_fov=NaN\n"
               "===garbage===\n";
    }

    // 1. initializeShellHost with malformed --settings falls back to preset + CLI overrides.
    {
        const std::string badIniStr = badIni.string();
        const char* argv[] = {
            "app_shell",
            "--settings",
            badIniStr.c_str(),
            "--preset=high_refresh_competitive",
            "--fps-cap=165",
        };
        ShellHostSession session;
        const auto res = initializeShellHost(session, 5, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(res.effectiveFpsCap == 165);
        CHECK(session.controller.shell().display().refreshHz == 240);
        CHECK(!session.controller.shell().display().vsync);
        CHECK(session.frameLimiter.isActive());
        CHECK(approxEq(session.frameLimiter.targetFrameSeconds(), 1.0 / 165.0, 1e-6));
        const std::string expectedDisp = formatDisplaySummaryLine(session.controller.shell().display());
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find(expectedDisp) != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=165") != std::string::npos);
    }

    // 2. Non-existent --settings logs settings=default and applies preset + CLI overrides cleanly.
    {
        const std::string missingIniStr = missingIni.string();
        const char* argv[] = {
            "app_shell",
            "--settings",
            missingIniStr.c_str(),
            "--preset=controller_couch",
            "--no-vsync",
            "--fps-cap=90",
        };
        ShellHostSession session;
        const auto res = initializeShellHost(session, 6, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(!res.loadedSettings);
        CHECK(res.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(res.effectiveFpsCap == 90);
        CHECK(!session.controller.shell().display().vsync);
        CHECK(session.frameLimiter.isActive());
        CHECK(res.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(res.startupSummary.find("settings=default") != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=90") != std::string::npos);
    }

    fs::remove(badIni, ec);
}

void testShellControllerPauseSettingsDistinctBindingsPreservesDirtyEdits() {
    using namespace pp::app;

    ShellController ctrl;
    ContractSelection c{};
    c.contractId = "pause_distinct_dirty";
    c.title = "Pause Distinct Dirty";
    c.zoneFile = "PauseZone.zon";
    CHECK(ctrl.shell().router().selectContract(c) == TransitionResult::Ok);
    CHECK(ctrl.shell().router().startLoad() == TransitionResult::Ok);
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    CHECK(ctrl.shell().router().consumeInputRelease());
    ctrl.syncAfterExternalTransition();

    // Configure distinct Pause (Start) and Cancel (East) bindings with no shared keys.
    auto& binds = ctrl.shell().controls().bindings();
    binds.bindKey(AppAction::Pause, AppKey::None, false);
    binds.bindKey(AppAction::Pause, AppKey::None, true);
    binds.bindMouse(AppAction::Pause, AppMouseBtn::None);
    binds.bindPad(AppAction::Pause, AppPadBtn::Start);
    binds.bindKey(AppAction::Cancel, AppKey::None, false);
    binds.bindKey(AppAction::Cancel, AppKey::None, true);
    binds.bindMouse(AppAction::Cancel, AppMouseBtn::None);
    binds.bindPad(AppAction::Cancel, AppPadBtn::East);
    CHECK(!ctrl.pauseAndCancelShareBinding());

    // Enter PauseMenu via Pause action.
    RawFrameInput pauseDown{};
    pauseDown.focused = true;
    pauseDown.padConnected = true;
    pauseDown.setPad(AppPadBtn::Start, true);
    const auto enterPause = ctrl.advanceFrame(1.0 / 60.0, pauseDown, [](double, const FrameInputSnapshot&) {});
    CHECK(enterPause.stateAfter == AppState::PauseMenu);
    CHECK(!ctrl.isSettingsOpen());

    // Release Start before opening settings overlay.
    RawFrameInput idle{};
    idle.focused = true;
    (void)ctrl.advanceFrame(1.0 / 60.0, idle, [](double, const FrameInputSnapshot&) {});

    // Open settings overlay and create a dirty SettingsMenuModel edit.
    CHECK(ctrl.activateMenuItemId("settings"));
    CHECK(ctrl.isSettingsOpen());
    CHECK(ctrl.shouldSuppressPauseToggle());

    SettingsMenuModel model;
    model.syncFromShell(ctrl.shell());
    const float origFov = ctrl.shell().display().verticalFovDegrees;
    model.setVerticalFovDegrees(origFov + 10.0f);
    CHECK(model.isDirty());

    // Pressing distinct Pause (Start) while settings overlay is open is suppressed
    // and must neither unpause nor trigger Cancel nor clear dirty edits.
    const auto suppressed = ctrl.advanceFrame(1.0 / 60.0, pauseDown, [](double, const FrameInputSnapshot&) {});
    CHECK(suppressed.pauseToggleSuppressed);
    CHECK(!suppressed.cancelled);
    CHECK(suppressed.stateAfter == AppState::PauseMenu);
    CHECK(ctrl.isSettingsOpen());
    CHECK(model.isDirty());

    // Pressing Cancel (East) closes the settings overlay while staying in PauseMenu
    // and preserves external SettingsMenuModel dirty edits until explicit apply/revert.
    RawFrameInput cancelDown{};
    cancelDown.focused = true;
    cancelDown.padConnected = true;
    cancelDown.setPad(AppPadBtn::East, true);
    const auto closed = ctrl.advanceFrame(1.0 / 60.0, cancelDown, [](double, const FrameInputSnapshot&) {});
    CHECK(closed.cancelled);
    CHECK(closed.stateAfter == AppState::PauseMenu);
    CHECK(!ctrl.isSettingsOpen());
    CHECK(model.isDirty());
    CHECK(approxEq(ctrl.shell().display().verticalFovDegrees, origFov));

    // Explicit revert discards dirty edits; explicit apply commits a new edit.
    model.revert();
    CHECK(!model.isDirty());
    model.setVerticalFovDegrees(origFov + 15.0f);
    CHECK(model.isDirty());
    CHECK(model.apply(ctrl.shell()));
    CHECK(!model.isDirty());
    CHECK(approxEq(ctrl.shell().display().verticalFovDegrees, origFov + 15.0f));

    // Now that the overlay is closed, pressing Pause resumes LiveHunt.
    (void)ctrl.advanceFrame(1.0 / 60.0, idle, [](double, const FrameInputSnapshot&) {});
    const auto resumed = ctrl.advanceFrame(1.0 / 60.0, pauseDown, [](double, const FrameInputSnapshot&) {});
    CHECK(!resumed.pauseToggleSuppressed);
    CHECK(resumed.stateAfter == AppState::LiveHunt);
}

void testWin32RawMouseCountsScaleAndMouseMoveIndependence() {
    using namespace pp::app;

    Win32InputAccumulator acc;
    CHECK(approxEq(acc.rawMouseScale(), 1.0f));

    // Reject NaN/Inf by resetting to 1.0f and clamp out-of-range scales to [0.05, 10.0].
    acc.setRawMouseScale(0.001f);
    CHECK(approxEq(acc.rawMouseScale(), 0.05f));
    acc.setRawMouseScale(250.0f);
    CHECK(approxEq(acc.rawMouseScale(), 10.0f));
    acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
    CHECK(approxEq(acc.rawMouseScale(), 1.0f));
    acc.setRawMouseScale(std::numeric_limits<float>::infinity());
    CHECK(approxEq(acc.rawMouseScale(), 1.0f));
    acc.setRawMouseScale(-std::numeric_limits<float>::infinity());
    CHECK(approxEq(acc.rawMouseScale(), 1.0f));

    auto packMousePos = [](std::int16_t x, std::int16_t y) -> std::intptr_t {
        const std::uint32_t ux = static_cast<std::uint16_t>(x);
        const std::uint32_t uy = static_cast<std::uint16_t>(y);
        return static_cast<std::intptr_t>(ux | (uy << 16u));
    };

    // Anchor WM_MOUSEMOVE at (100, 100); first move records anchor without adding delta.
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(100, 100)));

    // Raw mouse counts are scaled by rawMouseScale (2.0f) and flip Y (+Y down -> +Y up).
    acc.setRawMouseScale(2.0f);
    acc.addWin32RawMouseCounts(20, -10);

    // Subsequent WM_MOUSEMOVE adds unscaled relative delta (+15, +10) independently.
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(115, 90)));

    // Non-finite raw deltas are ignored.
    acc.addRawMouseDelta(std::numeric_limits<float>::quiet_NaN(),
                         std::numeric_limits<float>::infinity());

    const RawFrameInput out = acc.consumeFrameInput();
    CHECK(approxEq(out.mouseDeltaX, 55.0f)); // 20*2 + 15
    CHECK(approxEq(out.mouseDeltaY, 30.0f)); // 10*2 + 10

    // Consuming clears per-frame deltas.
    const RawFrameInput cleared = acc.consumeFrameInput();
    CHECK(approxEq(cleared.mouseDeltaX, 0.0f));
    CHECK(approxEq(cleared.mouseDeltaY, 0.0f));
}

void testWin32DisplayMultiMonitorFallbackAndBppRejection() {
    using namespace pp::app;

    DisplayConfig cfg{};
    cfg.width = 1280;
    cfg.height = 720;
    cfg.mode = DisplayMode::Windowed;

    const RectPx negWork{-1920, 40, 0, 1080};
    const RectPx negBounds{-1920, 0, 0, 1080};
    const RectPx invalidRect{0, 0, 0, 0};

    // 1. Windowed placement centered on negative-origin secondary monitor work area.
    const RectPx wNeg = computeWindowRect(cfg, negWork, negBounds);
    CHECK(wNeg.left == -1600 && wNeg.top == 200 && wNeg.width() == 1280 && wNeg.height() == 720);

    // 2. Windowed fallback: invalid workArea -> monitorBounds.
    const RectPx wBoundsFallback = computeWindowRect(cfg, invalidRect, RectPx{-2560, 0, 0, 1440});
    CHECK(wBoundsFallback.left == -1920 && wBoundsFallback.top == 360 &&
          wBoundsFallback.width() == 1280 && wBoundsFallback.height() == 720);

    // 3. Windowed fallback: invalid workArea & monitorBounds -> {0, 0, w, h}.
    const RectPx wDefaultFallback = computeWindowRect(cfg, invalidRect, invalidRect);
    CHECK(wDefaultFallback.left == 0 && wDefaultFallback.top == 0 &&
          wDefaultFallback.width() == 1280 && wDefaultFallback.height() == 720);

    // 4. BorderlessFullscreen prefers monitorBounds, falls back to workArea, then {0, 0, w, h}.
    cfg.mode = DisplayMode::BorderlessFullscreen;
    const RectPx fsBounds = computeWindowRect(cfg, negWork, negBounds);
    CHECK(fsBounds.left == -1920 && fsBounds.top == 0 && fsBounds.width() == 1920 && fsBounds.height() == 1080);
    const RectPx fsWork = computeWindowRect(cfg, negWork, invalidRect);
    CHECK(fsWork.left == -1920 && fsWork.top == 40 && fsWork.width() == 1920 && fsWork.height() == 1040);
    const RectPx fsDefault = computeWindowRect(cfg, invalidRect, invalidRect);
    CHECK(fsDefault.left == 0 && fsDefault.top == 0 && fsDefault.width() == 1280 && fsDefault.height() == 720);

    // 5. chooseClosestDisplayMode rejects modes with <16 bpp.
    DisplayModeDesc best{};
    const std::vector<DisplayModeDesc> lowBppOnly{
        {1920, 1080, 144, 8},
        {1920, 1080, 60, 15},
    };
    CHECK(!chooseClosestDisplayMode(lowBppOnly, 1920, 1080, 144, best));
    CHECK(dedupeDisplayModes(lowBppOnly).empty());

    const std::vector<DisplayModeDesc> mixedModes{
        {1920, 1080, 144, 8},
        {1920, 1080, 144, 15},
        {1920, 1080, 120, 16},
        {1920, 1080, 120, 32},
    };
    CHECK(chooseClosestDisplayMode(mixedModes, 1920, 1080, 144, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 120, 32}));
}

void testShellSessionDriverPauseSettingsCancelAutoRevertsAndResyncs() {
    using namespace pp::app;

    ShellSessionDriver driver;
    auto& shell = driver.controller().shell();

    ContractSelection contract{};
    contract.contractId = "driver_pause_revert";
    contract.title = "Driver Pause Revert Test";
    contract.zoneFile = "zones/test.zon";
    CHECK(shell.router().selectContract(contract) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(shell.router().state() == AppState::PauseMenu);

    // Update live shell FOV before opening settings; openSettings() should sync it.
    DisplayConfig cfg = shell.display();
    cfg.verticalFovDegrees = 72.0f;
    shell.setDisplay(cfg);
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.settingsModel().working().display.verticalFovDegrees, 72.0f));

    // Make unsaved dirty edits in SettingsMenuModel.
    driver.settingsModel().setVerticalFovDegrees(95.0f);
    driver.settingsModel().setMouseSensitivity(0.28f, 0.24f);
    CHECK(driver.settingsModel().isDirty());

    // Dismissing PauseMenu settings overlay via Cancel (Escape) auto-reverts dirty edits.
    RawFrameInput cancelDown{};
    cancelDown.focused = true;
    cancelDown.setKey(AppKey::Escape, true);
    int steps = 0;
    const ShellSessionStepReport cancelRep = driver.advanceFrame(
        1.0 / 60.0, cancelDown, [&](double, const FrameInputSnapshot&) { ++steps; });
    CHECK(steps == 0);
    CHECK(cancelRep.controller.cancelled);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(cancelRep.settingsSynced);
    CHECK(!cancelRep.settingsDirty);
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(shell.display().verticalFovDegrees, 72.0f));
    CHECK(approxEq(driver.settingsModel().working().display.verticalFovDegrees, 72.0f));

    // External live-shell mutation after close is picked up on the next openSettings() call.
    RawFrameInput release{};
    release.focused = true;
    driver.advanceFrame(1.0 / 60.0, release, [&](double, const FrameInputSnapshot&) { ++steps; });
    cfg.verticalFovDegrees = 80.0f;
    shell.setDisplay(cfg);
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.settingsModel().working().display.verticalFovDegrees, 80.0f));
}

void testWin32ResetCursorAnchorAndSysKeyModifiersWithKillFocus() {
    using namespace pp::app;

    auto packMousePos = [](std::int16_t x, std::int16_t y) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(static_cast<std::uint16_t>(x))) |
            (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16));
    };

    Win32InputAccumulator acc;
    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0u, 0));
    CHECK(acc.isFocused());
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0u, 0));
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(100, 100)));

    // Resetting cursor anchor must not drop held keys or buttons, and must suppress jump delta.
    acc.resetCursorAnchor();
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(300, 260)));
    const RawFrameInput afterAnchor = acc.consumeFrameInput();
    CHECK(afterAnchor.hasKey(AppKey::W));
    CHECK(afterAnchor.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(afterAnchor.mouseDeltaX, 0.0f));
    CHECK(approxEq(afterAnchor.mouseDeltaY, 0.0f));

    // Next move produces normal relative delta from the new (300, 260) anchor.
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(312, 250)));
    const RawFrameInput moved = acc.consumeFrameInput();
    CHECK(approxEq(moved.mouseDeltaX, 12.0f));
    CHECK(approxEq(moved.mouseDeltaY, 10.0f));

    // WM_SYSKEYDOWN / WM_SYSKEYUP track modifier keys alongside Tab.
    CHECK(acc.handleMessage(win32_msg::kSysKeyDown, 0x10u, 0)); // VK_SHIFT
    CHECK(acc.handleMessage(win32_msg::kSysKeyDown, 0x11u, 0)); // VK_CONTROL
    CHECK(acc.handleMessage(win32_msg::kSysKeyDown, 0x09u, 0)); // VK_TAB
    CHECK(acc.handleMessage(win32_msg::kSysKeyUp, 0x09u, 0));
    const RawFrameInput sysHeld = acc.consumeFrameInput();
    CHECK(sysHeld.hasKey(AppKey::LeftShift));
    CHECK(sysHeld.hasKey(AppKey::LeftCtrl));
    CHECK(!sysHeld.hasKey(AppKey::Tab));

    // WM_KILLFOCUS clears focus, all held keys/buttons, and resets cursor anchor.
    CHECK(acc.handleMessage(win32_msg::kKillFocus, 0u, 0));
    CHECK(!acc.isFocused());
    const RawFrameInput lost = acc.consumeFrameInput();
    CHECK(lost.keyMask == 0);
    CHECK(lost.mouseMask == 0);
    CHECK(approxEq(lost.mouseDeltaX, 0.0f));
    CHECK(approxEq(lost.mouseDeltaY, 0.0f));

    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0u, 0));
    CHECK(acc.handleMessage(win32_msg::kMouseMove, 0u, packMousePos(50, 50)));
    const RawFrameInput refocused = acc.consumeFrameInput();
    CHECK(refocused.focused);
    CHECK(approxEq(refocused.mouseDeltaX, 0.0f));
    CHECK(approxEq(refocused.mouseDeltaY, 0.0f));
}

void testLoadingCoordinatorFailRetryAndAudioCueOrder() {
    using namespace pp::app;

    ShellSessionDriver driver;
    driver.setAutoBeginLoadOnEnter(false);
    ShellAudioCueTracker cues;
    cues.setMaxHistory(32);
    cues.reset(driver);

    auto& router = driver.controller().shell().router();
    ContractSelection contract{};
    contract.contractId = "load_fail_retry";
    contract.title = "Load Fail Retry Test";
    contract.zoneFile = "zones/retry.zon";

    RawFrameInput idle{};
    idle.focused = true;
    int steps = 0;

    // Enter ContractBriefing -> Loading and begin staged load.
    CHECK(router.selectContract(contract) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));

    CHECK(router.startLoad() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.beginLoad("Loading zone geometry"));
    CHECK(driver.setLoadStageProgress(LoadStage::CatalogAssets, 0.25f, "Loading catalog"));
    CHECK(driver.loader().progress() >= 0.40f);
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));

    // Fail load: must return to ContractBriefing, clear progress, and record LoadFailed.
    CHECK(driver.failLoad("missing zone mesh"));
    CHECK(router.state() == AppState::ContractBriefing);
    CHECK(driver.loader().isFailed());
    CHECK(approxEq(driver.loader().progress(), 0.0f));
    CHECK(approxEq(router.loadProgress(), 0.0f));
    CHECK(driver.loader().error() == "missing zone mesh");
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));

    // Clean retry: ContractBriefing -> Loading -> all stages -> LiveHunt.
    CHECK(router.startLoad() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.beginLoad("Retrying zone geometry"));
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(!driver.loader().isFailed());
    CHECK(driver.loader().error().empty());
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));

    CHECK(driver.advanceLoadStage()); // -> CatalogAssets
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));
    CHECK(driver.advanceLoadStage()); // -> SessionEntities
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));
    CHECK(driver.advanceLoadStage()); // -> Finalize
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));
    CHECK(driver.advanceLoadStage()); // -> Completed (LiveHunt)
    cues.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, [&](double, const FrameInputSnapshot&) { ++steps; }));

    CHECK(router.state() == AppState::LiveHunt);
    CHECK(driver.loader().isCompleted());
    CHECK(approxEq(driver.loader().progress(), 1.0f));
    CHECK(driver.loader().error().empty());

    // Verify key lifecycle cues appeared in exact order.
    const auto& hist = cues.history();
    auto findFrom = [&](std::size_t start, ShellAudioCueId id) -> std::size_t {
        for (std::size_t i = start; i < hist.size(); ++i) {
            if (hist[i].id == id) return i;
        }
        return hist.size();
    };

    const std::size_t iBrief1 = findFrom(0, ShellAudioCueId::StateEnterBriefing);
    const std::size_t iLoad1 = findFrom(iBrief1 + 1, ShellAudioCueId::StateEnterLoading);
    const std::size_t iBrief2 = findFrom(iLoad1 + 1, ShellAudioCueId::StateEnterBriefing);
    const std::size_t iFail = findFrom(iBrief1 + 1, ShellAudioCueId::LoadFailed);
    const std::size_t iLoad2 = findFrom(iFail + 1, ShellAudioCueId::StateEnterLoading);
    const std::size_t iStage = findFrom(iLoad2 + 1, ShellAudioCueId::LoadStageAdvanced);
    const std::size_t iLive = findFrom(iStage + 1, ShellAudioCueId::StateEnterLiveHunt);
    const std::size_t iDone = findFrom(iStage + 1, ShellAudioCueId::LoadCompleted);

    CHECK(iBrief1 < hist.size());
    CHECK(iLoad1 < hist.size());
    CHECK(iBrief2 < hist.size());
    CHECK(iFail < hist.size());
    CHECK(hist[iFail].detail == "missing zone mesh");
    CHECK(iLoad2 < hist.size());
    CHECK(iStage < hist.size());
    CHECK(iLive < hist.size());
    CHECK(iDone < hist.size());
}

void testShellHostPresetFpsCapFovShutdownPersistAndSummary() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_preset_fpscap_fov_test.ini";
    std::error_code ec;
    fs::remove(iniPath, ec);

    const std::string iniStr = iniPath.string();
    const char* argv[] = {
        "app_shell",
        "--settings", iniStr.c_str(),
        "--preset", "high_refresh_competitive",
        "--fps-cap", "165",
        "--fov", "95"
    };

    ShellHostSession session{};
    const auto startup = initializeShellHost(session, 9, argv);
    CHECK(startup.ok && !startup.exitEarly);
    CHECK(startup.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(startup.effectivePresetName == "high_refresh_competitive");
    CHECK(startup.effectiveFpsCap == 165);
    CHECK(!startup.loadedSettings);

    const DisplayConfig& disp = session.controller.shell().display();
    CHECK(disp.mode == DisplayMode::BorderlessFullscreen);
    CHECK(disp.refreshHz == 240);
    CHECK(!disp.vsync);
    CHECK(approxEq(disp.verticalFovDegrees, 95.0f));

    CHECK(session.frameLimiter.isActive());
    CHECK(session.frameLimiter.config().targetFps == 165);

    const std::string expectedDisp = formatDisplaySummaryLine(disp);
    CHECK(startup.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
    CHECK(startup.startupSummary.find(expectedDisp) != std::string::npos);
    CHECK(startup.startupSummary.find("fpsCap=165") != std::string::npos);

    CHECK(shutdownShellHost(session, true));
    CHECK(session.controller.shell().router().isExiting());

    AppSettings reloaded{};
    const auto parseRes = loadAppSettingsFile(iniStr, reloaded);
    CHECK(parseRes.ok);
    CHECK(reloaded.display.mode == DisplayMode::BorderlessFullscreen);
    CHECK(reloaded.display.refreshHz == 240);
    CHECK(!reloaded.display.vsync);
    CHECK(approxEq(reloaded.display.verticalFovDegrees, 95.0f));
    CHECK(approxEq(reloaded.sensitivity.mouseYawDegPerCount, 0.018f));
    CHECK(!reloaded.sensitivity.autoReload);

    fs::remove(iniPath, ec);
}

void testSettingsMenuRebindWithReportConflictsAndCompactDiff() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());

    const auto& initial = model.committed().bindings;
    const auto bindFor = [&](AppAction a) -> const ActionBinding& {
        return initial[static_cast<std::size_t>(a)];
    };

    const ActionBinding unrelatedBefore = bindFor(AppAction::ToggleRadar);
    const AppKey fireReloadConflictKey = bindFor(AppAction::Reload).primaryKey;
    const AppKey secondaryConflictKey = bindFor(AppAction::MoveRight).primaryKey;
    const AppMouseBtn mouseConflictBtn = bindFor(AppAction::PrimaryFire).mouse;
    const AppPadBtn padConflictBtn = bindFor(AppAction::Reload).pad;

    CHECK(fireReloadConflictKey != AppKey::None);
    CHECK(secondaryConflictKey != AppKey::None);
    CHECK(mouseConflictBtn != AppMouseBtn::None);
    CHECK(padConflictBtn != AppPadBtn::None);

    // 1. Primary key conflict: bind ToggleEquipment primary to Reload's primary key.
    const RebindResult rPrimary = model.rebindKeyWithReport(AppAction::ToggleEquipment, fireReloadConflictKey, false);
    CHECK(rPrimary.ok && rPrimary.hadConflict());
    CHECK(rPrimary.conflicts.size() >= 1);
    CHECK(rPrimary.conflicts[0].action == AppAction::Reload);
    CHECK(rPrimary.conflicts[0].slot == SettingsRebindSlot::PrimaryKey);
    CHECK(rPrimary.conflicts[0].label == appActionName(AppAction::Reload));
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Reload)].primaryKey == AppKey::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::ToggleEquipment)].primaryKey == fireReloadConflictKey);

    // 2. Secondary key conflict: bind Crouch secondary to MoveRight's primary key.
    const RebindResult rSecondary = model.rebindKeyWithReport(AppAction::Crouch, secondaryConflictKey, true);
    CHECK(rSecondary.ok && rSecondary.hadConflict());
    bool foundMoveRight = false;
    for (const auto& c : rSecondary.conflicts) {
        if (c.action == AppAction::MoveRight && c.slot == SettingsRebindSlot::PrimaryKey) {
            foundMoveRight = true;
        }
    }
    CHECK(foundMoveRight);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::MoveRight)].primaryKey == AppKey::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Crouch)].secondaryKey == secondaryConflictKey);

    // 3. Mouse button conflict: bind Sprint mouse to PrimaryFire's mouse button.
    const RebindResult rMouse = model.rebindMouseWithReport(AppAction::Sprint, mouseConflictBtn);
    CHECK(rMouse.ok && rMouse.hadConflict());
    CHECK(rMouse.conflicts[0].action == AppAction::PrimaryFire);
    CHECK(rMouse.conflicts[0].slot == SettingsRebindSlot::Mouse);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::PrimaryFire)].mouse == AppMouseBtn::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Sprint)].mouse == mouseConflictBtn);

    // 4. Pad button conflict: bind ToggleMissionInfo pad to Reload's pad button.
    const RebindResult rPad = model.rebindPadWithReport(AppAction::ToggleMissionInfo, padConflictBtn);
    CHECK(rPad.ok && rPad.hadConflict());
    CHECK(rPad.conflicts[0].action == AppAction::Reload);
    CHECK(rPad.conflicts[0].slot == SettingsRebindSlot::Pad);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Reload)].pad == AppPadBtn::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::ToggleMissionInfo)].pad == padConflictBtn);

    // Unrelated binding must remain untouched.
    CHECK(actionBindingEquals(
        model.working().bindings[static_cast<std::size_t>(AppAction::ToggleRadar)],
        unrelatedBefore));

    // Verify collectSettingsDiff and formatSettingsDiffCompact accuracy.
    CHECK(model.isDirty());
    const auto diff = collectSettingsDiff(model);
    CHECK(diff.size() >= 6);
    auto hasDiffKey = [&](const std::string& key) {
        for (const auto& e : diff) {
            if (e.key == key) return true;
        }
        return false;
    };
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::ToggleEquipment)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::Reload)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::Crouch)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::MoveRight)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::Sprint)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::PrimaryFire)));
    CHECK(hasDiffKey(std::string("bind.") + appActionName(AppAction::ToggleMissionInfo)));
    CHECK(!hasDiffKey(std::string("bind.") + appActionName(AppAction::ToggleRadar)));

    const std::string compact3 = formatSettingsDiffCompact(model, 3);
    CHECK(compact3.find(" (+") != std::string::npos);
    CHECK(compact3.find(" more)") != std::string::npos);
    CHECK(formatSettingsDiffCompact(model, 0) == (std::to_string(diff.size()) + " changes"));

    model.revert();
    CHECK(!model.isDirty());
    CHECK(collectSettingsDiff(model).empty());
    CHECK(formatSettingsDiffCompact(model).empty());
}

void testHighRefreshClockExtremeDtClampAndAlphaBounds() {
    using namespace pp::app;

    for (const int hz : kStandardRefreshRatesHz) {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.refreshHz = hz;
        shell.setDisplay(disp);

        ClockConfig clockCfg{};
        clockCfg.fixedStepSeconds = 1.0 / 60.0;
        clockCfg.maxFrameDtSeconds = 0.1;
        clockCfg.maxStepsPerFrame = 4; // cap lower than 0.1 / (1/60) = 6 to exercise backlog drop too
        shell.clock().setConfig(clockCfg);

        ContractSelection sel{};
        sel.contractId = "hr_clamp_" + std::to_string(hz);
        sel.title = "High Refresh Clamp";
        sel.zoneFile = "zones/hr.zon";
        CHECK(shell.router().selectContract(sel) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);

        RawFrameInput active{};
        active.focused = true;
        int cbSteps = 0;

        // Extreme dt spike (> maxFrameDtSeconds): clamped, droppedTime=true, alpha strictly in [0, 1).
        const auto spikeRep = shell.advanceFrame(
            1.5, active, [&](double, const FrameInputSnapshot&) { ++cbSteps; });
        CHECK(spikeRep.droppedTime);
        CHECK(spikeRep.clampedDtSeconds <= clockCfg.maxFrameDtSeconds + 1e-12);
        CHECK(spikeRep.stepsExecuted == clockCfg.maxStepsPerFrame);
        CHECK(cbSteps == clockCfg.maxStepsPerFrame);
        CHECK(spikeRep.interpolationAlpha >= 0.0 && spikeRep.interpolationAlpha < 1.0);
        CHECK(shell.diagnostics().droppedTimeFrames == 1);

        // Normal high-refresh frames at the target Hz: no drops, alpha strictly in [0, 1).
        const double frameDt = 1.0 / static_cast<double>(hz);
        for (int i = 0; i < hz; ++i) {
            const auto rep = shell.advanceFrame(
                frameDt, active, [&](double, const FrameInputSnapshot&) { ++cbSteps; });
            CHECK(!rep.droppedTime);
            CHECK(rep.interpolationAlpha >= 0.0 && rep.interpolationAlpha < 1.0);
            CHECK(approxEq(rep.clampedDtSeconds, frameDt, 1e-9));
        }

        CHECK(static_cast<std::uint64_t>(cbSteps) == shell.clock().totalFixedSteps());
        CHECK(approxEq(
            shell.clock().simTimeSeconds(),
            static_cast<double>(shell.clock().totalFixedSteps()) * clockCfg.fixedStepSeconds,
            1e-9));
        CHECK(shell.diagnostics().droppedTimeFrames == 1);
    }
}

void testWin32DisplayChangeThenInvalidZeroDpiPreservesScaling() {
    using namespace pp::app;

    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width", "1280", "--height", "720", "--refresh", "120"};
    const auto startRes = host.startup(
        static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    CHECK(startRes.ok && !startRes.exitEarly);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(approxEq(host.windowDpiScale(), 1.0, 1e-4));

    auto packWH = [](std::int32_t w, std::int32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(w) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(h) & 0xFFFFu) << 16));
    };
    auto packDpi = [](std::int32_t dx, std::int32_t dy) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            (static_cast<std::uint32_t>(dx) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(dy) & 0xFFFFu) << 16));
    };

    // Establish a valid non-default client size and DPI scale first.
    const auto sizeRes = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeRestored, packWH(1920, 1080));
    CHECK(sizeRes.handled && sizeRes.sizeChanged && !sizeRes.minimized);
    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged, packDpi(144, 144), 0);
    CHECK(dpiRes.handled && dpiRes.dpiChanged && dpiRes.dpiX == 144 && dpiRes.dpiY == 144);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5, 1e-4));

    auto noop = [](double, const FrameInputSnapshot&) {};
    const auto baseRep = host.stepFrame(1.0 / 120.0, 0.002, noop);
    CHECK(baseRep.displayResized);
    CHECK(baseRep.clientWidth == 1920 && baseRep.clientHeight == 1080);
    CHECK(baseRep.dpiChanged && baseRep.dpiX == 144 && baseRep.dpiY == 144);
    CHECK(baseRep.prevDpi == kWin32DefaultDpi);

    // Send WM_DISPLAYCHANGE followed by an invalid zero-DPI WM_DPICHANGED (wParam=0, lParam=0).
    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange, 32, packWH(2560, 1440));
    CHECK(dispRes.handled && dispRes.displayChanged);
    CHECK(dispRes.width == 2560 && dispRes.height == 1440);

    const auto badDpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged, 0, 0);
    CHECK(badDpiRes.handled && badDpiRes.dpiChanged);
    CHECK(badDpiRes.dpiX == 0 && badDpiRes.dpiY == 0);

    // Valid DPI scale and client dimensions must remain intact.
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5, 1e-4));
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);

    const auto afterRep = host.stepFrame(1.0 / 120.0, 0.002, noop);
    CHECK(afterRep.displayChanged);
    CHECK(afterRep.displayChangeWidth == 2560 && afterRep.displayChangeHeight == 1440);
    CHECK(!afterRep.dpiChanged);
    CHECK(!afterRep.displayResized);
    CHECK(afterRep.clientWidth == 1920 && afterRep.clientHeight == 1080);

    const std::string diag = host.formatFrameDiagnostics(afterRep);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=0") == std::string::npos);
    CHECK(diag.find("1920x1080") != std::string::npos);
    CHECK(!afterRep.shouldQuit);

    CHECK(host.shutdown(false));
    CHECK(!host.isInitialized());
    CHECK(host.lastShutdownSummary().find("settings=skipped") != std::string::npos);
}

void testHudWeaponSlotBarReflectsReboundSlotsAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractSelection sel{};
    sel.contractId = "slot_rebind_test";
    sel.title = "Weapon Slot Rebind";
    sel.zoneFile = "zones/slot_test.zon";
    CHECK(driver.controller().shell().router().selectContract(sel) == TransitionResult::Ok);
    CHECK(driver.controller().shell().router().startLoad() == TransitionResult::Ok);
    CHECK(driver.controller().shell().router().completeLoad() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();

    // Outside LiveHunt weaponSlotBarText should be empty; inside LiveHunt it should show 6 slots.
    const ShellHudViewState defaultView =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(defaultView.state == AppState::LiveHunt);
    CHECK(defaultView.weaponSlotHints.size() == 6);
    CHECK(defaultView.weaponSlotBarText.find("[1]") != std::string::npos);
    CHECK(defaultView.weaponSlotBarText.find("[6]") != std::string::npos);

    // Rebind keyboard slots 1..3 and gamepad slots 1..2.
    auto& bindings = driver.controller().shell().controls().bindings();
    bindings.bindKey(AppAction::Slot1, AppKey::F, false);
    bindings.bindKey(AppAction::Slot2, AppKey::Q, false);
    bindings.bindKey(AppAction::Slot3, AppKey::R, false);
    bindings.bindPad(AppAction::Slot1, AppPadBtn::DPadUp);
    bindings.bindPad(AppAction::Slot2, AppPadBtn::DPadDown);
    bindings.bindPad(AppAction::Slot3, AppPadBtn::None);

    const ShellHudViewState kbView =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbView.weaponSlotHints.size() == 6);
    CHECK(kbView.weaponSlotHints[0].preferredLabel == "F");
    CHECK(kbView.weaponSlotHints[1].preferredLabel == "Q");
    CHECK(kbView.weaponSlotHints[2].preferredLabel == "R");
    CHECK(kbView.weaponSlotBarText.find("[F]") != std::string::npos);
    CHECK(kbView.weaponSlotBarText.find("[Q]") != std::string::npos);
    CHECK(kbView.weaponSlotBarText.find("[R]") != std::string::npos);
    CHECK(kbView.weaponSlotBarText.find("[1]") == std::string::npos);

    const std::string kbOverlay = formatShellHudOverlaySummary(kbView);
    CHECK(kbOverlay.find(kbView.weaponSlotBarText) != std::string::npos);
    const std::string kbStatus = formatShellHudStatusLine(kbView);
    CHECK(kbStatus.find("state=LiveHunt") != std::string::npos);

    const ShellHudViewState padView =
        buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(padView.weaponSlotHints.size() == 6);
    CHECK(padView.weaponSlotHints[0].preferredLabel == "DPadUp");
    CHECK(padView.weaponSlotHints[1].preferredLabel == "DPadDown");
    // Slot3 has no pad binding, so Gamepad mode falls back to its rebound keyboard label ("R").
    CHECK(padView.weaponSlotHints[2].preferredLabel == "R");
    CHECK(padView.weaponSlotBarText.find("[DPadUp]") != std::string::npos);
    CHECK(padView.weaponSlotBarText.find("[DPadDown]") != std::string::npos);
    CHECK(padView.weaponSlotBarText.find("[R]") != std::string::npos);

    const std::string padOverlay = formatShellHudOverlaySummary(padView);
    CHECK(padOverlay.find(padView.weaponSlotBarText) != std::string::npos);
}

void testHeadlessShellRunnerFullLifecycleAndSettingsRoundTrip() {
    using namespace pp::app;

    ContractCatalogEntry contract{};
    contract.selection.contractId = "headless_full_01";
    contract.selection.title = "Full Lifecycle Check";
    contract.selection.zoneFile = "zones/cretaceous_test.zon";
    contract.selection.missionIndex = 3;

    AppSettings initial{};
    initial.display.width = 2560;
    initial.display.height = 1440;
    initial.display.refreshHz = 144;
    initial.display.mode = DisplayMode::BorderlessFullscreen;
    initial.display.vsync = false;
    initial.display.verticalFovDegrees = 75.0f;
    initial.sensitivity.mouseYawDegPerCount = 0.12f;
    initial.sensitivity.mousePitchDegPerCount = 0.10f;
    initial.sensitivity.invertMouseY = true;
    initial.sensitivity.scopeZoomSensMultiplier = 0.45f;
    ActionBindingTable defaultTable{};
    defaultTable.bindKey(AppAction::Reload, AppKey::E, false);
    initial.bindings = defaultTable.all();

    pp::HuntSummary summary{};
    summary.missionId = contract.selection.contractId;
    summary.missionName = contract.selection.title;
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 950;

    HeadlessScenarioConfig cfg{};
    cfg.frameDtSeconds = 1.0 / 120.0;
    cfg.loadingFrames = 3;
    cfg.prePauseHuntFrames = 10;
    cfg.pauseFrames = 5;
    cfg.postPauseHuntFrames = 10;

    const HeadlessScenarioResult res =
        runHeadlessShellScenario(contract, initial, summary, cfg);
    CHECK(res.ok);
    CHECK(res.error.empty());
    CHECK(res.settingsRoundTripOk);
    CHECK(res.sawPauseInputRelease);
    CHECK(res.fixedStepsPrePause > 0);
    CHECK(res.fixedStepsWhilePaused == 0);
    CHECK(res.fixedStepsPostPause > 0);
    CHECK(res.totalFixedSteps ==
          static_cast<std::uint64_t>(res.fixedStepsPrePause + res.fixedStepsPostPause));
    CHECK(res.finalState == AppState::TrophySummary);
    CHECK(res.samplePaceDecision.active);
    CHECK(!res.diagnosticsSummary.empty());

    const std::vector<AppState> expectedStates = {
        AppState::MainMenu,
        AppState::ContractBriefing,
        AppState::Loading,
        AppState::LiveHunt,
        AppState::PauseMenu,
        AppState::LiveHunt,
        AppState::TrophySummary,
    };
    CHECK(res.visitedStates == expectedStates);

    // Verify serialized settings captured custom values and round-trip cleanly.
    CHECK(res.serializedSettings.find("2560") != std::string::npos);
    CHECK(res.serializedSettings.find("1440") != std::string::npos);
    CHECK(res.serializedSettings.find("144") != std::string::npos);
    CHECK(res.serializedSettings.find("cl_fov=75") != std::string::npos);

    AppSettings reparsed{};
    const AppSettingsParseResult pr = parseAppSettings(res.serializedSettings, reparsed);
    CHECK(pr.ok && pr.malformedLines == 0);
    CHECK(reparsed.display.width == 2560);
    CHECK(reparsed.display.height == 1440);
    CHECK(reparsed.display.refreshHz == 144);
    CHECK(reparsed.display.mode == DisplayMode::BorderlessFullscreen);
    CHECK(!reparsed.display.vsync);
    CHECK(approxEq(reparsed.display.verticalFovDegrees, 75.0, 1e-3));
    CHECK(reparsed.sensitivity.invertMouseY);
    CHECK(approxEq(reparsed.sensitivity.scopeZoomSensMultiplier, 0.45, 1e-3));
    CHECK(reparsed.bindings[static_cast<std::size_t>(AppAction::Reload)].primaryKey == AppKey::E);
}

void testWin32RawMouseResetsOnKillFocusAndCaptureChanged() {
    using namespace pp::app;

    Win32InputAccumulator acc;
    acc.setRawMouseScale(2.0f);
    CHECK(approxEq(acc.rawMouseScale(), 2.0f, 1e-5f));

    // Focus, hold W + left mouse button, accumulate WM_INPUT-style raw mouse counts.
    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
    CHECK(acc.isFocused());
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0, 0));
    acc.addWin32RawMouseCounts(5, -3); // scaled by 2.0 => (+10, +6)

    // WM_CAPTURECHANGED clears pointer state and raw mouse deltas while preserving focus and keys.
    CHECK(acc.handleMessage(win32_msg::kCaptureChanged, 0, 0));
    CHECK(acc.isFocused());
    const RawFrameInput afterCapture = acc.consumeFrameInput();
    CHECK(afterCapture.focused);
    CHECK(afterCapture.hasKey(AppKey::W));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(afterCapture.mouseDeltaX, 0.0f, 1e-5f));
    CHECK(approxEq(afterCapture.mouseDeltaY, 0.0f, 1e-5f));

    // Accumulate raw counts again + hold key/button, then lose focus via WM_KILLFOCUS.
    acc.addWin32RawMouseCounts(-4, 2); // scaled by 2.0 => (-8, -4)
    CHECK(acc.handleMessage(win32_msg::kRButtonDown, 0, 0));
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 0x10u, 0)); // VK_SHIFT
    CHECK(acc.handleMessage(win32_msg::kKillFocus, 0, 0));
    CHECK(!acc.isFocused());

    const RawFrameInput afterKill = acc.consumeFrameInput();
    CHECK(!afterKill.focused);
    CHECK(!afterKill.hasKey(AppKey::W));
    CHECK(!afterKill.hasKey(AppKey::LeftShift));
    CHECK(!afterKill.hasMouse(AppMouseBtn::Right));
    CHECK(approxEq(afterKill.mouseDeltaX, 0.0f, 1e-5f));
    CHECK(approxEq(afterKill.mouseDeltaY, 0.0f, 1e-5f));

    // Regain focus via WM_SETFOCUS and confirm clean keyboard input without stale raw deltas.
    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
    CHECK(acc.isFocused());
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'E', 0));
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    const RawFrameInput afterRefocus = acc.consumeFrameInput();
    CHECK(afterRefocus.focused);
    CHECK(afterRefocus.hasKey(AppKey::E));
    CHECK(afterRefocus.hasKey(AppKey::W));
    CHECK(approxEq(afterRefocus.mouseDeltaX, 0.0f, 1e-5f));
    CHECK(approxEq(afterRefocus.mouseDeltaY, 0.0f, 1e-5f));

    // Confirm rawMouseScale persisted across capture/focus resets.
    acc.addWin32RawMouseCounts(3, -1); // scaled by 2.0 => (+6, +2)
    const RawFrameInput afterNewRaw = acc.consumeFrameInput();
    CHECK(approxEq(afterNewRaw.mouseDeltaX, 6.0f, 1e-5f));
    CHECK(approxEq(afterNewRaw.mouseDeltaY, 2.0f, 1e-5f));
}

void testAudioCuePauseSettingsApplyVsRevertNoIdleDuplicates() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_apply_vs_revert";
    entry.selection.title = "Cue Apply vs Revert";
    entry.selection.zoneFile = "ZoneCueAR.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(16);
    tracker.reset(driver);

    const auto idleStep = [&]() {
        const auto rep = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
        return tracker.collectAndRecord(driver, rep);
    };

    // Branch A: open -> idle -> dirty edit -> idle -> apply -> close -> idle.
    CHECK(driver.openSettings());
    ShellSessionStepReport openStep{};
    openStep.controller.stateAfter = AppState::PauseMenu;
    const auto openA = tracker.collectAndRecord(driver, openStep);
    CHECK(openA.size() == 1 && openA[0].id == ShellAudioCueId::SettingsOpened);

    CHECK(idleStep().empty());
    driver.settingsModel().setVerticalFovDegrees(88.0f);
    CHECK(driver.settingsModel().isDirty());
    CHECK(idleStep().empty());

    CHECK(driver.applySettings());
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsAppliedCue(AppState::PauseMenu, "fov=88")});

    driver.controller().closeSettings();
    ShellSessionStepReport closeStep{};
    closeStep.controller.stateAfter = AppState::PauseMenu;
    const auto closeA = tracker.collectAndRecord(driver, closeStep);
    CHECK(closeA.size() == 1 && closeA[0].id == ShellAudioCueId::SettingsClosed);
    CHECK(idleStep().empty());

    // Branch B: open -> dirty edit -> revert -> close -> idle.
    CHECK(driver.openSettings());
    const auto openB = tracker.collectAndRecord(driver, openStep);
    CHECK(openB.size() == 1 && openB[0].id == ShellAudioCueId::SettingsOpened);

    driver.settingsModel().setInvertMouseY(true);
    CHECK(driver.settingsModel().isDirty());
    CHECK(idleStep().empty());

    driver.revertSettings();
    CHECK(!driver.settingsModel().isDirty());
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsRevertedCue(AppState::PauseMenu, "invertY")});

    driver.controller().closeSettings();
    const auto closeB = tracker.collectAndRecord(driver, closeStep);
    CHECK(closeB.size() == 1 && closeB[0].id == ShellAudioCueId::SettingsClosed);
    CHECK(idleStep().empty());

    // Assert exact ordered history with zero duplicates from idle frames.
    CHECK(tracker.history().size() == 6);
    CHECK(formatShellAudioCueHistory(tracker.history(), false) ==
          "SettingsOpened -> SettingsApplied -> SettingsClosed -> "
          "SettingsOpened -> SettingsReverted -> SettingsClosed");
}

void testWin32DisplayChooseClosestModeDuplicatesExactResAndBpp() {
    using namespace pp::app;

    // 1. Exact resolution strictly beats higher-refresh mismatched resolution,
    //    and <16 bpp modes are always rejected even on exact resolution/refresh match.
    const std::vector<DisplayModeDesc> modes = {
        {1920, 1080, 144, 8},
        {1920, 1080, 144, 15},
        {2560, 1440, 144, 32},
        {1920, 1080, 60, 32},
    };
    DisplayModeDesc best{};
    CHECK(chooseClosestDisplayMode(modes, 1920, 1080, 144, best));
    CHECK(best.width == 1920 && best.height == 1080);
    CHECK(best.refreshHz == 60);
    CHECK(best.bitsPerPixel == 32);

    // 2. Duplicate refresh rates: higher bpp wins in both chooseClosestDisplayMode and dedupeDisplayModes.
    const std::vector<DisplayModeDesc> dupModes = {
        {1920, 1080, 120, 16},
        {1920, 1080, 120, 32},
        {1920, 1080, 120, 24},
        {1920, 1080, 120, 8},
    };
    CHECK(chooseClosestDisplayMode(dupModes, 1920, 1080, 120, best));
    CHECK(best.refreshHz == 120 && best.bitsPerPixel == 32);

    const auto deduped = dedupeDisplayModes(dupModes);
    CHECK(deduped.size() == 1);
    CHECK(deduped[0].width == 1920 && deduped[0].height == 1080);
    CHECK(deduped[0].refreshHz == 120 && deduped[0].bitsPerPixel == 32);

    // 3. Symmetric refresh-rate distance tie favors the higher refresh rate.
    const std::vector<DisplayModeDesc> tieModes = {
        {1920, 1080, 100, 32},
        {1920, 1080, 140, 32},
    };
    CHECK(chooseClosestDisplayMode(tieModes, 1920, 1080, 120, best));
    CHECK(best.refreshHz == 140 && best.bitsPerPixel == 32);

    // 4. All invalid or <16 bpp modes return false.
    const std::vector<DisplayModeDesc> badModes = {
        {1920, 1080, 144, 8},
        {1920, 1080, 144, 15},
        {0, 1080, 60, 32},
        {1920, 0, 60, 32},
        {1920, 1080, 0, 32},
    };
    CHECK(!chooseClosestDisplayMode(badModes, 1920, 1080, 144, best));
    CHECK(dedupeDisplayModes(badModes).empty());
}

void testWin32DpiChangedNegativeMonitorAndSizeMaximized() {
    using namespace pp::app;

    // 1. Verify computeWindowRect preserves negative multi-monitor coordinates.
    const RectPx negWorkArea{-1920, -1080, 0, 0};
    DisplayConfig winCfg{};
    winCfg.mode = DisplayMode::Windowed;
    winCfg.width = 1280;
    winCfg.height = 720;
    const RectPx centered = computeWindowRect(winCfg, negWorkArea, negWorkArea);
    CHECK(centered.left == -1600);
    CHECK(centered.top == -900);
    CHECK(centered.right == -320);
    CHECK(centered.bottom == -180);

    // 2. Verify Win32WindowPump + AppShellWin32Host handle WM_DPICHANGED followed by
    //    WM_SIZE (SIZE_MAXIMIZED) without losing DPI scale and updating DisplayConfig cleanly.
    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width", "1280", "--height", "720", "--refresh", "120"};
    CHECK(host.startup(7, argv).ok);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5f));

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Dispatch WM_DPICHANGED (144 DPI = 1.50x) with a negative-origin rect sentinel in lParam.
    const std::uintptr_t dpiParam = static_cast<std::uintptr_t>(
        (static_cast<std::uint32_t>(144u) << 16) | static_cast<std::uint32_t>(144u));
    const auto dpiRes = host.dispatchWindowMessage(win32_window_msg::kDpiChanged, dpiParam, -1920);
    CHECK(dpiRes.handled);
    CHECK(dpiRes.dpiChanged);
    CHECK(dpiRes.dpiX == 144 && dpiRes.dpiY == 144);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    const auto dpiFrame = host.stepFrame(1.0 / 120.0, 0.004, noop);
    CHECK(dpiFrame.dpiChanged);
    CHECK(dpiFrame.prevDpi == 96);
    CHECK(dpiFrame.dpiX == 144 && dpiFrame.dpiY == 144);
    CHECK(formatWin32HostFrameReport(dpiFrame).find("dpi=144(from 96,scale=1.50)") != std::string::npos);

    // Dispatch WM_SIZE with kSizeMaximized at 2560x1440; DPI scale must stay preserved.
    const std::intptr_t maxSize = static_cast<std::intptr_t>(
        (static_cast<std::uint32_t>(1440u) << 16) | static_cast<std::uint32_t>(2560u));
    const auto sizeRes = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMaximized, maxSize);
    CHECK(sizeRes.handled);
    CHECK(sizeRes.sizeChanged);
    CHECK(!sizeRes.minimized);
    CHECK(sizeRes.width == 2560 && sizeRes.height == 1440);
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 2560);
    CHECK(host.driver().controller().shell().display().height == 1440);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    const auto maxFrame = host.stepFrame(1.0 / 120.0, 0.004, noop);
    CHECK(maxFrame.displayResized);
    CHECK(!maxFrame.dpiChanged);
    CHECK(maxFrame.prevClientWidth == 1280 && maxFrame.prevClientHeight == 720);
    CHECK(maxFrame.clientWidth == 2560 && maxFrame.clientHeight == 1440);
    CHECK(formatWin32HostFrameReport(maxFrame).find("resized=2560x1440(from 1280x720)") != std::string::npos);
}

void testFieldSessionBridgeCrouchSprintOverrideAndZoomDelta3Step() {
    using namespace pp::app;

    // 1. ControlsState overrides sprint when crouch is active, and toGroundWalkInput
    //    forwards crouch/sprint plus scaled yaw/inverted pitch cleanly.
    {
        ControlsState controls;
        RawFrameInput raw{};
        raw.focused = true;
        raw.setKey(AppKey::LeftCtrl, true);  // crouch
        raw.setKey(AppKey::LeftShift, true); // sprint
        raw.setKey(AppKey::W, true);
        raw.mouseDeltaX = 10.0f;
        raw.mouseDeltaY = 5.0f;
        const FrameInputSnapshot snap = controls.update(raw, 1.0 / 60.0, true, 1.0f);
        CHECK(snap.crouch);
        CHECK(!snap.sprint);

        const pp::GroundWalkInput walkIn = toGroundWalkInput(snap, 2.0f);
        CHECK(walkIn.crouch);
        CHECK(!walkIn.sprint);
        CHECK(approxEq(walkIn.forward, 1.0f, 1e-5f));
        CHECK(approxEq(walkIn.mouseX, snap.lookYawDeltaRad / 2.0f, 1e-5f));
        CHECK(approxEq(walkIn.mouseY, -snap.lookPitchDeltaRad / 2.0f, 1e-5f));

        // Direct toGroundWalkInput forwarding with simultaneous flags.
        FrameInputSnapshot both{};
        both.crouch = true;
        both.sprint = true;
        const pp::GroundWalkInput bothWalk = toGroundWalkInput(both, 0.0f); // fallback safeSens=1.0f
        CHECK(bothWalk.crouch && bothWalk.sprint);

        const pp::FieldWeaponInput weap = toFieldWeaponInput(both, true, 1.25f);
        CHECK(weap.focused);
        CHECK(approxEq(weap.zoomDelta, 1.25f, 1e-5f));
    }

    // 2. Compare a 3-step high-refresh frame (dt=3/60 at 60 Hz fixed step) against a 1-step frame
    //    with the same look delta and zoomDelta: look/zoom edges must be applied exactly once.
    auto makeFlatGround = [](float, float) {
        pp::GroundSample gs{};
        gs.valid = true;
        gs.groundY = 0.0f;
        gs.hasNormal = true;
        gs.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return gs;
    };

    auto runBridge = [&](double rawDt, float zoomDelta, int& outSteps, float& outYaw, float& outZoom) {
        AppShell shell;
        ClockConfig clk{};
        clk.fixedStepSeconds = 1.0 / 60.0;
        clk.maxFrameDtSeconds = 0.1;
        clk.maxStepsPerFrame = 8;
        shell.clock().setConfig(clk);

        ContractSelection c{};
        c.contractId = "bridge_3step_zoom";
        c.title = "Bridge 3-Step Zoom";
        c.zoneFile = "Zone3Step.zon";
        CHECK(shell.router().selectContract(c) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        CHECK(shell.router().consumeInputRelease());

        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = "bridge_3step_zoom";
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 250;
        sCfg.mission.objectives.push_back(obj);
        pp::FieldSession session(sCfg);
        CHECK(session.isValid());

        pp::GroundWalkState walkState{};
        pp::GroundWalkConfig walkCfg{};
        RawFrameInput in{};
        in.focused = true;
        in.setMouse(AppMouseBtn::Right, true); // aim held so zoom changes apply
        in.mouseDeltaX = 12.0f;
        in.mouseDeltaY = -4.0f;
        in.setKey(AppKey::LeftCtrl, true);
        in.setKey(AppKey::LeftShift, true);

        const auto res = advanceAppShellWithFieldSession(
            shell, walkState, session, rawDt, in, makeFlatGround, walkCfg, false, false, zoomDelta);
        outSteps = res.frame.stepsExecuted;
        outYaw = walkState.yaw;
        outZoom = session.weaponState().aimZoomTarget;
        CHECK(res.walkedThisFrame);
        CHECK(res.steppedSessionThisFrame);
    };

    int steps1 = 0, steps3 = 0;
    float yaw1 = 0.0f, yaw3 = 0.0f;
    float zoom1 = 0.0f, zoom3 = 0.0f;
    runBridge(1.0 / 60.0, 1.0f, steps1, yaw1, zoom1);
    runBridge(3.0 / 60.0, 1.0f, steps3, yaw3, zoom3);

    CHECK(steps1 == 1);
    CHECK(steps3 == 3);
    CHECK(approxEq(yaw3, yaw1, 1e-4f));
    CHECK(approxEq(zoom3, zoom1, 1e-4f));
}

void testContractCatalogMultiBitSpeciesMaskAndBriefingTrigger1() {
    using namespace pp::app;

    // 1. decodeOtherDinosMask handles 0, single bits, multi-bit masks, all known bits,
    //    and ignores unknown high bits deterministically in documented bit order.
    CHECK(decodeOtherDinosMask(0).empty());
    const auto multi = decodeOtherDinosMask(
        dino_species_mask::kUtahraptor | dino_species_mask::kTriceratops | dino_species_mask::kTRex);
    CHECK(multi.size() == 3);
    CHECK(multi[0] == "Utahraptor");
    CHECK(multi[1] == "Triceratops");
    CHECK(multi[2] == "TRex");

    const auto withUnknown = decodeOtherDinosMask(
        0x2000 | dino_species_mask::kGastonia | dino_species_mask::kLambeosaurus);
    CHECK(withUnknown.size() == 2);
    CHECK(withUnknown[0] == "Gastonia");
    CHECK(withUnknown[1] == "Lambeosaurus");

    const auto allKnown = decodeOtherDinosMask(dino_species_mask::kAllKnownBits);
    CHECK(allKnown.size() == 9);
    CHECK(allKnown.front() == "Gastonia");
    CHECK(allKnown.back() == "TRex");

    // 2. parseMissionTrigger1 rejects short strings and parses 12-token entries cleanly.
    MissionTrigger1 badTrig{};
    CHECK(!parseMissionTrigger1("TRex 1000 M", badTrig));

    MissionTrigger1 goodTrig{};
    const std::string trigStr = "TRex 5000 F 1 2 290 900 0 0 4 17 8500";
    CHECK(parseMissionTrigger1(trigStr, goodTrig));
    CHECK(goodTrig.valid());
    CHECK(goodTrig.species == "TRex");
    CHECK(goodTrig.pay == 5000);
    CHECK(goodTrig.gender == "F");
    CHECK(goodTrig.aliveRequired);
    CHECK(goodTrig.quantity == 2);
    CHECK(goodTrig.otherDinosMask == (dino_species_mask::kUtahraptor | dino_species_mask::kTriceratops | dino_species_mask::kTRex));
    CHECK(goodTrig.timeSeconds == 900);
    CHECK(goodTrig.isPayByPound());
    CHECK(!goodTrig.isEggMission());
    CHECK(goodTrig.missionId == 17);
    CHECK(goodTrig.weightReqPounds == 8500);

    // 3. buildContractCatalog + filterContractsBySpecies + filterTrophyHunts + BriefingCard formatting.
    const std::string sssText =
        "object Mission1:Mission\n"
        "{\n"
        "    set name \"Apex Stampede\"\n"
        "    set mapname \"cretaceous13.zon\"\n"
        "    set timeofday \"06:30\"\n"
        "    set trigger1 \"TRex 5000 F 1 2 290 900 0 0 4 17 8500\"\n"
        "    set trophyhunt \"yes\"\n"
        "}\n"
        "object Mission2:Mission\n"
        "{\n"
        "    set name \"Nest Recovery\"\n"
        "    set mapname \"ridge.zon\"\n"
        "    set trigger1 \"Utahraptor 1200 Any 0 1 65 0 0 0 1 22 0\"\n"
        "    set trophyhunt \"no\"\n"
        "}\n"
        "object MissionNoTrig:Mission\n"
        "{\n"
        "    set name \"Unparsed Contract\"\n"
        "    set mapname \"empty.zon\"\n"
        "}\n";

    const auto doc = pp::sss::parse(sssText);
    const auto catalog = buildContractCatalog(doc);
    CHECK(catalog.size() == 3);

    CHECK(filterContractsBySpecies(catalog, "").empty());
    const auto trexHits = filterContractsBySpecies(catalog, "trex"); // case-insensitive
    CHECK(trexHits.size() == 1);
    CHECK(trexHits[0]->selection.contractId == "Mission1");

    const auto trophyHits = filterTrophyHunts(catalog);
    CHECK(trophyHits.size() == 1);
    CHECK(trophyHits[0]->selection.contractId == "Mission1");

    const BriefingCard card1 = buildBriefingCard(*trexHits[0]);
    CHECK(card1.valid());
    CHECK(card1.isTrophyHunt);
    CHECK(card1.isPayByPound);
    CHECK(card1.otherSpecies.size() == 3);
    CHECK(joinSpeciesList(card1.otherSpecies) == "Utahraptor, Triceratops, TRex");
    CHECK(formatBriefingTimeLimit(card1.timeLimitSeconds) == "15:00");
    CHECK(formatBriefingTimeLimit(0) == "Unlimited");

    const std::string cardText = formatBriefingCardText(card1);
    CHECK(cardText.find("Contract: Apex Stampede (Mission1)") != std::string::npos);
    CHECK(cardText.find("Target: TRex x2 [F] (Alive)") != std::string::npos);
    CHECK(cardText.find("Pay: $5000 (by weight)  Limit: 15:00") != std::string::npos);
    CHECK(cardText.find("Min Weight: 8500 lb") != std::string::npos);
    CHECK(cardText.find("Other Wildlife: Utahraptor, Triceratops, TRex") != std::string::npos);
    CHECK(cardText.find("Type: Trophy Hunt") != std::string::npos);

    const BriefingCard card2 = buildBriefingCard(catalog[1]);
    CHECK(card2.isEggMission);
    CHECK(joinSpeciesList(card2.otherSpecies) == "Gastonia, Quetzalcoatlus");
    CHECK(formatBriefingCardText(card2).find("Limit: Unlimited") != std::string::npos);
    CHECK(formatBriefingCardText(card2).find("Type: Egg Retrieval") != std::string::npos);
}

void testWin32DisplayChangeDpiClosePersistsResolution() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_disp_dpi_close_test.ini";
    std::error_code ec;
    fs::remove(iniPath, ec);
    const std::string settingsArg = std::string("--settings=") + iniPath.string();

    auto packSize = [](std::uint16_t w, std::uint16_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(h) << 16) | static_cast<std::uint32_t>(w));
    };
    auto packDpi = [](std::uint16_t dpiX, std::uint16_t dpiY) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            (static_cast<std::uint32_t>(dpiY) << 16) | static_cast<std::uint32_t>(dpiX));
    };

    // 1. Launch at 1280x720@60, receive WM_DISPLAYCHANGE -> WM_DPICHANGED -> WM_SIZE -> WM_CLOSE,
    //    verify diagnostics contain all three transitions + quit=1, then persist updated resolution.
    {
        const char* argv[] = {
            "app_shell",
            settingsArg.c_str(),
            "--width=1280",
            "--height=720",
            "--refresh=60",
            "--headless",
        };
        AppShellWin32Host host;
        const auto st = host.startup(6, argv);
        CHECK(st.ok && !st.exitEarly);
        CHECK(host.windowDpi() == kWin32DefaultDpi);
        CHECK(approxEq(host.windowDpiScale(), 1.0, 1e-6));

        const auto dispRes = host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, packSize(2560, 1440));
        CHECK(dispRes.handled && dispRes.displayChanged);
        CHECK(dispRes.width == 2560 && dispRes.height == 1440);

        const auto dpiRes = host.dispatchWindowMessage(win32_window_msg::kDpiChanged, packDpi(144, 144), 0);
        CHECK(dpiRes.handled && dpiRes.dpiChanged);
        CHECK(host.windowDpi() == 144);
        CHECK(approxEq(host.windowDpiScale(), 1.5, 1e-6));

        const auto sizeRes = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(2560, 1440));
        CHECK(sizeRes.handled && sizeRes.sizeChanged && !sizeRes.minimized);
        CHECK(host.driver().controller().shell().display().width == 2560);
        CHECK(host.driver().controller().shell().display().height == 1440);

        const auto closeRes = host.dispatchWindowMessage(win32_window_msg::kClose, 0, 0);
        CHECK(closeRes.handled && closeRes.closeRequested);
        CHECK(host.shouldQuit());
        CHECK(host.driver().controller().shell().router().isExiting());

        auto noop = [](double, const FrameInputSnapshot&) {};
        const auto rep = host.stepFrame(1.0 / 60.0, 0.002, noop);
        CHECK(rep.shouldQuit);
        CHECK(rep.displayChanged);
        CHECK(rep.displayChangeWidth == 2560 && rep.displayChangeHeight == 1440);
        CHECK(rep.dpiChanged);
        CHECK(rep.prevDpi == 96 && rep.dpiX == 144 && rep.dpiY == 144);
        CHECK(rep.displayResized);
        CHECK(rep.clientWidth == 2560 && rep.clientHeight == 1440);

        const std::string diag = host.formatFrameDiagnostics(rep);
        CHECK(diag.find("resized=2560x1440(from 1280x720)") != std::string::npos);
        CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
        CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
        CHECK(diag.find("quit=1") != std::string::npos);

        CHECK(host.shutdown(true));
        CHECK(host.lastShutdownSummary().find("settings=saved") != std::string::npos);
        CHECK(host.lastShutdownSummary().find("res=2560x1440") != std::string::npos);
    }

    // 2. Reload from INI in a fresh host and confirm updated 2560x1440 resolution persisted.
    {
        const char* argv[] = {"app_shell", settingsArg.c_str(), "--headless"};
        AppShellWin32Host host2;
        const auto st2 = host2.startup(3, argv);
        CHECK(st2.ok && st2.loadedSettings);
        CHECK(host2.driver().controller().shell().display().width == 2560);
        CHECK(host2.driver().controller().shell().display().height == 1440);
        CHECK(host2.shutdown(false));
    }

    fs::remove(iniPath, ec);
}

void testMenuNavWrapAroundConsecutiveDisabledAndIdleSelection() {
    using namespace pp::app;

    // 1. MenuNavigator skips consecutive disabled items at both ends of the list on wrap-around.
    {
        MenuNavigator nav({
            {"d0", "Disabled Top 0", false},
            {"d1", "Disabled Top 1", false},
            {"e2", "Enabled A", true},
            {"d3", "Disabled Mid", false},
            {"e4", "Enabled B", true},
            {"d5", "Disabled Bot 0", false},
            {"d6", "Disabled Bot 1", false},
        });
        CHECK(nav.selectedIndex() == 2); // skips d0, d1

        // Wrapping backward from first enabled (2) skips d1, d0, d6, d5 -> lands on 4.
        const auto prevWrap = nav.step(MenuNavInput{true, false, false, false, -1, false});
        CHECK(prevWrap.selectionChanged);
        CHECK(prevWrap.action == MenuAction::MovePrev);
        CHECK(prevWrap.selectedIndex == 4);

        // Wrapping forward from last enabled (4) skips d5, d6, d0, d1 -> lands on 2.
        const auto nextWrap = nav.step(MenuNavInput{false, true, false, false, -1, false});
        CHECK(nextWrap.selectionChanged);
        CHECK(nextWrap.action == MenuAction::MoveNext);
        CHECK(nextWrap.selectedIndex == 2);

        // Idle frames preserve selection cleanly without firing selectionChanged.
        for (int i = 0; i < 5; ++i) {
            const auto idle = nav.step(MenuNavInput{});
            CHECK(!idle.selectionChanged);
            CHECK(!idle.activated());
            CHECK(!idle.cancelled);
            CHECK(idle.action == MenuAction::None);
            CHECK(idle.selectedIndex == 2);
        }

        // Disabling the currently selected item jumps to next enabled (4).
        CHECK(nav.setItemEnabled(2, false));
        CHECK(nav.selectedIndex() == 4);
    }

    // 2. ShellController preserves menu selection across idle frames.
    {
        ShellController ctrl;
        CHECK(ctrl.shell().router().state() == AppState::MainMenu);
        const int startIdx = ctrl.menu().selectedIndex();
        CHECK(startIdx >= 0);

        // Move down once to select a non-default enabled item.
        CHECK(ctrl.menu().moveNext());
        const int movedIdx = ctrl.menu().selectedIndex();
        CHECK(movedIdx != startIdx);

        auto noop = [](double, const FrameInputSnapshot&) {};
        for (int i = 0; i < 10; ++i) {
            const auto step = ctrl.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
            CHECK(step.frame.state == AppState::MainMenu);
            CHECK(!step.stateChanged);
            CHECK(!step.cancelled);
            CHECK(step.activatedItemId.empty());
            CHECK(ctrl.menu().selectedIndex() == movedIdx);
        }
    }
}

void testFrameLimiterBudgetBoundaryAndUncappedModes() {
    using namespace pp::app;

    // 1. vsync=false with targetFps=0 is uncapped (inactive) at any elapsed time.
    {
        FrameLimiter uncapped(FrameLimiterConfig{0, false, 0.0015});
        CHECK(!uncapped.isActive());
        CHECK(uncapped.targetFrameSeconds() == 0.0);
        const auto dZero = uncapped.evaluate(0.0);
        CHECK(!dZero.active && !dZero.overBudget);
        CHECK(dZero.elapsedSeconds == 0.0 && dZero.remainingSeconds == 0.0);
        const auto dNeg = uncapped.evaluate(-0.005);
        CHECK(!dNeg.active && !dNeg.overBudget && dNeg.elapsedSeconds == 0.0);
        const auto dBig = uncapped.evaluate(0.05);
        CHECK(!dBig.active && !dBig.overBudget && approxEq(dBig.elapsedSeconds, 0.05, 1e-9));
    }

    // 2. vsync=true delegates pacing to present sync (inactive) even when targetFps > 0.
    {
        FrameLimiter vsyncOn(FrameLimiterConfig{144, true, 0.0015});
        CHECK(!vsyncOn.isActive());
        const auto dec = vsyncOn.evaluate(0.002);
        CHECK(!dec.active && !dec.overBudget);
        CHECK(dec.sleepSeconds == 0.0 && dec.spinSeconds == 0.0);
    }

    // 3. 60/120/144/240 Hz pacing: zero, negative, sub-budget, exact boundary, and over-budget.
    const int rates[] = {60, 120, 144, 240};
    for (int hz : rates) {
        FrameLimiter limiter(FrameLimiterConfig{hz, false, 0.0015});
        CHECK(limiter.isActive());
        const double budget = 1.0 / static_cast<double>(hz);

        // Zero elapsed -> full budget remaining.
        const auto z = limiter.evaluate(0.0);
        CHECK(z.active && !z.overBudget);
        CHECK(z.elapsedSeconds == 0.0);
        CHECK(approxEq(z.remainingSeconds, budget, 1e-9));
        CHECK(approxEq(z.sleepSeconds + z.spinSeconds, budget, 1e-9));

        // Negative elapsed -> clamped to 0.0, full budget remaining.
        const auto n = limiter.evaluate(-0.004);
        CHECK(n.active && !n.overBudget);
        CHECK(n.elapsedSeconds == 0.0);
        CHECK(approxEq(n.remainingSeconds, budget, 1e-9));

        // Just under budget -> not overBudget, pure spin wait.
        const auto justUnder = limiter.evaluate(budget - 0.0002);
        CHECK(justUnder.active && !justUnder.overBudget);
        CHECK(approxEq(justUnder.remainingSeconds, 0.0002, 1e-9));
        CHECK(justUnder.sleepSeconds == 0.0);
        CHECK(approxEq(justUnder.spinSeconds, 0.0002, 1e-9));

        // Exact frame-budget boundary -> overBudget with zero wait.
        const auto exact = limiter.evaluate(budget);
        CHECK(exact.active && exact.overBudget);
        CHECK(exact.remainingSeconds == 0.0 && exact.sleepSeconds == 0.0 && exact.spinSeconds == 0.0);

        // Over budget -> overBudget with zero wait.
        const auto over = limiter.evaluate(budget + 0.003);
        CHECK(over.active && over.overBudget);
        CHECK(over.remainingSeconds == 0.0 && over.sleepSeconds == 0.0 && over.spinSeconds == 0.0);
    }
}

void testAudioCueLiveHuntSteadyDedupingAndClearHistoryTruncation() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry c{};
    c.selection.contractId = "cue_dedupe_hunt";
    c.selection.title = "Cue Dedupe Hunt";
    c.selection.zoneFile = "dedupe.zon";
    driver.controller().setCatalog({c});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(6);
    tracker.reset(driver);
    CHECK(tracker.maxHistory() == 6);
    CHECK(tracker.history().empty());

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Transition MainMenu -> Loading -> LiveHunt.
    CHECK(driver.activateMenuItemId("start_hunt"));
    const auto sLoad = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto loadCues = tracker.collectAndRecord(driver, sLoad);
    CHECK(!loadCues.empty());
    CHECK(loadCues.front().id == ShellAudioCueId::StateEnterLoading);

    CHECK(driver.completeLoad());
    const auto sLive = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto liveCues = tracker.collectAndRecord(driver, sLive);
    bool sawLiveEnter = false;
    for (const auto& ev : liveCues) {
        if (ev.id == ShellAudioCueId::StateEnterLiveHunt) {
            sawLiveEnter = true;
        }
    }
    CHECK(sawLiveEnter);
    const std::size_t countAfterEnter = tracker.history().size();
    CHECK(countAfterEnter > 0 && countAfterEnter <= 6);

    // Steady LiveHunt frames must NOT emit duplicate StateEnterLiveHunt or any spurious cues.
    for (int i = 0; i < 12; ++i) {
        const auto sSteady = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto steadyCues = tracker.collectAndRecord(driver, sSteady);
        CHECK(steadyCues.empty());
        CHECK(tracker.history().size() == countAfterEnter);
    }

    // Generate enough pause/resume/settings transitions to exceed maxHistory=6.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop));

    CHECK(driver.controller().activateMenuItemId("settings"));
    tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop));
    driver.controller().closeSettings();
    tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop));

    CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    const auto sResumed = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto resumedCues = tracker.collectAndRecord(driver, sResumed);
    CHECK(!resumedCues.empty());
    CHECK(tracker.history().size() == 6);
    CHECK(tracker.history().back().id == ShellAudioCueId::StateEnterLiveHunt);

    // clearHistory() empties the ring while preserving maxHistory().
    tracker.clearHistory();
    CHECK(tracker.history().empty());
    CHECK(tracker.maxHistory() == 6);

    // Steady LiveHunt frame after clearHistory() stays empty (no re-emission).
    const auto sPostClear = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    CHECK(tracker.collectAndRecord(driver, sPostClear).empty());
    CHECK(tracker.history().empty());

    // Subsequent cues record cleanly and still truncate at maxHistory().
    tracker.recordHistory({
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "1"},
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "2"},
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "3"},
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "4"},
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "5"},
        ShellAudioCueEvent{ShellAudioCueId::MenuMove, AppState::PauseMenu, LoadStage::Idle, "6"},
        ShellAudioCueEvent{ShellAudioCueId::MenuConfirm, AppState::PauseMenu, LoadStage::Idle, "7"},
        ShellAudioCueEvent{ShellAudioCueId::SettingsApplied, AppState::PauseMenu, LoadStage::Idle, "8"},
    });
    CHECK(tracker.history().size() == 6);
    CHECK(tracker.history().front().detail == "3");
    CHECK(tracker.history().back().id == ShellAudioCueId::SettingsApplied);
    CHECK(tracker.history().back().detail == "8");

    // setMaxHistory(0) clears and disables recording.
    tracker.setMaxHistory(0);
    CHECK(tracker.maxHistory() == 0);
    CHECK(tracker.history().empty());
    tracker.recordHistory({
        ShellAudioCueEvent{ShellAudioCueId::MenuConfirm, AppState::MainMenu, LoadStage::Idle, "drop"},
    });
    CHECK(tracker.history().empty());
}

void testSettingsMenuWeaponSlotRebindRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());
    CHECK(model.actionRows().size() == kAppActionCount);

    constexpr std::array<AppAction, 6> kSlots = {
        AppAction::Slot1, AppAction::Slot2, AppAction::Slot3,
        AppAction::Slot4, AppAction::Slot5, AppAction::Slot6,
    };
    constexpr std::array<AppKey, 6> kRotatedKeys = {
        AppKey::Digit6, AppKey::Digit5, AppKey::Digit4,
        AppKey::Digit3, AppKey::Digit2, AppKey::Digit1,
    };

    // Clear all 6 slot primary keys first so rotating Digit1..Digit6 is strictly conflict-free.
    for (AppAction slot : kSlots) {
        const auto clr = model.rebindKeyWithReport(slot, AppKey::None, false);
        CHECK(clr.ok);
        CHECK(!clr.hadConflict());
    }
    for (std::size_t i = 0; i < kSlots.size(); ++i) {
        const auto res = model.rebindKeyWithReport(kSlots[i], kRotatedKeys[i], false);
        CHECK(res.ok);
        CHECK(!res.hadConflict());
    }

    CHECK(model.isDirty());
    CHECK(collectSettingsDiff(model).size() == 6);
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    // Round-trip through serializeAppSettings / parseAppSettings.
    const AppSettings saved = captureSettings(shell);
    const std::string ini = serializeAppSettings(saved);
    AppSettings parsed{};
    const auto parseRes = parseAppSettings(ini, parsed);
    CHECK(parseRes.ok);
    CHECK(appSettingsEquals(saved, parsed));

    for (std::size_t i = 0; i < kSlots.size(); ++i) {
        const auto idx = static_cast<std::size_t>(kSlots[i]);
        CHECK(parsed.bindings[idx].primaryKey == kRotatedKeys[i]);
        CHECK(parsed.bindings[idx].secondaryKey == AppKey::None);
    }

    // Apply parsed settings into a fresh shell and confirm live binding lookup matches.
    AppShell reloadedShell;
    applySettings(reloadedShell, parsed);
    for (std::size_t i = 0; i < kSlots.size(); ++i) {
        CHECK(reloadedShell.controls().bindings().get(kSlots[i]).primaryKey == kRotatedKeys[i]);
    }
}

void testShellHostContractSelectionWithSssAndUnknownReject() {
    using namespace pp::app;
    namespace fs = std::filesystem;

    const fs::path sssPath = fs::temp_directory_path() / "pp_app_shell_contract_select_test.sss";
    std::error_code ec;
    fs::remove(sssPath, ec);

    {
        std::ofstream out(sssPath, std::ios::binary | std::ios::trunc);
        CHECK(out.is_open());
        out << "object Mission\n"
               "{\n"
               "    set name \"Base Template\"\n"
               "}\n"
               "object RandomMission:Mission\n"
               "{\n"
               "    set name \"Random Template\"\n"
               "}\n"
               "object HuntAlpha:Mission\n"
               "{\n"
               "    set name \"Alpha Ridge\"\n"
               "    set mapname \"alpha.zon\"\n"
               "    set trigger1 \"Utahraptor 1500 M 0 2 0 600 0 0 0 1 0\"\n"
               "}\n"
               "object HuntBeta:Mission\n"
               "{\n"
               "    set name \"Beta Canyon\"\n"
               "    set mapname \"beta.zon\"\n"
               "    set trigger1 \"TRex 4200 F 1 1 0 900 0 0 4 2 7000\"\n"
               "    set trophyhunt \"yes\"\n"
               "}\n";
    }

    const std::string sssArg = std::string("--sss=") + sssPath.string();

    // 1. --contract without --sss fails cleanly.
    {
        const char* argv[] = {"app_shell", "--contract", "HuntBeta", "--headless"};
        ShellHostSession session;
        const auto res = initializeShellHost(session, 4, argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(!res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("--sss") != std::string::npos);
        CHECK(!res.startupSummary.empty());
    }

    // 2. --sss + valid --contract selects the matching ContractCatalogEntry.
    {
        const char* argv[] = {"app_shell", sssArg.c_str(), "--contract", "HuntBeta", "--headless"};
        ShellHostSession session;
        const auto res = initializeShellHost(session, 5, argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.loadedCatalog);
        CHECK(res.selectedInitialContract);
        CHECK(session.controller.catalog().size() == 2);
        const auto& selected = session.controller.shell().router().selectedContract();
        CHECK(selected.contractId == "HuntBeta");
        CHECK(selected.title == "Beta Canyon");
        CHECK(selected.zoneFile == "beta.zon");
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);
        CHECK(shutdownShellHost(session, false));
    }

    // 3. --sss + unknown --contract rejects cleanly without selecting a contract.
    {
        const char* argv[] = {"app_shell", sssArg.c_str(), "--contract", "NoSuchContract", "--headless"};
        ShellHostSession session;
        const auto res = initializeShellHost(session, 5, argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("NoSuchContract") != std::string::npos);
        CHECK(session.controller.shell().router().selectedContract().contractId.empty());
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);
    }

    fs::remove(sssPath, ec);
}

void testWin32PumpSysKeyAltModifiedKeysClearOnKillFocus() {
    using namespace pp::app;

    Win32WindowPump pump;
    const std::intptr_t kAltContextLParam = static_cast<std::intptr_t>(1u << 29);

    auto r = pump.dispatchMessage(win32_msg::kSetFocus, 0u, 0);
    CHECK(r.handled);
    CHECK(pump.isFocused());

    // Unmapped VK_MENU (Alt) returns unhandled without altering state.
    r = pump.dispatchMessage(win32_msg::kSysKeyDown, 0x12u, kAltContextLParam);
    CHECK(!r.handled);

    // Alt-modified WM_SYSKEYDOWN for mapped gameplay/menu keys.
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 'W', kAltContextLParam).handled);
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 'E', kAltContextLParam).handled);
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 0x1Bu, kAltContextLParam).handled); // VK_ESCAPE
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 0x0Du, kAltContextLParam).handled); // VK_RETURN

    // Releasing 'E' via WM_SYSKEYUP clears only 'E'.
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyUp, 'E', kAltContextLParam).handled);
    const RawFrameInput beforeBlur = pump.consumeFrameInput();
    CHECK(beforeBlur.focused);
    CHECK(beforeBlur.hasKey(AppKey::W));
    CHECK(!beforeBlur.hasKey(AppKey::E));
    CHECK(beforeBlur.hasKey(AppKey::Escape));
    CHECK(beforeBlur.hasKey(AppKey::Enter));

    // Also hold mouse left button before losing focus.
    CHECK(pump.dispatchMessage(win32_msg::kLButtonDown, 0u, 0).handled);

    // WM_KILLFOCUS via Win32WindowPump clears all Alt-modified keys and mouse buttons.
    r = pump.dispatchMessage(win32_msg::kKillFocus, 0u, 0);
    CHECK(r.handled);
    CHECK(!pump.isFocused());

    const RawFrameInput afterBlur = pump.consumeFrameInput();
    CHECK(!afterBlur.focused);
    CHECK(afterBlur.keyMask == 0u);
    CHECK(afterBlur.mouseMask == 0u);

    // Regaining focus does not resurrect any previously stuck Alt-modified key.
    CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0u, 0).handled);
    const RawFrameInput afterRefocus = pump.consumeFrameInput();
    CHECK(afterRefocus.focused);
    CHECK(afterRefocus.keyMask == 0u);
    CHECK(afterRefocus.mouseMask == 0u);
}

void testGameStateRouterFullCycleHistoryAndInputRelease() {
    using namespace pp::app;

    GameStateRouter router;
    CHECK(router.state() == AppState::MainMenu);
    CHECK(router.history().empty());

    ContractSelection contract{};
    contract.contractId = "history_cycle";
    contract.title = "History Cycle Hunt";
    contract.zoneFile = "cycle.zon";

    // MainMenu -> ContractBriefing (must request input release).
    CHECK(router.selectContract(contract) == TransitionResult::Ok);
    auto step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::ContractBriefing);
    CHECK(!step.shouldStepSim);
    CHECK(step.releaseInputs);
    CHECK(!router.step(1.0 / 60.0).releaseInputs);

    // ContractBriefing -> Loading (must request input release).
    CHECK(router.startLoad() == TransitionResult::Ok);
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::Loading);
    CHECK(!step.shouldStepSim);
    CHECK(step.releaseInputs);

    // Loading -> LiveHunt (no release flag, simulation enabled).
    CHECK(router.completeLoad() == TransitionResult::Ok);
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::LiveHunt);
    CHECK(step.shouldStepSim);
    CHECK(!step.releaseInputs);

    // Steady LiveHunt frame keeps sim running with no spurious release.
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::LiveHunt);
    CHECK(step.shouldStepSim);
    CHECK(!step.releaseInputs);

    // LiveHunt -> PauseMenu (must request input release, stops sim).
    CHECK(router.requestPause() == TransitionResult::Ok);
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::PauseMenu);
    CHECK(!step.shouldStepSim);
    CHECK(step.releaseInputs);

    // PauseMenu -> TrophySummary (must request input release).
    pp::HuntSummary summary{};
    CHECK(router.completeHunt(summary) == TransitionResult::Ok);
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::TrophySummary);
    CHECK(!step.shouldStepSim);
    CHECK(step.releaseInputs);

    // TrophySummary -> MainMenu (must request input release).
    CHECK(router.backToMenu() == TransitionResult::Ok);
    step = router.step(1.0 / 60.0);
    CHECK(step.state == AppState::MainMenu);
    CHECK(!step.shouldStepSim);
    CHECK(step.releaseInputs);

    const auto& hist = router.history();
    CHECK(hist.size() == 6);
    if (hist.size() == 6) {
        const AppState expectedFrom[6] = {
            AppState::MainMenu, AppState::ContractBriefing, AppState::Loading,
            AppState::LiveHunt, AppState::PauseMenu, AppState::TrophySummary,
        };
        const AppState expectedTo[6] = {
            AppState::ContractBriefing, AppState::Loading, AppState::LiveHunt,
            AppState::PauseMenu, AppState::TrophySummary, AppState::MainMenu,
        };
        const RouterEventKind expectedEvent[6] = {
            RouterEventKind::SelectContract, RouterEventKind::StartLoad, RouterEventKind::LoadComplete,
            RouterEventKind::RequestPause, RouterEventKind::CompleteHunt, RouterEventKind::QuitToMenu,
        };
        for (std::size_t i = 0; i < 6; ++i) {
            CHECK(hist[i].from == expectedFrom[i]);
            CHECK(hist[i].to == expectedTo[i]);
            CHECK(hist[i].event == expectedEvent[i]);
            if (i > 0) {
                CHECK(hist[i].appTimeSeconds >= hist[i - 1].appTimeSeconds);
            }
        }
        CHECK(hist.back().appTimeSeconds > hist.front().appTimeSeconds);
    }
}

void testShellHudAndPauseSnapshotSettingsDiffClearsOnApplyAndRevert() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "diff_clear_test";
    entry.selection.title = "Diff Clear Hunt";
    entry.selection.zoneFile = "diff.zon";
    driver.controller().setCatalog({entry});

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();

    const float initialFov = driver.controller().shell().display().verticalFovDegrees;
    const int initialRefresh = driver.controller().shell().display().refreshHz;

    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(84.0f);
    driver.settingsModel().setRefreshHz(144);
    CHECK(driver.settingsModel().isDirty());

    const auto dirtyView = buildShellHudViewState(driver);
    CHECK(dirtyView.hasActivePause);
    CHECK(dirtyView.settingsOpen);
    CHECK(dirtyView.settingsDirty);
    CHECK(!dirtyView.settingsDiffSummary.empty());
    CHECK(dirtyView.pause.pendingSettingsDiff == dirtyView.settingsDiffSummary);
    CHECK(dirtyView.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(formatShellHudStatusLine(dirtyView).find(dirtyView.settingsDiffSummary) != std::string::npos);
    CHECK(formatShellHudOverlaySummary(dirtyView).find(dirtyView.settingsDiffSummary) != std::string::npos);

    // revert() clears settingsDiffSummary immediately while keeping overlay open.
    driver.settingsModel().revert();
    CHECK(!driver.settingsModel().isDirty());
    const auto revertedView = buildShellHudViewState(driver);
    CHECK(revertedView.hasActivePause);
    CHECK(revertedView.settingsOpen);
    CHECK(!revertedView.settingsDirty);
    CHECK(revertedView.settingsDiffSummary.empty());
    CHECK(revertedView.pause.pendingSettingsDiff.empty());
    CHECK(revertedView.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, initialFov));
    CHECK(driver.controller().shell().display().refreshHz == initialRefresh);

    // Edit again and verify applySettings clears settingsDiffSummary immediately.
    driver.settingsModel().setVerticalFovDegrees(78.0f);
    driver.settingsModel().setRefreshHz(120);
    CHECK(driver.settingsModel().isDirty());
    const auto dirtyAgainView = buildShellHudViewState(driver);
    CHECK(!dirtyAgainView.settingsDiffSummary.empty());
    CHECK(dirtyAgainView.pause.pendingSettingsDiff == dirtyAgainView.settingsDiffSummary);

    CHECK(driver.settingsModel().apply(driver.controller().shell()));
    CHECK(!driver.settingsModel().isDirty());
    const auto appliedView = buildShellHudViewState(driver);
    CHECK(appliedView.hasActivePause);
    CHECK(appliedView.settingsOpen);
    CHECK(!appliedView.settingsDirty);
    CHECK(appliedView.settingsDiffSummary.empty());
    CHECK(appliedView.pause.pendingSettingsDiff.empty());
    CHECK(appliedView.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 78.0f));
    CHECK(driver.controller().shell().display().refreshHz == 120);
}

void testAudioCueRepeatedRestartHuntOrderingAndRingIntegrity() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(6);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "restart_ring_01";
    entry.selection.title = "Restart Ring Hunt";
    entry.selection.zoneFile = "ring.zon";
    driver.controller().setCatalog({entry});

    tracker.reset(driver);
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    RawFrameInput idle{};
    idle.focused = true;
    auto noop = [](double, const FrameInputSnapshot&) {};

    // Sync tracker to LiveHunt before running repeated PauseMenu -> restartHunt() cycles.
    auto step = driver.advanceFrame(1.0 / 60.0, idle, noop);
    tracker.collectAndRecord(driver, step);
    tracker.clearHistory();
    CHECK(tracker.history().empty());

    for (int cycle = 0; cycle < 3; ++cycle) {
        // Enter PauseMenu.
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        step = driver.advanceFrame(1.0 / 60.0, idle, noop);
        const auto pauseCues = tracker.collectAndRecord(driver, step);
        CHECK(!pauseCues.empty());
        CHECK(pauseCues.front().id == ShellAudioCueId::StateEnterPauseMenu);

        // Restart hunt from PauseMenu -> Loading.
        CHECK(driver.restartHunt("Restart cycle"));
        step = driver.advanceFrame(1.0 / 60.0, idle, noop);
        const auto restartCues = tracker.collectAndRecord(driver, step);
        CHECK(restartCues.size() >= 2);
        if (restartCues.size() >= 2) {
            CHECK(restartCues[0].id == ShellAudioCueId::StateEnterLoading);
            CHECK(restartCues[1].id == ShellAudioCueId::HuntRestarted);
            CHECK(restartCues[1].detail == "restart_ring_01");
        }

        // Steady Loading frame must NOT re-emit StateEnterLoading or HuntRestarted.
        step = driver.advanceFrame(1.0 / 60.0, idle, noop);
        const auto steadyLoadCues = tracker.collectAndRecord(driver, step);
        for (const auto& ev : steadyLoadCues) {
            CHECK(ev.id != ShellAudioCueId::StateEnterLoading);
            CHECK(ev.id != ShellAudioCueId::HuntRestarted);
        }

        // Complete load back into LiveHunt.
        CHECK(driver.completeLoad());
        step = driver.advanceFrame(1.0 / 60.0, idle, noop);
        const auto liveCues = tracker.collectAndRecord(driver, step);
        bool sawLive = false;
        for (const auto& ev : liveCues) {
            if (ev.id == ShellAudioCueId::StateEnterLiveHunt) {
                sawLive = true;
            }
            CHECK(ev.id != ShellAudioCueId::HuntRestarted);
        }
        CHECK(sawLive);

        // History ring must never exceed maxHistory.
        CHECK(tracker.history().size() <= tracker.maxHistory());
    }

    // Ring contains only the most recent 6 cues from the final cycle.
    CHECK(tracker.history().size() == 6);
    const std::string histText = formatShellAudioCueHistory(tracker.history());
    CHECK(histText.find("HuntRestarted(restart_ring_01)") != std::string::npos);
    CHECK(histText.find("StateEnterLoading(Loading) -> HuntRestarted(restart_ring_01)") != std::string::npos);
    CHECK(histText.find("StateEnterLiveHunt") != std::string::npos);
}

void testWin32WheelRemainderResetsOnKillFocusAndCaptureChanged() {
    using namespace pp::app;

    auto packWheel = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(static_cast<std::uint16_t>(delta)) << 16;
    };

    // 1. Win32WindowPump: WM_KILLFOCUS and WM_CAPTURECHANGED clear fractional wheel remainder.
    {
        Win32WindowPump pump;
        CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0u, 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);

        // Accumulate +60 (half of WHEEL_DELTA=120).
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 60);
        auto snap = pump.consumeFrameInput();
        CHECK(!snap.hasMouse(AppMouseBtn::WheelUp));
        CHECK(!snap.hasMouse(AppMouseBtn::WheelDown));

        // WM_KILLFOCUS clears remainder and drops focus.
        CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0u, 0).handled);
        CHECK(!pump.isFocused());
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);

        // Refocus and add another +60: must NOT combine with stale remainder to pulse WheelUp.
        CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0u, 0).handled);
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 60);
        snap = pump.consumeFrameInput();
        CHECK(!snap.hasMouse(AppMouseBtn::WheelUp));

        // Flip direction to -60, hold 'W', then send WM_CAPTURECHANGED.
        CHECK(pump.dispatchMessage(win32_msg::kKeyDown, static_cast<std::uintptr_t>('W'), 0).handled);
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(-60), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == -60);
        CHECK(pump.dispatchMessage(win32_msg::kCaptureChanged, 0u, 0).handled);
        CHECK(pump.isFocused());
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);

        // Another -60 must NOT pulse WheelDown, while held 'W' stays down.
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(-60), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == -60);
        snap = pump.consumeFrameInput();
        CHECK(snap.focused);
        CHECK(snap.hasKey(AppKey::W));
        CHECK(!snap.hasMouse(AppMouseBtn::WheelDown));

        // Full +120 notch pulses WheelUp cleanly.
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(120), 0).handled);
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
        snap = pump.consumeFrameInput();
        CHECK(snap.hasMouse(AppMouseBtn::WheelUp));
    }

    // 2. AppShellWin32Host forwarding preserves the same reset invariants.
    {
        AppShellWin32Host host;
        CHECK(host.dispatchWindowMessage(win32_msg::kSetFocus, 0u, 0).handled);
        CHECK(host.dispatchWindowMessage(win32_msg::kMouseWheel, packWheel(80), 0).handled);
        CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 80);

        CHECK(host.dispatchWindowMessage(win32_msg::kCaptureChanged, 0u, 0).handled);
        CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 0);
        CHECK(host.windowPump().isFocused());

        CHECK(host.dispatchWindowMessage(win32_msg::kMouseWheel, packWheel(-80), 0).handled);
        CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == -80);

        CHECK(host.dispatchWindowMessage(win32_msg::kKillFocus, 0u, 0).handled);
        CHECK(host.windowPump().accumulator().wheelDeltaRemainder() == 0);
        CHECK(!host.windowPump().isFocused());
    }
}

void testSettingsPresetSwitchWhileDirtyAndResetFromCompetitive() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);

    // Commit HighRefreshCompetitive as the baseline.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(formatSettingsDiffCompact(model).empty());
    CHECK(shell.display().refreshHz == 240);
    CHECK(!shell.display().vsync);
    CHECK(approxEq(shell.display().verticalFovDegrees, 90.0f));

    // Switch to ControllerCouch while clean -> dirty with multi-field compact diff.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    const std::string couchSummary = formatSettingsDiffCompact(model, 0);
    CHECK(!couchSummary.empty());
    CHECK(couchSummary.find("changes") != std::string::npos);
    const std::string couchDiff = model.diffSummaryLine(10);
    CHECK(couchDiff.find("display.refresh_hz:240->60") != std::string::npos);
    CHECK(couchDiff.find("display.vsync:false->true") != std::string::npos);
    CHECK(couchDiff.find("display.cl_fov:90.0->68.0") != std::string::npos);
    CHECK(couchDiff.find("input.toggle_crouch:false->true") != std::string::npos);

    // Switch back to HighRefreshCompetitive while dirty: display/toggle keys match
    // committed competitive values again, while deadzones inherited from working()
    // remain dirty (HighRefreshCompetitive preserves custom deadzones).
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    const std::string residualDiff = model.diffSummaryLine(10);
    CHECK(residualDiff.find("display.refresh_hz") == std::string::npos);
    CHECK(residualDiff.find("display.vsync") == std::string::npos);
    CHECK(residualDiff.find("display.cl_fov") == std::string::npos);
    CHECK(residualDiff.find("input.toggle_crouch") == std::string::npos);
    CHECK(residualDiff.find("input.move_deadzone") != std::string::npos);
    CHECK(residualDiff.find("input.look_deadzone") != std::string::npos);

    // Switch to ControllerCouch again, then resetWorkingToDefaults() -> dirty relative to committed competitive.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    model.resetWorkingToDefaults();
    CHECK(model.isDirty());
    const std::string defaultCount = formatSettingsDiffCompact(model, 0);
    CHECK(!defaultCount.empty());
    CHECK(defaultCount != "0 changes");
    const std::string defaultDiff = model.diffSummaryLine(10);
    CHECK(defaultDiff.find("display.refresh_hz:240->") != std::string::npos);
    CHECK(defaultDiff.find("display.vsync:false->true") != std::string::npos);
    CHECK(defaultDiff.find("display.cl_fov:90.0->") != std::string::npos);

    // revert() restores committed HighRefreshCompetitive values cleanly.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(formatSettingsDiffCompact(model).empty());
    CHECK(model.working().display.refreshHz == 240);
    CHECK(!model.working().display.vsync);
    CHECK(approxEq(model.working().display.verticalFovDegrees, 90.0f));
}

void testShellHostCliDisplayOverridesPersistAcrossReload() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_cli_persist_reload.ini";
    std::error_code ec;
    fs::remove(iniPath, ec);
    const std::string iniStr = iniPath.string();

    // First session: override --fov, --refresh, --no-vsync and persist on shutdown.
    {
        ShellHostSession host{};
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--fov", "85.5",
            "--refresh", "144",
            "--no-vsync",
        };
        const auto start = initializeShellHost(host, 8, argv);
        CHECK(start.ok && !start.exitEarly);
        CHECK(!start.loadedSettings);
        CHECK(host.controller.shell().display().refreshHz == 144);
        CHECK(!host.controller.shell().display().vsync);
        CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 85.5f, 1e-4));
        CHECK(shutdownShellHost(host, true));
        CHECK(fs::exists(iniPath));
    }

    // Second session: reload with no display overrides; all three persisted values match.
    {
        ShellHostSession reloaded{};
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
        };
        const auto start = initializeShellHost(reloaded, 3, argv);
        CHECK(start.ok && !start.exitEarly);
        CHECK(start.loadedSettings);
        CHECK(reloaded.controller.shell().display().refreshHz == 144);
        CHECK(!reloaded.controller.shell().display().vsync);
        CHECK(approxEq(reloaded.controller.shell().display().verticalFovDegrees, 85.5f, 1e-4));
        CHECK(start.startupSummary.find("144Hz") != std::string::npos);
        CHECK(shutdownShellHost(reloaded, false));
    }

    // Third session: override --vsync true and --refresh 240, persist again, then reload.
    {
        ShellHostSession host{};
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--refresh", "240",
            "--vsync",
            "--fov", "92",
        };
        const auto start = initializeShellHost(host, 8, argv);
        CHECK(start.ok && !start.exitEarly);
        CHECK(start.loadedSettings);
        CHECK(host.controller.shell().display().refreshHz == 240);
        CHECK(host.controller.shell().display().vsync);
        CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 92.0f, 1e-4));
        CHECK(shutdownShellHost(host, true));
    }

    {
        ShellHostSession finalHost{};
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
        };
        const auto start = initializeShellHost(finalHost, 3, argv);
        CHECK(start.ok && !start.exitEarly);
        CHECK(start.loadedSettings);
        CHECK(finalHost.controller.shell().display().refreshHz == 240);
        CHECK(finalHost.controller.shell().display().vsync);
        CHECK(approxEq(finalHost.controller.shell().display().verticalFovDegrees, 92.0f, 1e-4));
        CHECK(shutdownShellHost(finalHost, false));
    }

    fs::remove(iniPath, ec);
}

void testLoadingCoordinatorMultiStageFailureRecoveryAudioCues() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};
    ContractCatalogEntry entry{};
    entry.selection.contractId = "load_stage_recovery_01";
    entry.selection.title = "Stage Recovery Hunt";
    entry.selection.zoneFile = "recovery.z";

    ShellSessionDriver driver;
    driver.setAutoBeginLoadOnEnter(false);
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(16);
    tracker.reset(driver);

    // Enter Loading and begin ZoneGeometry explicitly.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.loader().begin(driver.controller(), "Loading geometry"));
    auto s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto cues = tracker.collectAndRecord(driver, s);
    CHECK(formatShellAudioCueHistory(cues).find("StateEnterLoading(Loading)") != std::string::npos);
    CHECK(formatShellAudioCueHistory(cues).find("LoadStageAdvanced(ZoneGeometry)") != std::string::npos);

    // Advance to CatalogAssets.
    CHECK(driver.loader().advanceStage(driver.controller()));
    CHECK(driver.loader().stage() == LoadStage::CatalogAssets);
    s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collectAndRecord(driver, s);
    CHECK(cues.size() == 1);
    CHECK(cues[0].id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(cues[0].detail == "CatalogAssets");

    // Advance to SessionEntities, then fail with a specific detail string.
    CHECK(driver.loader().advanceStage(driver.controller()));
    CHECK(driver.loader().stage() == LoadStage::SessionEntities);
    s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collectAndRecord(driver, s);
    CHECK(cues.size() == 1);
    CHECK(cues[0].id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(cues[0].detail == "SessionEntities");

    CHECK(driver.failLoad("missing entity prefab"));
    s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collectAndRecord(driver, s);
    const std::string failHist = formatShellAudioCueHistory(cues);
    CHECK(failHist.find("StateEnterBriefing(ContractBriefing)") != std::string::npos);
    CHECK(failHist.find("LoadFailed(missing entity prefab)") != std::string::npos);
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);

    // Retry from ContractBriefing through all stages to LiveHunt.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.loader().begin(driver.controller()));
    s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, s);

    // CatalogAssets -> SessionEntities -> Finalize -> Completed.
    for (LoadStage expected : {LoadStage::CatalogAssets, LoadStage::SessionEntities, LoadStage::Finalize}) {
        CHECK(driver.loader().advanceStage(driver.controller()));
        CHECK(driver.loader().stage() == expected);
        s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        cues = tracker.collectAndRecord(driver, s);
        CHECK(cues.size() == 1);
        CHECK(cues[0].id == ShellAudioCueId::LoadStageAdvanced);
        CHECK(cues[0].detail == loadStageName(expected));
    }

    CHECK(driver.loader().advanceStage(driver.controller()));
    CHECK(driver.loader().stage() == LoadStage::Completed);
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    s = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    cues = tracker.collectAndRecord(driver, s);
    const std::string completeHist = formatShellAudioCueHistory(cues);
    CHECK(completeHist.find("StateEnterLiveHunt(LiveHunt)") != std::string::npos);
    CHECK(completeHist.find("LoadCompleted(Load complete)") != std::string::npos);

    const std::string fullHist = formatShellAudioCueHistory(tracker.history());
    CHECK(fullHist.find("LoadFailed(missing entity prefab)") != std::string::npos);
    CHECK(fullHist.find("LoadStageAdvanced(Finalize)") != std::string::npos);
    CHECK(fullHist.find("LoadCompleted(Load complete)") != std::string::npos);
}

void testMainMenuSettingsOverlayEscapePreservesContractAndBlurResetsNav() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};
    ContractCatalogEntry c0{};
    c0.selection.contractId = "mm_c0";
    c0.selection.title = "First Hunt";
    c0.selection.zoneFile = "z0.z";
    ContractCatalogEntry c1{};
    c1.selection.contractId = "mm_c1";
    c1.selection.title = "Second Hunt";
    c1.selection.zoneFile = "z1.z";

    ShellController ctrl;
    ctrl.setCatalog({c0, c1});
    CHECK(ctrl.browsedContractIndex() == 0);
    CHECK(ctrl.browseContractNext());
    CHECK(ctrl.browsedContractIndex() == 1);
    CHECK(ctrl.browsedContract() != nullptr);
    CHECK(ctrl.browsedContract()->selection.contractId == "mm_c1");

    // Open MainMenu settings overlay via activateMenuItemId("settings").
    CHECK(ctrl.activateMenuItemId("settings"));
    CHECK(ctrl.isSettingsOpen());
    CHECK(ctrl.shell().router().state() == AppState::MainMenu);
    CHECK(ctrl.browsedContractIndex() == 1);

    // Hold Confirm/Down during focus loss: edge tracker must reset so refocus doesn't misfire.
    RawFrameInput blurDown{};
    blurDown.focused = false;
    blurDown.setKey(AppKey::Down, true);
    blurDown.setKey(AppKey::Enter, true);
    const auto rBlur = ctrl.advanceFrame(1.0 / 60.0, blurDown, noop);
    CHECK(rBlur.stateAfter == AppState::MainMenu);
    CHECK(rBlur.activatedItemId.empty());
    CHECK(!rBlur.cancelled);
    CHECK(ctrl.isSettingsOpen());
    CHECK(ctrl.browsedContractIndex() == 1);

    // Neutral focused frame resets baseline; no spurious confirm/cancel.
    const auto rNeutral = ctrl.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    CHECK(rNeutral.stateAfter == AppState::MainMenu);
    CHECK(rNeutral.activatedItemId.empty());
    CHECK(!rNeutral.cancelled);
    CHECK(ctrl.isSettingsOpen());

    // Press Escape to close the settings overlay; active browsed contract stays at index 1 ("mm_c1").
    RawFrameInput escIn{};
    escIn.focused = true;
    escIn.setKey(AppKey::Escape, true);
    const auto rEsc = ctrl.advanceFrame(1.0 / 60.0, escIn, noop);
    CHECK(rEsc.stateAfter == AppState::MainMenu);
    CHECK(rEsc.cancelled);
    CHECK(!ctrl.isSettingsOpen());
    CHECK(ctrl.browsedContractIndex() == 1);
    CHECK(ctrl.browsedContract() != nullptr);
    CHECK(ctrl.browsedContract()->selection.contractId == "mm_c1");

    // Confirming "select_contract" still enters ContractBriefing for the preserved contract "mm_c1".
    CHECK(ctrl.activateMenuItemId("select_contract"));
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
    CHECK(ctrl.shell().router().selectedContract().contractId == "mm_c1");
}

void testShellSessionDriverMainMenuSettingsCancelAndResetToMainMenu() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};
    ContractCatalogEntry entry{};
    entry.selection.contractId = "mm_dirty_01";
    entry.selection.title = "Dirty Settings Hunt";
    entry.selection.zoneFile = "dirty.z";

    ShellSessionDriver driver;
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    // Baseline shell state on MainMenu.
    const float baseFov = driver.controller().shell().display().verticalFovDegrees;
    const float baseYawSens = driver.controller().shell().controls().settings().mouseYawDegPerCount;
    const float basePitchSens = driver.controller().shell().controls().settings().mousePitchDegPerCount;
    const bool baseInvert = driver.controller().shell().controls().settings().invertMouseY;

    // 1. Open MainMenu settings overlay, dirty working copy, then cancel via Escape.
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    driver.settingsModel().setVerticalFovDegrees(baseFov + 12.0f);
    driver.settingsModel().setMouseSensitivity(baseYawSens + 0.05f, basePitchSens + 0.05f);
    driver.settingsModel().setInvertMouseY(!baseInvert);
    CHECK(driver.settingsModel().isDirty());

    // Advance one neutral frame while overlay is open: dirty edits remain intact.
    const auto openRep = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    CHECK(openRep.settingsDirty);
    CHECK(driver.controller().isSettingsOpen());

    // Cancel via MenuNav Escape: overlay closes, dirty edits auto-revert & resync.
    RawFrameInput esc{};
    esc.focused = true;
    esc.setKey(AppKey::Escape, true);
    const auto cancelRep = driver.advanceFrame(1.0 / 60.0, esc, noop);
    CHECK(cancelRep.controller.cancelled);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(cancelRep.settingsSynced);
    CHECK(!cancelRep.settingsDirty);
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, baseFov, 1e-4));
    CHECK(approxEq(driver.controller().shell().controls().settings().mouseYawDegPerCount, baseYawSens, 1e-4));
    CHECK(approxEq(driver.controller().shell().controls().settings().mousePitchDegPerCount, basePitchSens, 1e-4));
    CHECK(driver.controller().shell().controls().settings().invertMouseY == baseInvert);

    // 2. Re-open MainMenu settings, apply edits, verify shell resyncs cleanly.
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(baseFov + 7.5f);
    driver.settingsModel().setInvertMouseY(!baseInvert);
    CHECK(driver.settingsModel().isDirty());
    CHECK(driver.applySettings());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, baseFov + 7.5f, 1e-4));
    CHECK(driver.controller().shell().controls().settings().invertMouseY == !baseInvert);

    // 3. Enter PauseMenu settings overlay, dirty edits, then resetToMainMenu().
    //    Committed applied settings remain, unsaved overlay edits are discarded.
    driver.controller().closeSettings();
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(baseFov + 25.0f);
    driver.settingsModel().setMouseSensitivity(baseYawSens + 0.2f, basePitchSens + 0.2f);
    CHECK(driver.settingsModel().isDirty());

    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, baseFov + 7.5f, 1e-4));
    CHECK(approxEq(driver.controller().shell().controls().settings().mouseYawDegPerCount, baseYawSens, 1e-4));
    CHECK(approxEq(driver.controller().shell().controls().settings().mousePitchDegPerCount, basePitchSens, 1e-4));
    CHECK(driver.controller().shell().controls().settings().invertMouseY == !baseInvert);
}

void testWin32DisplayChangeThenDpiChangedInPauseMenuPreservesStateAndFocus() {
    using namespace pp::app;

    auto packU16Pair = [](std::uint16_t lo, std::uint16_t hi) -> std::uintptr_t {
        return static_cast<std::uintptr_t>((static_cast<std::uint32_t>(hi) << 16) | lo);
    };
    auto noop = [](double, const FrameInputSnapshot&) {};

    ContractCatalogEntry entry{};
    entry.selection.contractId = "pause_disp_dpi";
    entry.selection.title = "Pause Display DPI";
    entry.selection.zoneFile = "dpi.z";

    AppShellWin32Host host;
    const char* argv[] = {"app_shell_pause_dpi", "--refresh", "144", "--no-vsync"};
    CHECK(host.startup(4, argv).ok);
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
    CHECK(host.windowPump().isFocused());
    CHECK(host.windowDpi() == kWin32DefaultDpi);

    // Queue WM_DISPLAYCHANGE followed by WM_DPICHANGED while paused and focused.
    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange,
        32,
        static_cast<std::intptr_t>(packU16Pair(2560, 1440)));
    CHECK(dispRes.handled && dispRes.displayChanged);
    CHECK(dispRes.width == 2560 && dispRes.height == 1440);

    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged,
        packU16Pair(144, 144),
        0);
    CHECK(dpiRes.handled && dpiRes.dpiChanged);
    CHECK(dpiRes.dpiX == 144 && dpiRes.dpiY == 144);

    // Step one frame: diagnostics capture both transitions, PauseMenu & focus stay intact.
    const auto rep = host.stepFrame(1.0 / 144.0, 0.004, noop);
    CHECK(rep.displayChanged);
    CHECK(rep.displayChangeWidth == 2560 && rep.displayChangeHeight == 1440);
    CHECK(rep.dpiChanged);
    CHECK(rep.prevDpi == 96 && rep.dpiX == 144 && rep.dpiY == 144);
    CHECK(rep.session.controller.stateAfter == AppState::PauseMenu);
    CHECK(rep.session.controller.frame.stepsExecuted == 0);
    CHECK(host.windowPump().isFocused());
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    const std::string diag = host.formatFrameDiagnostics(rep, PromptDeviceFamily::KeyboardMouse);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
    CHECK(diag.find("PauseMenu") != std::string::npos);

    // Next frame clears single-frame flags while keeping DPI, PauseMenu, and focus.
    const auto next = host.stepFrame(1.0 / 144.0, 0.004, noop);
    CHECK(!next.displayChanged);
    CHECK(!next.dpiChanged);
    CHECK(next.session.controller.stateAfter == AppState::PauseMenu);
    CHECK(host.windowPump().isFocused());
    CHECK(host.windowDpi() == 144);
    const std::string nextDiag = host.formatFrameDiagnostics(next, PromptDeviceFamily::KeyboardMouse);
    CHECK(nextDiag.find("displayChanged=") == std::string::npos);
    CHECK(nextDiag.find("dpi=") == std::string::npos);
}

void testFieldSessionBridgeExtremeDtClampAndZoomSensitivityAcrossPause() {
    using namespace pp::app;

    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "bridge_dt_zoom_pause";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 500;
    sCfg.mission.objectives.push_back(obj);

    ContractSelection contract{};
    contract.contractId = "bridge_dt_zoom_pause";
    contract.title = "DT Zoom Pause";
    contract.zoneFile = "dtzoom.zon";

    AppShell shell;
    DisplayConfig disp = shell.display();
    disp.refreshHz = 240;
    disp.vsync = false;
    shell.setDisplay(disp);
    shell.clock().reset();

    pp::GroundWalkState walk{};
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());
    CHECK(shell.router().selectContract(contract) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    // Step once in Loading to consume the startLoad() release flag.
    advanceAppShellWithFieldSession(
        shell, walk, session, 1.0 / 240.0, RawFrameInput{}, flatSampler);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    // 1. Extreme dt spike (5.0s) is clamped to maxFrameDtSeconds / maxStepsPerFrame.
    RawFrameInput spikeIn{};
    spikeIn.focused = true;
    spikeIn.mouseDeltaX = 12.0f;
    const auto spikeRes = advanceAppShellWithFieldSession(
        shell, walk, session, 5.0, spikeIn, flatSampler, pp::GroundWalkConfig{}, false, false, 0.0f);
    CHECK(spikeRes.frame.state == AppState::LiveHunt);
    CHECK(spikeRes.frame.clampedDtSeconds <= shell.clock().config().maxFrameDtSeconds + 1e-9);
    CHECK(spikeRes.frame.stepsExecuted <= shell.clock().config().maxStepsPerFrame);
    CHECK(spikeRes.frame.interpolationAlpha >= 0.0);
    CHECK(spikeRes.frame.interpolationAlpha < 1.0);
    CHECK(spikeRes.steppedSessionThisFrame);

    // 2. Compare unzoomed look sensitivity vs zoomed look sensitivity across PauseMenu round-trip.
    const float yawAfterSpike = walk.yaw;
    RawFrameInput lookUnzoomed{};
    lookUnzoomed.focused = true;
    lookUnzoomed.mouseDeltaX = 20.0f;
    const auto unzoomRes = advanceAppShellWithFieldSession(
        shell, walk, session, 1.0 / 60.0, lookUnzoomed, flatSampler, pp::GroundWalkConfig{}, false, false, 0.0f);
    CHECK(unzoomRes.walkedThisFrame);
    const float unzoomedDeltaYaw = std::fabs(walk.yaw - yawAfterSpike);
    CHECK(unzoomedDeltaYaw > 1e-5f);

    // Pause and verify zero fixed steps and delta drop.
    const float yawBeforePause = walk.yaw;
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    pauseIn.mouseDeltaX = 60.0f;
    const auto pauseRes = advanceAppShellWithFieldSession(
        shell, walk, session, 1.0 / 60.0, pauseIn, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
    CHECK(pauseRes.frame.state == AppState::PauseMenu);
    CHECK(!pauseRes.steppedSessionThisFrame);
    CHECK(approxEq(walk.yaw, yawBeforePause, 1e-5f));

    // Resume (release edge consumes mouse delta safely).
    RawFrameInput resumeIn{};
    resumeIn.focused = true;
    resumeIn.setKey(AppKey::Escape, true);
    resumeIn.mouseDeltaX = 40.0f;
    const auto resumeRes = advanceAppShellWithFieldSession(
        shell, walk, session, 1.0 / 60.0, resumeIn, flatSampler, pp::GroundWalkConfig{}, false, false, 0.0f);
    CHECK(resumeRes.frame.state == AppState::LiveHunt);
    CHECK(resumeRes.frame.inputReleased);
    CHECK(approxEq(walk.yaw, yawBeforePause, 1e-5f));

    // Post-resume frame applies identical zoom-scaled sensitivity cleanly.
    const float yawAfterResume = walk.yaw;
    const auto postRes = advanceAppShellWithFieldSession(
        shell, walk, session, 1.0 / 60.0, lookUnzoomed, flatSampler, pp::GroundWalkConfig{}, false, false, 0.0f);
    CHECK(postRes.walkedThisFrame);
    const float postResumeDeltaYaw = std::fabs(walk.yaw - yawAfterResume);
    CHECK(approxEq(postResumeDeltaYaw, unzoomedDeltaYaw, 1e-5f));
}

void testShellHostMalformedAndOutOfRangeIniSanitizedBeforePresetAndCli() {
    using namespace pp::app;

    const std::filesystem::path tmpPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_oob_ini_sanitize.ini";
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    // 1. Out-of-range numeric INI values (cl_fov, refreshHz, mouseYaw/PitchDegPerCount)
    //    are sanitized cleanly before CLI / preset overrides apply.
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        ofs << "version=1\n"
            << "[display]\n"
            << "width=1600\n"
            << "height=900\n"
            << "refreshHz=999\n"
            << "cl_fov=250.0\n"
            << "nearClip=-5.0\n"
            << "[sensitivity]\n"
            << "mouseYawDegPerCount=99.0\n"
            << "mousePitchDegPerCount=-2.0\n"
            << "scopeZoomSensMultiplier=5.0\n"
            << "broken_line_without_equals\n";
        ofs.close();

        const std::string iniStr = tmpPath.string();
        const char* argv[] = {"app_shell", "--settings", iniStr.c_str(), "--headless"};
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 4, argv);
        CHECK(res.ok && !res.exitEarly && res.loadedSettings);
        // Resolution preserved from INI; out-of-range values clamped to valid bounds.
        CHECK(host.controller.shell().display().width == 1600);
        CHECK(host.controller.shell().display().height == 900);
        CHECK(host.controller.shell().display().refreshHz == 500);
        CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 120.0, 1e-4));
        CHECK(approxEq(host.controller.shell().display().nearClip, 0.01, 1e-5));
        CHECK(approxEq(host.controller.shell().controls().settings().mouseYawDegPerCount, 2.0, 1e-5));
        CHECK(approxEq(host.controller.shell().controls().settings().mousePitchDegPerCount, 0.005, 1e-5));
        CHECK(approxEq(host.controller.shell().controls().settings().scopeZoomSensMultiplier, 1.0, 1e-5));
    }

    // 2. Non-finite / malformed string values are rejected at parse time while valid
    //    --preset and --fov / --refresh CLI overrides apply cleanly on top.
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        ofs << "version=1\n"
            << "[display]\n"
            << "width=1920\n"
            << "height=1080\n"
            << "refreshHz=not_a_number\n"
            << "cl_fov=nan\n"
            << "[sensitivity]\n"
            << "mouseYawDegPerCount=inf\n"
            << "mousePitchDegPerCount=0.0001\n";
        ofs.close();

        const std::string iniStr = tmpPath.string();
        AppSettings parsedOnly{};
        const auto parseRes = loadAppSettingsFile(iniStr, parsedOnly);
        CHECK(parseRes.ok);
        const AppSettings sanitizedOnly = sanitizeAppSettings(parsedOnly);
        CHECK(approxEq(sanitizedOnly.sensitivity.mousePitchDegPerCount, 0.005, 1e-5));

        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--refresh", "144",
            "--fov", "82",
            "--headless"
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 10, argv);
        CHECK(res.ok && !res.exitEarly && res.loadedSettings);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(host.controller.shell().display().width == 1920);
        CHECK(host.controller.shell().display().height == 1080);
        CHECK(host.controller.shell().display().refreshHz == 144);
        CHECK(approxEq(host.controller.shell().display().verticalFovDegrees, 82.0, 1e-4));
        CHECK(approxEq(host.controller.shell().controls().settings().mouseYawDegPerCount, 0.018, 1e-5));
        CHECK(approxEq(host.controller.shell().controls().settings().mousePitchDegPerCount, 0.018, 1e-5));
        CHECK(!host.controller.shell().display().vsync);
        CHECK(!host.controller.shell().controls().settings().autoReload);
        CHECK(res.startupSummary.find("res=1920x1080@144Hz") != std::string::npos);
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
    }

    std::filesystem::remove(tmpPath, ec);
}

void testWin32PumpHighDpiWheelWithSysKeyAltAcrossKillFocus() {
    using namespace pp::app;

    auto packWheel = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            static_cast<std::uint32_t>(static_cast<std::uint16_t>(delta)) << 16);
    };

    Win32WindowPump pump;
    AppShell shell;
    CHECK(shell.controls().activeWeaponSlot() == 1);

    // 1. Sub-notch high-DPI wheel ticks accumulate while WM_SYSKEYDOWN holds W.
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 'W', 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0).handled);
    CHECK(pump.accumulator().wheelDeltaRemainder() == 60);
    const RawFrameInput r1 = pump.consumeFrameInput();
    CHECK(r1.hasKey(AppKey::W));
    CHECK(!r1.hasMouse(AppMouseBtn::WheelUp));
    const FrameInputSnapshot s1 = shell.controls().update(r1, 1.0 / 60.0, true, 1.0f);
    CHECK(s1.activeWeaponSlot == 1);

    // 2. Completing the notch cycles slot 1 -> 2, and WM_SYSKEYUP releases W cleanly.
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyUp, 'W', 0).handled);
    CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
    const RawFrameInput r2 = pump.consumeFrameInput();
    CHECK(!r2.hasKey(AppKey::W));
    CHECK(r2.hasMouse(AppMouseBtn::WheelUp));
    const FrameInputSnapshot s2 = shell.controls().update(r2, 1.0 / 60.0, true, 1.0f);
    CHECK(s2.activeWeaponSlot == 2);

    // 3. Partial wheel remainder + WM_SYSKEYDOWN digit key interrupted by WM_KILLFOCUS
    //    must release both the syskey and wheel remainder, keeping weapon slot at 2.
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, '4', 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(80), 0).handled);
    CHECK(pump.accumulator().wheelDeltaRemainder() == 80);
    CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0, 0).handled);
    CHECK(!pump.isFocused());
    CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
    const RawFrameInput rBlur = pump.consumeFrameInput();
    CHECK(!rBlur.focused);
    CHECK(!rBlur.hasKey(AppKey::Digit4));
    CHECK(!rBlur.hasMouse(AppMouseBtn::WheelUp));
    const FrameInputSnapshot sBlur = shell.controls().update(rBlur, 1.0 / 60.0, true, 1.0f);
    CHECK(sBlur.activeWeaponSlot == 2);

    // 4. Regain focus and send a 60-unit wheel tick: must NOT fire using stale +80 remainder.
    CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0, 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0).handled);
    CHECK(pump.accumulator().wheelDeltaRemainder() == 60);
    const RawFrameInput rRefocus = pump.consumeFrameInput();
    CHECK(rRefocus.focused);
    CHECK(!rRefocus.hasMouse(AppMouseBtn::WheelUp));
    const FrameInputSnapshot sRefocus = shell.controls().update(rRefocus, 1.0 / 60.0, true, 1.0f);
    CHECK(sRefocus.activeWeaponSlot == 2);
}

void testZoneWalkFieldBridgeResumeDropsEdgesAndPreservesAlpha144Hz() {
    using namespace pp::app;

    auto makeZoneWalk = []() -> pp::ZoneWalkSession {
        std::vector<char> bytes;
        auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
        auto pushU16 = [&](std::uint16_t v) {
            pushU8(static_cast<std::uint8_t>(v & 0xFFu));
            pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        };
        auto pushU32 = [&](std::uint32_t v) {
            pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
            pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
        };
        auto pushF32 = [&](float v) {
            std::uint32_t bits = 0u;
            std::memcpy(&bits, &v, sizeof(bits));
            pushU32(bits);
        };
        auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
        auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

        pushRaw("SMAP", 4u);
        pushU16(0x0202u);
        pushU32(1u); pushU32(1u);
        pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(14u); pushU32(0u);
        const char psName[] = "PlayerStart";
        pushU16(5u); pushU32(66u); pushU32(1u);
        pushU16(11u); pushRaw(psName, 11u);
        pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
        pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(29u);
        pushU16(7u); pushU32(4u); pushU32(0u);
        pushU16(10u); pushU32(4u); pushU32(0u);
        pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
        pushU16(13u); pushU32(4u); pushU32(0u);
        pushU16(15u); pushU32(4u); pushU16(0u);
        pushU16(16u); pushU32(4u); pushU32(0u);
        pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
        pushU16(20u); pushU32(1u); pushU8(0u);
        pushU16(21u); pushU32(1u); pushU8(0u);
        pushU16(22u); pushU32(0u); pushU32(0u);
        pushU16(23u); pushU32(4u); pushU32(0u);
        pushU8(2u);

        pp::Reader reader(bytes);
        pp::ZoneMap map(reader);
        map.vertices = {
            {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
        };
        pp::ZoneMap::Triangle t0{};
        t0.code = 0x07u;
        t0.vertices = {0u, 2u, 1u};
        pp::ZoneMap::Triangle t1{};
        t1.code = 0x07u;
        t1.vertices = {0u, 3u, 2u};
        map.triangles = {t0, t1};

        pp::ZoneWalkSamplerOptions sOpts{};
        sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
        pp::ZonePlayerStartInfo start{};
        start.found = true;
        start.x = 50.0f;
        start.z = 50.0f;
        start.yawRadians = 0.0f;
        pp::ZoneWalkOptions wOpts{};
        wOpts.sampler = sOpts;
        wOpts.syncBoundsFromSampler = false;
        return pp::ZoneWalkSession(std::move(sampler), start, wOpts);
    };

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "zw_resume_144";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 100;
    sCfg.mission.objectives.push_back(obj);

    AppShell shell;
    DisplayConfig disp = shell.display();
    disp.refreshHz = 144;
    disp.vsync = false;
    shell.setDisplay(disp);
    shell.clock().reset();

    pp::ZoneWalkSession zw = makeZoneWalk();
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());
    CHECK(shell.router().selectContract(ContractSelection{"zw_resume_144", "ZW Resume 144", "flat.z"}) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    // Step once in Loading to consume the startLoad() release edge.
    advanceAppShellWithZoneWalkSession(shell, zw, session, 1.0 / 144.0, RawFrameInput{});
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    // 1. Run 12 frames at 144 Hz confirming interpolation alpha stays strictly within [0, 1).
    const double dt144 = 1.0 / 144.0;
    for (int i = 0; i < 12; ++i) {
        const auto r = advanceAppShellWithZoneWalkSession(
            shell, zw, session, dt144, RawFrameInput{}, false, false, 0.0f);
        CHECK(r.frame.state == AppState::LiveHunt);
        CHECK(r.frame.interpolationAlpha >= 0.0);
        CHECK(r.frame.interpolationAlpha < 1.0);
    }

    // 2. Pause with stale look/reload/zoomDelta injected.
    const float yawBeforePause = zw.controller().state().yaw;
    const float zoomBeforePause = session.weaponState().effectiveZoom;
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    pauseIn.setKey(AppKey::R, true);
    pauseIn.mouseDeltaX = 36.0f;
    pauseIn.mouseDeltaY = -18.0f;
    const auto rPause = advanceAppShellWithZoneWalkSession(
        shell, zw, session, dt144, pauseIn, false, false, 2.0f);
    CHECK(rPause.frame.state == AppState::PauseMenu);
    CHECK(!rPause.walkedThisFrame);
    CHECK(!rPause.steppedSessionThisFrame);
    CHECK(approxEq(zw.controller().state().yaw, yawBeforePause, 1e-6));
    CHECK(approxEq(session.weaponState().effectiveZoom, zoomBeforePause, 1e-6));

    // 3. Resume edge with stale look/reload/zoomDelta: release edge drops all three cleanly.
    RawFrameInput resumeIn{};
    resumeIn.focused = true;
    resumeIn.setKey(AppKey::Escape, true);
    resumeIn.setKey(AppKey::R, true);
    resumeIn.mouseDeltaX = 48.0f;
    resumeIn.mouseDeltaY = -24.0f;
    const auto rResume = advanceAppShellWithZoneWalkSession(
        shell, zw, session, dt144, resumeIn, false, false, 3.0f);
    CHECK(rResume.frame.state == AppState::LiveHunt);
    CHECK(rResume.frame.inputReleased);
    CHECK(approxEq(zw.controller().state().yaw, yawBeforePause, 1e-6));
    CHECK(approxEq(session.weaponState().effectiveZoom, zoomBeforePause, 1e-6));
    CHECK(rResume.frame.interpolationAlpha >= 0.0);
    CHECK(rResume.frame.interpolationAlpha < 1.0);
}

void testShellHostShutdownPersistRefusesWhenDisabledOrEmptyPath() {
    using namespace pp::app;

    const std::filesystem::path tmpPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_shutdown_persist_guard.ini";
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    // Seed baseline INI file.
    AppSettings baseline{};
    baseline.display.width = 1280;
    baseline.display.height = 720;
    baseline.display.refreshHz = 60;
    baseline.display.verticalFovDegrees = 60.0;
    baseline.sensitivity.mouseYawDegPerCount = 0.05f;
    CHECK(saveAppSettingsFile(tmpPath.string(), baseline));

    const std::string iniStr = tmpPath.string();

    // 1. persistSettings=false refuses to overwrite INI while still exiting cleanly.
    {
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--width", "2560",
            "--height", "1440",
            "--refresh", "240",
            "--fps-cap", "165",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 13, argv);
        CHECK(res.ok && !res.exitEarly && res.loadedSettings);
        CHECK(host.startup.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(host.startup.effectiveFpsCap == 165);
        CHECK(host.controller.shell().display().width == 2560);
        CHECK(host.controller.shell().display().height == 1440);
        CHECK(host.controller.shell().display().refreshHz == 240);

        CHECK(shutdownShellHost(host, false));
        CHECK(host.controller.shell().router().isExiting());

        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(iniStr, reloaded).ok);
        CHECK(reloaded.display.width == 1280);
        CHECK(reloaded.display.height == 720);
        CHECK(reloaded.display.refreshHz == 60);
        CHECK(approxEq(reloaded.sensitivity.mouseYawDegPerCount, 0.05, 1e-5));
    }

    // 2. Empty settings path with persistSettings=true returns true without touching tmpPath.
    {
        const char* argv[] = {
            "app_shell",
            "--preset", "controller_couch",
            "--fps-cap", "60",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 6, argv);
        CHECK(res.ok && !res.exitEarly && !res.loadedSettings);
        CHECK(host.startup.settingsPath.empty());
        CHECK(host.startup.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(host.startup.effectiveFpsCap == 60);

        CHECK(shutdownShellHost(host, true));
        CHECK(host.controller.shell().router().isExiting());

        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(iniStr, reloaded).ok);
        CHECK(reloaded.display.width == 1280);
        CHECK(reloaded.display.height == 720);
    }

    // 3. persistSettings=true with valid path persists CLI preset and display overrides.
    {
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--width", "2560",
            "--height", "1440",
            "--refresh", "240",
            "--fps-cap", "165",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 13, argv);
        CHECK(res.ok && !res.exitEarly && res.loadedSettings);

        const float expectedYaw =
            buildShellSettingsPreset(ShellSettingsPreset::HighRefreshCompetitive, baseline)
                .sensitivity.mouseYawDegPerCount;

        CHECK(shutdownShellHost(host, true));
        CHECK(host.controller.shell().router().isExiting());

        AppSettings reloaded{};
        CHECK(loadAppSettingsFile(iniStr, reloaded).ok);
        CHECK(reloaded.display.width == 2560);
        CHECK(reloaded.display.height == 1440);
        CHECK(reloaded.display.refreshHz == 240);
        CHECK(approxEq(reloaded.sensitivity.mouseYawDegPerCount, expectedYaw, 1e-5));
    }

    std::filesystem::remove(tmpPath, ec);
}

void testAudioCueFullLifecycleOrderingWithIdleHolds() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_lifecycle_01";
    entry.selection.title = "Cue Lifecycle Hunt";
    entry.selection.zoneFile = "flat.z";
    entry.selection.missionIndex = 0;
    driver.controller().setCatalog({entry});

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(64);
    tracker.reset(driver);

    const auto noop = [](double, const FrameInputSnapshot&) {};
    const auto holdIdle = [&](int frames) {
        for (int i = 0; i < frames; ++i) {
            const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
            const auto cues = tracker.collectAndRecord(driver, step);
            CHECK(cues.empty());
        }
    };

    // MainMenu idle hold emits zero cues.
    holdIdle(3);

    // MainMenu -> ContractBriefing.
    CHECK(driver.controller().selectCatalogContractById("cue_lifecycle_01"));
    driver.controller().syncAfterExternalTransition();
    {
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto cues = tracker.collectAndRecord(driver, step);
        CHECK(cues.size() == 1);
        CHECK(cues[0].id == ShellAudioCueId::StateEnterBriefing);
    }
    holdIdle(3);

    // ContractBriefing -> Loading (auto-starts ZoneGeometry stage).
    CHECK(driver.activateMenuItemId("start_hunt"));
    {
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto cues = tracker.collectAndRecord(driver, step);
        CHECK(cues.size() == 2);
        CHECK(cues[0].id == ShellAudioCueId::StateEnterLoading);
        CHECK(cues[1].id == ShellAudioCueId::LoadStageAdvanced);
    }
    holdIdle(2);

    // Loading -> LiveHunt.
    CHECK(driver.completeLoad());
    {
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto cues = tracker.collectAndRecord(driver, step);
        CHECK(cues.size() == 2);
        CHECK(cues[0].id == ShellAudioCueId::StateEnterLiveHunt);
        CHECK(cues[1].id == ShellAudioCueId::LoadCompleted);
    }
    holdIdle(4);

    // LiveHunt -> PauseMenu via Escape.
    {
        RawFrameInput esc{};
        esc.focused = true;
        esc.setKey(AppKey::Escape, true);
        const auto step = driver.advanceFrame(1.0 / 60.0, esc, noop);
        const auto cues = tracker.collectAndRecord(driver, step);
        CHECK(cues.size() == 1);
        CHECK(cues[0].id == ShellAudioCueId::StateEnterPauseMenu);
    }
    holdIdle(3);

    // PauseMenu -> TrophySummary.
    pp::HuntSummary summary{};
    summary.missionName = "Cue Lifecycle Hunt";
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    {
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        const auto cues = tracker.collectAndRecord(driver, step);
        CHECK(cues.size() == 1);
        CHECK(cues[0].id == ShellAudioCueId::StateEnterTrophySummary);
    }
    holdIdle(3);

    CHECK(formatShellAudioCueHistory(tracker.history(), false) ==
          "StateEnterBriefing -> StateEnterLoading -> LoadStageAdvanced -> "
          "StateEnterLiveHunt -> LoadCompleted -> StateEnterPauseMenu -> "
          "StateEnterTrophySummary");
}

void testSettingsRebindConflictClearingHudAndRevertLifecycle() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_rebind_01";
    entry.selection.title = "HUD Rebind Test";
    entry.selection.zoneFile = "flat.z";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractById("hud_rebind_01"));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    const auto findRow = [](const SettingsMenuModel& model, AppAction action) -> SettingsActionRow {
        for (const auto& row : model.actionRows()) {
            if (row.action == action) {
                return row;
            }
        }
        return SettingsActionRow{};
    };

    const ShellHudViewState liveBefore =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveBefore.weaponSlotBarText.find("1") != std::string::npos);
    CHECK(liveBefore.weaponSlotBarText.find("2") != std::string::npos);
    const std::string livePromptBefore = liveBefore.promptBarText;
    const std::string liveSlotBarBefore = liveBefore.weaponSlotBarText;

    // Enter PauseMenu and open settings overlay.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());

    // 1. Rebind with conflict (key + mouse) updates working copy & HUD diff/footer immediately,
    //    while committed promptBarText remains unchanged before apply().
    const RebindResult keyConflict =
        driver.settingsModel().rebindKeyWithReport(AppAction::Slot1, AppKey::Digit2, false);
    CHECK(keyConflict.ok);
    CHECK(!keyConflict.conflicts.empty());
    CHECK(keyConflict.conflicts[0].action == AppAction::Slot2);
    CHECK(findRow(driver.settingsModel(), AppAction::Slot1).binding.primaryKey == AppKey::Digit2);
    CHECK(findRow(driver.settingsModel(), AppAction::Slot2).binding.primaryKey == AppKey::None);

    const RebindResult mouseConflict =
        driver.settingsModel().rebindMouseWithReport(AppAction::SecondaryAim, AppMouseBtn::Left);
    CHECK(mouseConflict.ok);
    CHECK(!mouseConflict.conflicts.empty());
    CHECK(mouseConflict.conflicts[0].action == AppAction::PrimaryFire);
    CHECK(findRow(driver.settingsModel(), AppAction::SecondaryAim).binding.mouse == AppMouseBtn::Left);
    CHECK(findRow(driver.settingsModel(), AppAction::PrimaryFire).binding.mouse == AppMouseBtn::None);

    const ShellHudViewState pauseDirty =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(pauseDirty.settingsOpen);
    CHECK(pauseDirty.settingsDirty);
    CHECK(!pauseDirty.settingsDiffSummary.empty());
    CHECK(pauseDirty.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);

    // 2. Revert clears dirty state and restores both conflicting pairs cleanly.
    driver.revertSettings();
    CHECK(!driver.settingsModel().isDirty());
    CHECK(findRow(driver.settingsModel(), AppAction::Slot1).binding.primaryKey == AppKey::Digit1);
    CHECK(findRow(driver.settingsModel(), AppAction::Slot2).binding.primaryKey == AppKey::Digit2);
    CHECK(findRow(driver.settingsModel(), AppAction::PrimaryFire).binding.mouse == AppMouseBtn::Left);
    CHECK(findRow(driver.settingsModel(), AppAction::SecondaryAim).binding.mouse == AppMouseBtn::Right);

    const ShellHudViewState pauseReverted =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(!pauseReverted.settingsDirty);
    CHECK(pauseReverted.settingsDiffSummary.empty());

    // 3. Rebind again, apply(), resume to LiveHunt, and confirm promptBarText and weaponSlotBarText update.
    const RebindResult slotRebind =
        driver.settingsModel().rebindKeyWithReport(AppAction::Slot1, AppKey::Digit2, false);
    CHECK(slotRebind.ok);
    const RebindResult reloadRebind =
        driver.settingsModel().rebindKeyWithReport(AppAction::Reload, AppKey::F, false);
    CHECK(reloadRebind.ok);
    CHECK(driver.applySettings());
    CHECK(!driver.settingsModel().isDirty());

    driver.controller().closeSettings();
    CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();

    const ShellHudViewState liveAfter =
        buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveAfter.state == AppState::LiveHunt);
    CHECK(liveAfter.promptBarText != livePromptBefore);
    CHECK(liveAfter.promptBarText.find("F") != std::string::npos);
    CHECK(liveAfter.weaponSlotBarText != liveSlotBarBefore);
    CHECK(liveAfter.weaponSlotBarText.find("2") != std::string::npos);
}

void testShellHostInvalidContractAndSssPopulateStartupSummary() {
    using namespace pp::app;

    // 1. --contract without --sss fails early with diagnostics populated.
    {
        const char* argv[] = {
            "app_shell",
            "--preset", "high_refresh_competitive",
            "--width", "1920",
            "--height", "1080",
            "--contract", "hunt_01",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 10, argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(!res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("--contract") != std::string::npos);
        CHECK(res.message.find("--sss") != std::string::npos);
        CHECK(!res.startupSummary.empty());
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("res=1920x1080") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=none") != std::string::npos);
        CHECK(host.startup.startupSummary == res.startupSummary);
    }

    // 2. Non-existent --sss path fails early with diagnostics populated.
    {
        const std::filesystem::path missingPath =
            std::filesystem::temp_directory_path() / "pp_app_shell_missing_missions_xyz.sss";
        std::error_code ec;
        std::filesystem::remove(missingPath, ec);
        const std::string missingStr = missingPath.string();
        const char* argv[] = {
            "app_shell",
            "--sss", missingStr.c_str(),
            "--refresh", "144",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 6, argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(!res.loadedCatalog);
        CHECK(res.message.find("Failed to load Missions.sss") != std::string::npos);
        CHECK(!res.startupSummary.empty());
        CHECK(res.startupSummary.find("catalog=none") != std::string::npos);
        CHECK(res.startupSummary.find("144Hz") != std::string::npos);
    }

    // 3. Valid --sss with unknown --contract fails early after loading catalog.
    {
        const std::filesystem::path tmpSss =
            std::filesystem::temp_directory_path() / "pp_app_shell_invalid_contract.sss";
        {
            std::ofstream out(tmpSss, std::ios::binary | std::ios::trunc);
            CHECK(out.is_open());
            out << "object Mission\n"
                   "{\n"
                   "    set name \"Base Template\"\n"
                   "}\n"
                   "object HuntOne:Mission\n"
                   "{\n"
                   "    set name \"Hunt One\"\n"
                   "    set mapname \"flat.z\"\n"
                   "    set trigger1 \"Utahraptor 1500 M 0 2 0 600 0 0 0 1 0\"\n"
                   "}\n";
        }
        const std::string sssStr = tmpSss.string();
        const char* argv[] = {
            "app_shell",
            "--sss", sssStr.c_str(),
            "--contract", "does_not_exist",
            "--headless",
        };
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 6, argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("does_not_exist") != std::string::npos);
        CHECK(!res.startupSummary.empty());
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);

        std::error_code ec;
        std::filesystem::remove(tmpSss, ec);
    }
}

void testWin32DpiChangedExtremeClampingAcrossMinimizeRestore() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    AppShellWin32Host host;
    DisplayConfig cfg = host.driver().controller().shell().display();
    cfg.width = 1920;
    cfg.height = 1080;
    cfg.refreshHz = 144;
    host.driver().controller().shell().setDisplay(cfg);
    host.driver().syncSettingsFromShell();
    host.frameLimiter().configureFromDisplay(cfg, 0);

    // 1. Extreme low DPI (24) clamps windowDpiScale() to 0.5f.
    const std::uintptr_t lowDpiWParam = (24u << 16) | 24u;
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, lowDpiWParam, 0);
    CHECK(host.windowDpi() == 24);
    CHECK(approxEq(host.windowDpiScale(), 0.5f, 1e-5));
    const auto repLow = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(repLow.dpiChanged);
    CHECK(repLow.prevDpi == 96);
    CHECK(repLow.dpiX == 24);
    CHECK(formatWin32HostFrameReport(repLow).find("dpi=24(from 96,scale=0.50)") != std::string::npos);

    // 2. Minimize preserves display dimensions and flags minimized=true.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
    CHECK(host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);

    // 3. Extreme high DPI (960) while minimized clamps windowDpiScale() to 4.0f.
    const std::uintptr_t highDpiWParam = (960u << 16) | 960u;
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, highDpiWParam, 0);
    CHECK(host.isMinimized());
    CHECK(host.windowDpi() == 960);
    CHECK(approxEq(host.windowDpiScale(), 4.0f, 1e-5));

    // 4. Restore updates client size, clears minimized, and reports both resize and clamped DPI.
    const std::intptr_t restoreSize = (static_cast<std::intptr_t>(720) << 16) | 1280;
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, restoreSize);
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);
    CHECK(approxEq(host.windowDpiScale(), 4.0f, 1e-5));

    const auto repRestore = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(repRestore.displayResized);
    CHECK(repRestore.prevClientWidth == 1920 && repRestore.prevClientHeight == 1080);
    CHECK(repRestore.clientWidth == 1280 && repRestore.clientHeight == 720);
    CHECK(repRestore.dpiChanged);
    CHECK(repRestore.prevDpi == 24);
    CHECK(repRestore.dpiX == 960);
    const std::string line = formatWin32HostFrameReport(repRestore);
    CHECK(line.find("resized=1280x720(from 1920x1080)") != std::string::npos);
    CHECK(line.find("dpi=960(from 24,scale=4.00)") != std::string::npos);

    // 5. Return to nominal 96 DPI after minimize/restore.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
    CHECK(host.isMinimized());
    const std::uintptr_t normDpiWParam = (96u << 16) | 96u;
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, normDpiWParam, 0);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, restoreSize);
    CHECK(!host.isMinimized());
    CHECK(host.windowDpi() == 96);
    CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5));
}

void testFieldSessionBridgeWeaponGatingPauseFocusLoss240Hz() {
    using namespace pp::app;

    // 1. Direct toFieldWeaponInput gating checks.
    {
        FrameInputSnapshot activeSnap{};
        activeSnap.released = false;
        activeSnap.primaryFire = true;
        activeSnap.secondaryAim = true;
        activeSnap.reloadPressed = true;

        const pp::FieldWeaponInput forwarded = toFieldWeaponInput(activeSnap, true, 1.5f);
        CHECK(forwarded.focused);
        CHECK(forwarded.fireHeld);
        CHECK(forwarded.aimHeld);
        CHECK(forwarded.reloadHeld);
        CHECK(approxEq(forwarded.zoomDelta, 1.5f, 1e-5));

        const pp::FieldWeaponInput unfocused = toFieldWeaponInput(activeSnap, false, 1.5f);
        CHECK(!unfocused.focused);
        CHECK(!unfocused.fireHeld);
        CHECK(!unfocused.aimHeld);
        CHECK(!unfocused.reloadHeld);
        CHECK(approxEq(unfocused.zoomDelta, 0.0f, 1e-6));

        FrameInputSnapshot releasedSnap = activeSnap;
        releasedSnap.released = true;
        const pp::FieldWeaponInput released = toFieldWeaponInput(releasedSnap, true, 1.5f);
        CHECK(!released.focused);
        CHECK(!released.fireHeld);
        CHECK(!released.aimHeld);
        CHECK(!released.reloadHeld);
        CHECK(approxEq(released.zoomDelta, 0.0f, 1e-6));
    }

    // 2. End-to-end 240 Hz PauseMenu focus loss and LiveHunt resume gating.
    auto flatGround = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample g{};
        g.valid = true;
        g.groundY = 0.0f;
        g.hasNormal = true;
        g.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return g;
    };

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "bridge_weapon_240";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 100;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    AppShell shell;
    DisplayConfig disp = shell.display();
    disp.refreshHz = 240;
    shell.setDisplay(disp);
    CHECK(shell.router().selectContract(
              ContractSelection{"bridge_weapon_240", "Bridge Weapon 240", "flat.z"}) ==
          TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);

    pp::GroundWalkState walk{};
    const double dt240 = 1.0 / 240.0;

    // Warm up accumulator into LiveHunt with focused zoomDelta.
    RawFrameInput fireIn{};
    fireIn.focused = true;
    fireIn.setMouse(AppMouseBtn::Left, true);
    fireIn.setMouse(AppMouseBtn::Right, true);
    bool steppedLive = false;
    for (int i = 0; i < 6 && !steppedLive; ++i) {
        const auto res = advanceAppShellWithFieldSession(
            shell, walk, session, dt240, fireIn, flatGround,
            pp::GroundWalkConfig{}, false, false, (i == 0) ? 1.0f : 0.0f);
        steppedLive = res.steppedSessionThisFrame;
    }
    CHECK(steppedLive);
    const float zoomBeforePause = session.weaponState().effectiveZoom;

    // Pause via Escape while holding triggers and sending zoomDelta.
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    pauseIn.setMouse(AppMouseBtn::Left, true);
    pauseIn.setMouse(AppMouseBtn::Right, true);
    pauseIn.setKey(AppKey::R, true);
    const auto pauseRes = advanceAppShellWithFieldSession(
        shell, walk, session, dt240, pauseIn, flatGround,
        pp::GroundWalkConfig{}, false, false, 2.0f);
    CHECK(pauseRes.frame.state == AppState::PauseMenu);
    CHECK(pauseRes.frame.inputReleased);
    CHECK(!pauseRes.steppedSessionThisFrame);
    CHECK(approxEq(session.weaponState().effectiveZoom, zoomBeforePause, 1e-5));

    // Lose focus while paused with held inputs.
    RawFrameInput blurIn{};
    blurIn.focused = false;
    blurIn.setMouse(AppMouseBtn::Left, true);
    blurIn.setKey(AppKey::R, true);
    const auto blurRes = advanceAppShellWithFieldSession(
        shell, walk, session, dt240, blurIn, flatGround,
        pp::GroundWalkConfig{}, false, false, 2.0f);
    CHECK(blurRes.frame.state == AppState::PauseMenu);
    CHECK(!blurRes.steppedSessionThisFrame);
    CHECK(approxEq(session.weaponState().effectiveZoom, zoomBeforePause, 1e-5));

    // Regain focus with Escape released, then press Escape to resume to LiveHunt.
    advanceAppShellWithFieldSession(
        shell, walk, session, dt240, RawFrameInput{}, flatGround,
        pp::GroundWalkConfig{}, false, false, 0.0f);
    RawFrameInput resumeIn{};
    resumeIn.focused = true;
    resumeIn.setKey(AppKey::Escape, true);
    const auto resumeRes = advanceAppShellWithFieldSession(
        shell, walk, session, dt240, resumeIn, flatGround,
        pp::GroundWalkConfig{}, false, false, 2.0f);
    CHECK(resumeRes.frame.state == AppState::LiveHunt);
    CHECK(!resumeRes.steppedSessionThisFrame);
    CHECK(approxEq(session.weaponState().effectiveZoom, zoomBeforePause, 1e-5));

    // Resume live stepping at 240 Hz with focused input forwards zoom/triggers again.
    bool resumedStepped = false;
    for (int i = 0; i < 6 && !resumedStepped; ++i) {
        const auto res = advanceAppShellWithFieldSession(
            shell, walk, session, dt240, fireIn, flatGround,
            pp::GroundWalkConfig{}, false, false, (i == 0) ? 1.0f : 0.0f);
        resumedStepped = res.steppedSessionThisFrame;
    }
    CHECK(resumedStepped);
}

void testSettingsMenuNonFiniteAndOutOfRangeSanitization() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Non-finite values sanitize to lower bounds immediately in working copy.
    model.setMouseSensitivity(nan, inf);
    CHECK(std::isfinite(model.working().sensitivity.mouseYawDegPerCount));
    CHECK(std::isfinite(model.working().sensitivity.mousePitchDegPerCount));
    CHECK(approxEq(model.working().sensitivity.mouseYawDegPerCount, 0.005f, 1e-6));
    CHECK(approxEq(model.working().sensitivity.mousePitchDegPerCount, 0.005f, 1e-6));

    // Out-of-range finite values clamp to [0.005, 2.0].
    model.setMouseSensitivity(-10.0f, 50.0f);
    CHECK(approxEq(model.working().sensitivity.mouseYawDegPerCount, 0.005f, 1e-6));
    CHECK(approxEq(model.working().sensitivity.mousePitchDegPerCount, 2.0f, 1e-6));

    // Scope zoom sensitivity multiplier clamps to [0.05, 1.0], non-finite -> 0.05.
    model.setScopeZoomSensitivityMultiplier(nan);
    CHECK(approxEq(model.working().sensitivity.scopeZoomSensMultiplier, 0.05f, 1e-6));
    model.setScopeZoomSensitivityMultiplier(inf);
    CHECK(approxEq(model.working().sensitivity.scopeZoomSensMultiplier, 0.05f, 1e-6));
    model.setScopeZoomSensitivityMultiplier(-5.0f);
    CHECK(approxEq(model.working().sensitivity.scopeZoomSensMultiplier, 0.05f, 1e-6));
    model.setScopeZoomSensitivityMultiplier(9.0f);
    CHECK(approxEq(model.working().sensitivity.scopeZoomSensMultiplier, 1.0f, 1e-6));

    // Deadzones clamp to [0.0, 0.75], non-finite -> 0.0.
    model.setDeadzones(-0.5f, 2.0f);
    CHECK(approxEq(model.working().sensitivity.moveDeadzone, 0.0f, 1e-6));
    CHECK(approxEq(model.working().sensitivity.lookDeadzone, 0.75f, 1e-6));
    model.setDeadzones(nan, inf);
    CHECK(approxEq(model.working().sensitivity.moveDeadzone, 0.0f, 1e-6));
    CHECK(approxEq(model.working().sensitivity.lookDeadzone, 0.0f, 1e-6));

    // Set final distinct clamped values, verify apply() and INI serialization round-trip.
    model.setMouseSensitivity(-1.0f, 99.0f);
    model.setScopeZoomSensitivityMultiplier(5.0f);
    model.setDeadzones(-0.25f, 1.5f);
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    const auto& appliedSens = shell.controls().settings();
    CHECK(approxEq(appliedSens.mouseYawDegPerCount, 0.005f, 1e-6));
    CHECK(approxEq(appliedSens.mousePitchDegPerCount, 2.0f, 1e-6));
    CHECK(approxEq(appliedSens.scopeZoomSensMultiplier, 1.0f, 1e-6));
    CHECK(approxEq(appliedSens.moveDeadzone, 0.0f, 1e-6));
    CHECK(approxEq(appliedSens.lookDeadzone, 0.75f, 1e-6));

    const std::string ini = serializeAppSettings(captureSettings(shell));
    CHECK(ini.find("nan") == std::string::npos);
    CHECK(ini.find("NaN") == std::string::npos);
    CHECK(ini.find("inf") == std::string::npos);

    AppSettings reloaded{};
    const auto parseRes = parseAppSettings(ini, reloaded);
    CHECK(parseRes.ok);
    CHECK(approxEq(reloaded.sensitivity.mouseYawDegPerCount, 0.005f, 1e-6));
    CHECK(approxEq(reloaded.sensitivity.mousePitchDegPerCount, 2.0f, 1e-6));
    CHECK(approxEq(reloaded.sensitivity.scopeZoomSensMultiplier, 1.0f, 1e-6));
    CHECK(approxEq(reloaded.sensitivity.moveDeadzone, 0.0f, 1e-6));
    CHECK(approxEq(reloaded.sensitivity.lookDeadzone, 0.75f, 1e-6));
}

void testShellSessionDriverCaptureChangedDuringPauseSettings() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cap_pause_m1";
    entry.selection.title = "Capture Changed Pause";
    entry.selection.zoneFile = "cap.zon";
    driver.controller().setCatalog({entry});

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());

    // Make dirty edits (FOV + keyboard rebind) before simulating a slider drag.
    driver.settingsModel().setVerticalFovDegrees(81.0f);
    CHECK(driver.settingsModel().rebindKey(AppAction::Reload, AppKey::F, false));
    CHECK(driver.settingsModel().isDirty());

    Win32WindowPump pump;
    pump.dispatchMessage(win32_msg::kSetFocus, 0, 0);
    pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0);
    pump.dispatchMessage(win32_msg::kLButtonDown, 1, (static_cast<std::intptr_t>(200) << 16) | 300);
    pump.dispatchMessage(win32_msg::kMouseMove, 1, (static_cast<std::intptr_t>(205) << 16) | 340);

    // Capture loss during drag clears pointer state but preserves focus & keyboard state.
    const auto capRes = pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0);
    CHECK(capRes.handled);
    CHECK(pump.isFocused());

    const RawFrameInput raw = pump.consumeFrameInput();
    CHECK(raw.focused);
    CHECK(raw.hasKey(AppKey::W));
    CHECK(!raw.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(raw.mouseDeltaX, 0.0f, 1e-6));
    CHECK(approxEq(raw.mouseDeltaY, 0.0f, 1e-6));

    // Stepping the session driver keeps PauseMenu, settings overlay, dirty flag, and edits intact.
    auto noop = [](double, const FrameInputSnapshot&) {};
    const auto step = driver.advanceFrame(1.0 / 60.0, raw, noop);
    CHECK(step.controller.stateAfter == AppState::PauseMenu);
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.settingsModel().isDirty());
    CHECK(approxEq(driver.settingsModel().working().display.verticalFovDegrees, 81.0f, 1e-4));
    CHECK(driver.settingsModel().working().bindings[static_cast<std::size_t>(AppAction::Reload)].primaryKey == AppKey::F);
}

void testFrameLimiterAndBudgetStatsWindowWrapAroundMixedHz() {
    using namespace pp::app;

    FrameLimiter limiter;
    DisplayConfig disp60{};
    disp60.refreshHz = 60;
    disp60.vsync = false;
    limiter.configureFromDisplay(disp60, 0);
    CHECK(limiter.isActive());
    CHECK(approxEq(limiter.targetFrameSeconds(), 1.0 / 60.0, 1e-6));

    Win32FrameBudgetStats stats{};

    // Fill initial 64-frame window at 60 Hz with a single 50 ms spike at frame 0.
    stats.record(limiter.evaluate(0.050), AppState::LiveHunt);
    for (std::size_t i = 1; i < Win32FrameBudgetStats::kRecentWindowSize; ++i) {
        stats.record(limiter.evaluate(0.010), AppState::LiveHunt);
    }
    CHECK(stats.totalFrames == 64);
    CHECK(stats.pacedFrames == 64);
    CHECK(stats.overBudgetFrames == 1);
    CHECK(stats.recentCount == Win32FrameBudgetStats::kRecentWindowSize);
    CHECK(approxEq(stats.maxElapsedSeconds, 0.050, 1e-6));
    CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.050, 1e-6));
    CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.010, 1e-6));

    // Switch to 240 Hz (target ~4.167 ms) and push 64 frames to wrap past the 50 ms spike.
    // Frames 0..59 = 0.0025 s (under budget), frames 60..63 = 0.0080 s (over budget).
    DisplayConfig disp240 = disp60;
    disp240.refreshHz = 240;
    limiter.configureFromDisplay(disp240, 0);
    CHECK(limiter.isActive());
    CHECK(approxEq(limiter.targetFrameSeconds(), 1.0 / 240.0, 1e-6));

    for (std::size_t i = 0; i < Win32FrameBudgetStats::kRecentWindowSize; ++i) {
        const double elapsed = (i >= 60) ? 0.008 : 0.0025;
        stats.record(limiter.evaluate(elapsed), AppState::LiveHunt);
    }
    CHECK(stats.totalFrames == 128);
    CHECK(stats.pacedFrames == 128);
    CHECK(stats.overBudgetFrames == 5);
    CHECK(stats.recentCount == Win32FrameBudgetStats::kRecentWindowSize);

    // Rolling window no longer contains the 50 ms spike; lifetime max still retains it.
    CHECK(approxEq(stats.maxElapsedSeconds, 0.050, 1e-6));
    CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.008, 1e-6));
    CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.008, 1e-6));
    CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.50), 0.0025, 1e-6));

    const std::string summary = formatWin32FrameBudgetStats(stats);
    CHECK(summary.find("budget=5/128") != std::string::npos);
    CHECK(summary.find("p95=8.00ms") != std::string::npos);

    stats.reset();
    CHECK(stats.totalFrames == 0);
    CHECK(stats.recentCount == 0);
    CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.0, 1e-9));
}

void testSettingsMenuAspectOverrideRoundTripAndShellHostIni() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-6));

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Negative, NaN, and Inf reset to 0.0 (auto-derive from width/height).
    model.setAspectOverride(-1.77f);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-6));
    CHECK(!model.isDirty());
    model.setAspectOverride(nan);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-6));
    CHECK(!model.isDirty());
    model.setAspectOverride(inf);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-6));
    CHECK(!model.isDirty());
    model.setAspectOverride(-inf);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-6));
    CHECK(!model.isDirty());

    // Positive out-of-range values clamp to [0.5, 6.0] and register in diff.
    model.setAspectOverride(0.1f);
    CHECK(approxEq(model.working().display.aspectOverride, 0.5f, 1e-6));
    CHECK(model.isDirty());
    CHECK(model.diffSummaryLine().find("display.aspect_override:0.0->0.5") != std::string::npos);

    model.setAspectOverride(12.0f);
    CHECK(approxEq(model.working().display.aspectOverride, 6.0f, 1e-6));
    CHECK(model.diffSummaryLine().find("display.aspect_override:0.0->6.0") != std::string::npos);

    // Valid ultrawide override (21:9) applies cleanly and feeds DisplayConfig::aspectRatio().
    model.setAspectOverride(2.388889f);
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(approxEq(shell.display().aspectOverride, 2.388889f, 1e-5));
    CHECK(approxEq(shell.display().aspectRatio(), 2.388889f, 1e-5));

    // Round-trip through ShellHostSession + INI persistence on disk.
    const std::filesystem::path tmpIni =
        std::filesystem::temp_directory_path() / "pp_app_shell_aspect_override_test.ini";
    std::error_code ec;
    std::filesystem::remove(tmpIni, ec);
    const std::string settingsArg = std::string("--settings=") + tmpIni.string();

    // Write clamped positive value via ShellHostSession shutdown.
    {
        const char* argv[] = {"app_shell", settingsArg.c_str(), "--headless"};
        ShellHostSession host{};
        const auto res = initializeShellHost(host, 3, argv);
        CHECK(res.ok && !res.exitEarly);
        applySettings(host.controller.shell(), captureSettings(shell));
        CHECK(shutdownShellHost(host, true));
    }

    // Reload and verify aspectOverride survived INI round-trip verbatim.
    {
        const char* argv[] = {"app_shell", settingsArg.c_str(), "--headless"};
        ShellHostSession host2{};
        const auto res2 = initializeShellHost(host2, 3, argv);
        CHECK(res2.ok && !res2.exitEarly && res2.loadedSettings);
        CHECK(approxEq(host2.controller.shell().display().aspectOverride, 2.388889f, 1e-5));
        CHECK(approxEq(host2.controller.shell().display().aspectRatio(), 2.388889f, 1e-5));
        CHECK(shutdownShellHost(host2, false));
    }

    // Seed an INI with negative aspectOverride and confirm sanitization resets it to auto-derive.
    {
        std::ofstream out(tmpIni, std::ios::out | std::ios::trunc | std::ios::binary);
        out << "version=1\n[display]\nwidth=1920\nheight=1080\naspectOverride=-2.5\n";
    }
    {
        const char* argv[] = {"app_shell", settingsArg.c_str(), "--headless"};
        ShellHostSession host3{};
        const auto res3 = initializeShellHost(host3, 3, argv);
        CHECK(res3.ok && !res3.exitEarly && res3.loadedSettings);
        CHECK(approxEq(host3.controller.shell().display().aspectOverride, 0.0f, 1e-6));
        CHECK(approxEq(host3.controller.shell().display().aspectRatio(), 1920.0f / 1080.0f, 1e-5));
        CHECK(shutdownShellHost(host3, false));
    }

    std::filesystem::remove(tmpIni, ec);
}

void testWin32DisplayChangeThenMinimizeRestoreInLiveHunt() {
    using namespace pp::app;

    auto packSize = [](std::int32_t w, std::int32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(h) << 16) | (static_cast<std::uint32_t>(w) & 0xFFFFu));
    };

    AppShellWin32Host host;
    const char* argv[] = {
        "app_shell",
        "--width=1280",
        "--height=720",
        "--refresh=144",
        "--no-vsync",
        "--headless",
    };
    const auto start = host.startup(6, argv);
    CHECK(start.ok && !start.exitEarly);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "disp_min_live";
    entry.selection.title = "Display Minimize LiveHunt";
    entry.selection.zoneFile = "live.zon";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

    int steps = 0;
    auto countStep = [&](double, const FrameInputSnapshot&) { ++steps; };

    // Hold W while focused in LiveHunt.
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);

    // WM_DISPLAYCHANGE (2560x1440) followed immediately by WM_SIZE minimize (0x0).
    const auto dcRes = host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, packSize(2560, 1440));
    CHECK(dcRes.handled && dcRes.displayChanged);
    const auto minRes = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);
    CHECK(host.isMinimized());
    // Minimize must not clobber existing display width/height (1280x720).
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    // Simulate OS focus loss when minimized.
    host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
    const auto minFrame = host.stepFrame(1.0 / 60.0, 0.002, countStep);
    CHECK(minFrame.displayChanged);
    CHECK(minFrame.displayChangeWidth == 2560 && minFrame.displayChangeHeight == 1440);
    CHECK(!minFrame.displayResized);
    CHECK(minFrame.session.controller.stateAfter == AppState::LiveHunt);
    CHECK(minFrame.session.controller.frame.inputReleased);
    CHECK(minFrame.session.controller.frame.stepsExecuted == 0);

    const std::string minDiag = host.formatFrameDiagnostics(minFrame);
    CHECK(minDiag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(minDiag.find("res=1280x720@144Hz") != std::string::npos);
    CHECK(minDiag.find("resized=") == std::string::npos);

    // Restore to 1920x1080 and regain focus; prevClientWidth/Height reflect 1280x720.
    const auto restoreRes = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1920, 1080));
    CHECK(restoreRes.handled && restoreRes.sizeChanged && !restoreRes.minimized);
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);

    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    const auto restoreFrame = host.stepFrame(1.0 / 60.0, 0.002, countStep);
    CHECK(restoreFrame.displayResized);
    CHECK(restoreFrame.prevClientWidth == 1280 && restoreFrame.prevClientHeight == 720);
    CHECK(restoreFrame.clientWidth == 1920 && restoreFrame.clientHeight == 1080);
    CHECK(restoreFrame.session.controller.stateAfter == AppState::LiveHunt);
    CHECK(restoreFrame.session.controller.frame.stepsExecuted == 1);

    const std::string restoreDiag = host.formatFrameDiagnostics(restoreFrame);
    CHECK(restoreDiag.find("resized=1920x1080(from 1280x720)") != std::string::npos);
    CHECK(restoreDiag.find("res=1920x1080@144Hz") != std::string::npos);
    CHECK(steps == 1);
}

void testAudioCuePauseSettingsDistinctPauseCancelSuppressionOrdering() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_pause_distinct";
    entry.selection.title = "Distinct Pause Cancel";
    entry.selection.zoneFile = "distinct.zon";
    driver.controller().setCatalog({entry});

    // Separate Pause (Start) and Cancel (East) so Pause is suppressed while settings is open.
    auto& bindings = driver.controller().shell().controls().bindings();
    bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
    bindings.bindKey(AppAction::Pause, AppKey::BracketRight, false);
    bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
    bindings.bindKey(AppAction::Cancel, AppKey::Escape, false);
    CHECK(!driver.pauseAndCancelShareBinding());

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(16);
    tracker.reset(driver);
    auto noop = [](double, const FrameInputSnapshot&) {};

    // Idle frame in PauseMenu emits no cues.
    const auto sIdle0 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    CHECK(tracker.collectAndRecord(driver, sIdle0).empty());

    // Open settings overlay via menu item activation -> SettingsOpened.
    CHECK(driver.openSettings());
    const auto sOpen = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto openCues = tracker.collectAndRecord(driver, sOpen);
    CHECK(openCues.size() == 1);
    CHECK(openCues[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(driver.shouldSuppressPauseToggle());

    // Press distinct Pause binding (Start) while settings overlay is open:
    // Pause is suppressed, settings stay open, NO cancel/close/state cues fire.
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.padConnected = true;
    pauseIn.setPad(AppPadBtn::Start, true);
    const auto sPauseSuppressed = driver.advanceFrame(1.0 / 60.0, pauseIn, noop);
    CHECK(sPauseSuppressed.controller.pauseToggleSuppressed);
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
    CHECK(tracker.collectAndRecord(driver, sPauseSuppressed).empty());

    // Release and hold idle frames -> no duplicate idle cues.
    for (int i = 0; i < 3; ++i) {
        const auto sIdle = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        CHECK(tracker.collectAndRecord(driver, sIdle).empty());
    }

    // Press distinct Cancel binding (East) -> MenuCancel + SettingsClosed in order.
    RawFrameInput cancelIn{};
    cancelIn.focused = true;
    cancelIn.padConnected = true;
    cancelIn.setPad(AppPadBtn::East, true);
    const auto sCancel = driver.advanceFrame(1.0 / 60.0, cancelIn, noop);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
    const auto closeCues = tracker.collectAndRecord(driver, sCancel);
    CHECK(closeCues.size() == 2);
    CHECK(closeCues[0].id == ShellAudioCueId::MenuCancel);
    CHECK(closeCues[1].id == ShellAudioCueId::SettingsClosed);

    // Trailing idle frames emit no duplicate cues.
    for (int i = 0; i < 3; ++i) {
        const auto sIdle = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
        CHECK(tracker.collectAndRecord(driver, sIdle).empty());
    }

    // Exact recorded history contains only the 3 expected cues in order.
    CHECK(tracker.history().size() == 3);
    CHECK(formatShellAudioCueHistory(tracker.history(), false) ==
          "SettingsOpened -> MenuCancel -> SettingsClosed");
}

void testSettingsMenuClipPlanesSanitizationAndIniRoundTrip() {
    using namespace pp::app;
    namespace fs = std::filesystem;

    // 1. Direct DisplayConfig + AppSettings sanitization for non-finite and inverted bounds.
    const float qNan = std::numeric_limits<float>::quiet_NaN();
    const float pInf = std::numeric_limits<float>::infinity();
    const float nInf = -std::numeric_limits<float>::infinity();

    DisplayConfig badDisp{};
    badDisp.nearClip = qNan;
    badDisp.farClip = pInf;
    DisplayConfig cleanDisp = sanitizeDisplayConfig(badDisp);
    CHECK(approxEq(cleanDisp.nearClip, 0.01f, 1e-6f));
    CHECK(approxEq(cleanDisp.farClip, 100.01f, 1e-4f));

    badDisp.nearClip = nInf;
    badDisp.farClip = nInf;
    cleanDisp = sanitizeDisplayConfig(badDisp);
    CHECK(approxEq(cleanDisp.nearClip, 0.01f, 1e-6f));
    CHECK(approxEq(cleanDisp.farClip, 100.01f, 1e-4f));

    // Inverted/too-close bounds: farClip <= nearClip + 1.0 resets farClip to nearClip + 100.0.
    badDisp.nearClip = 5.0f;
    badDisp.farClip = 6.0f; // exactly nearClip + 1.0 -> sanitized
    cleanDisp = sanitizeDisplayConfig(badDisp);
    CHECK(approxEq(cleanDisp.nearClip, 5.0f, 1e-6f));
    CHECK(approxEq(cleanDisp.farClip, 105.0f, 1e-4f));

    badDisp.nearClip = 10.0f;
    badDisp.farClip = 2.0f;
    cleanDisp = sanitizeDisplayConfig(badDisp);
    CHECK(approxEq(cleanDisp.nearClip, 10.0f, 1e-6f));
    CHECK(approxEq(cleanDisp.farClip, 110.0f, 1e-4f));

    // Valid nearClip/farClip (> nearClip + 1.0) pass through unchanged.
    badDisp.nearClip = 0.5f;
    badDisp.farClip = 2200.0f;
    cleanDisp = sanitizeDisplayConfig(badDisp);
    CHECK(approxEq(cleanDisp.nearClip, 0.5f, 1e-6f));
    CHECK(approxEq(cleanDisp.farClip, 2200.0f, 1e-4f));

    // 2. SettingsMenuModel::setClipPlanes sanitizes, marks dirty, and emits diff keys.
    SettingsMenuModel model;
    CHECK(!model.isDirty());
    model.setClipPlanes(qNan, -5.0f);
    CHECK(approxEq(model.working().display.nearClip, 0.01f, 1e-6f));
    CHECK(approxEq(model.working().display.farClip, 100.01f, 1e-4f));
    CHECK(model.isDirty());

    const auto diff = collectSettingsDiff(model);
    bool sawNear = false;
    bool sawFar = false;
    for (const auto& entry : diff) {
        if (entry.key == "display.near_clip") sawNear = true;
        if (entry.key == "display.far_clip") sawFar = true;
    }
    CHECK(sawNear && sawFar);

    model.setClipPlanes(2.0f, 2.5f); // inverted/narrow -> farClip = 102.0
    CHECK(approxEq(model.working().display.nearClip, 2.0f, 1e-6f));
    CHECK(approxEq(model.working().display.farClip, 102.0f, 1e-4f));

    model.setClipPlanes(0.75f, 1800.0f);
    AppShell shell;
    model.apply(shell);
    CHECK(!model.isDirty());
    CHECK(approxEq(shell.display().nearClip, 0.75f, 1e-6f));
    CHECK(approxEq(shell.display().farClip, 1800.0f, 1e-4f));

    // 3. INI reload with valid, inverted, and non-finite clip bounds.
    const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_clip_planes_test.ini";
    std::error_code ec;
    fs::remove(iniPath, ec);
    CHECK(saveAppSettingsFile(iniPath.string(), captureSettings(shell)));

    AppSettings reloaded{};
    CHECK(loadAppSettingsFile(iniPath.string(), reloaded).ok);
    CHECK(approxEq(reloaded.display.nearClip, 0.75f, 1e-6f));
    CHECK(approxEq(reloaded.display.farClip, 1800.0f, 1e-4f));

    const std::string badIni =
        "[display]\n"
        "nearClip=8.0\n"
        "farClip=8.5\n";
    AppSettings parsedInverted{};
    const auto invRes = parseAppSettings(badIni, parsedInverted);
    CHECK(invRes.ok);
    CHECK(approxEq(parsedInverted.display.nearClip, 8.0f, 1e-6f));
    CHECK(approxEq(parsedInverted.display.farClip, 108.0f, 1e-4f));

    const std::string nonFiniteIni =
        "[display]\n"
        "nearClip=NaN\n"
        "farClip=inf\n";
    AppSettings parsedNonFinite{};
    const auto nfRes = parseAppSettings(nonFiniteIni, parsedNonFinite);
    CHECK(nfRes.ok);
    CHECK(nfRes.ignoredKeys == 2);
    CHECK(approxEq(parsedNonFinite.display.nearClip, DisplayConfig{}.nearClip, 1e-6f));
    CHECK(approxEq(parsedNonFinite.display.farClip, DisplayConfig{}.farClip, 1e-4f));

    fs::remove(iniPath, ec);
}

void testShellHostPresetFpsCapFovContractSwitchPersist() {
    using namespace pp::app;
    namespace fs = std::filesystem;

    const fs::path tempDir = fs::temp_directory_path();
    const fs::path iniPath = tempDir / "pp_app_shell_preset_switch_test.ini";
    const fs::path sssPath = tempDir / "pp_app_shell_preset_switch_missions.sss";
    std::error_code ec;
    fs::remove(iniPath, ec);
    fs::remove(sssPath, ec);

    // Minimal valid Missions.sss catalog with two selectable contracts.
    {
        std::ofstream ofs(sssPath, std::ios::binary | std::ios::trunc);
        CHECK(ofs.is_open());
        ofs << "object Mission\n"
               "{\n"
               "    set name \"Base Template\"\n"
               "}\n"
               "object hunt_alpha:Mission\n"
               "{\n"
               "    set name \"Alpha Basin Hunt\"\n"
               "    set mapname \"alpha.zon\"\n"
               "    set trigger1 \"Utahraptor 1500 M 0 2 0 600 0 0 0 1 0\"\n"
               "}\n"
               "object hunt_bravo:Mission\n"
               "{\n"
               "    set name \"Bravo Ridge Hunt\"\n"
               "    set mapname \"bravo.zon\"\n"
               "    set trigger1 \"TRex 4200 F 1 1 0 900 0 0 4 2 7000\"\n"
               "}\n";
    }

    const std::string iniStr = iniPath.string();
    const std::string sssStr = sssPath.string();

    // Launch #1: ControllerCouch preset + --fps-cap + --fov + --contract.
    {
        const char* argv1[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--sss", sssStr.c_str(),
            "--preset", "controller_couch",
            "--fps-cap", "60",
            "--fov", "68",
            "--contract", "hunt_alpha",
        };
        ShellHostSession host1{};
        const auto start1 = initializeShellHost(host1, 13, argv1);
        CHECK(start1.ok && !start1.exitEarly);
        CHECK(start1.loadedCatalog);
        CHECK(start1.selectedInitialContract);
        CHECK(start1.effectivePreset == ShellSettingsPreset::ControllerCouch);
        CHECK(start1.effectiveFpsCap == 60);
        CHECK(approxEq(host1.controller.shell().display().verticalFovDegrees, 68.0f, 1e-4f));
        CHECK(host1.controller.shell().controls().settings().toggleCrouch);
        CHECK(host1.controller.shell().controls().settings().autoReload);
        CHECK(host1.controller.shell().router().state() == AppState::ContractBriefing);
        CHECK(host1.controller.shell().router().selectedContract().contractId == "hunt_alpha");
        CHECK(start1.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(start1.startupSummary.find("fpsCap=60") != std::string::npos);
        CHECK(start1.startupSummary.find("fov=68.0") != std::string::npos);
        CHECK(start1.startupSummary.find("catalog=loaded") != std::string::npos);
        CHECK(shutdownShellHost(host1, true));
    }

    // Launch #2: Reload persisted INI, switch to HighRefreshCompetitive + new fps-cap/fov/contract.
    {
        const char* argv2[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--sss", sssStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--fps-cap", "240",
            "--fov", "75",
            "--contract", "hunt_bravo",
        };
        ShellHostSession host2{};
        const auto start2 = initializeShellHost(host2, 13, argv2);
        CHECK(start2.ok && !start2.exitEarly);
        CHECK(start2.loadedSettings);
        CHECK(start2.loadedCatalog);
        CHECK(start2.selectedInitialContract);
        CHECK(start2.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(start2.effectiveFpsCap == 240);
        CHECK(host2.frameLimiter.isActive());
        CHECK(host2.frameLimiter.config().targetFps == 240);
        CHECK(approxEq(host2.controller.shell().display().verticalFovDegrees, 75.0f, 1e-4f));
        CHECK(!host2.controller.shell().display().vsync);
        CHECK(!host2.controller.shell().controls().settings().toggleCrouch);
        CHECK(!host2.controller.shell().controls().settings().autoReload);
        CHECK(host2.controller.shell().router().state() == AppState::ContractBriefing);
        CHECK(host2.controller.shell().router().selectedContract().contractId == "hunt_bravo");
        CHECK(start2.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(start2.startupSummary.find("fpsCap=240") != std::string::npos);
        CHECK(start2.startupSummary.find("fov=75.0") != std::string::npos);
        CHECK(start2.startupSummary.find("settings=loaded") != std::string::npos);
        CHECK(start2.startupSummary.find("catalog=loaded") != std::string::npos);
        CHECK(shutdownShellHost(host2, true));
    }

    // Verify INI on disk reflects HighRefreshCompetitive + fov=75 after shutdownShellHost.
    AppSettings persisted{};
    CHECK(loadAppSettingsFile(iniStr, persisted).ok);
    CHECK(approxEq(persisted.display.verticalFovDegrees, 75.0f, 1e-4f));
    CHECK(!persisted.display.vsync);
    CHECK(!persisted.sensitivity.toggleCrouch);
    CHECK(!persisted.sensitivity.autoReload);

    fs::remove(iniPath, ec);
    fs::remove(sssPath, ec);
}

void testFieldSessionBridgeInvertYAndScopeZoomAcrossRefreshTransition() {
    using namespace pp::app;

    auto flatGround = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample g{};
        g.valid = true;
        g.groundY = 0.0f;
        g.hasNormal = true;
        g.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return g;
    };

    auto makeSession = [](const char* id) {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = id;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_zoom";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        return pp::FieldSession(sCfg);
    };

    // 1. Direct toGroundWalkInput + toFieldWeaponInput sign/scaling check with invertMouseY & invertStickY.
    {
        ControlsState controls;
        SensitivitySettings sens = controls.settings();
        sens.mouseYawDegPerCount = 0.1f;
        sens.mousePitchDegPerCount = 0.1f;
        sens.stickYawDegPerSec = 100.0f;
        sens.stickPitchDegPerSec = 100.0f;
        sens.invertMouseY = true;
        sens.invertStickY = true;
        sens.scopeZoomSensMultiplier = 0.4f;
        controls.setSettings(sens);

        RawFrameInput raw{};
        raw.focused = true;
        raw.padConnected = true;
        raw.mouseDeltaX = 10.0f;
        raw.mouseDeltaY = 10.0f; // +Y up -> inverted => negative lookPitchDeltaRad => positive GroundWalkInput::mouseY
        raw.lookStickY = 1.0f;   // +Y up -> inverted => negative lookPitchDeltaRad contribution
        raw.setMouse(AppMouseBtn::Right, true);

        const FrameInputSnapshot snapUnzoomed = controls.update(raw, 1.0 / 60.0, true, 1.0f);
        const FrameInputSnapshot snapZoomed = controls.update(raw, 1.0 / 60.0, true, 0.25f);

        const pp::GroundWalkInput walkUnzoomed = toGroundWalkInput(snapUnzoomed, 1.0f);
        const pp::GroundWalkInput walkZoomed = toGroundWalkInput(snapZoomed, 1.0f);
        CHECK(walkUnzoomed.mouseX > 0.0f);
        CHECK(walkUnzoomed.mouseY > 0.0f); // inverted up-mouse + up-stick yields positive pitch-down input
        // Zoomed sensitivity scales down strictly by externalZoomScale when aiming.
        CHECK(approxEq(walkZoomed.mouseX, walkUnzoomed.mouseX * 0.25f, 1e-4f));
        CHECK(approxEq(walkZoomed.mouseY, walkUnzoomed.mouseY * 0.25f, 1e-4f));

        const pp::FieldWeaponInput weapZoomed = toFieldWeaponInput(snapZoomed, true, 1.0f);
        CHECK(weapZoomed.focused);
        CHECK(weapZoomed.aimHeld);
        CHECK(approxEq(weapZoomed.zoomDelta, 1.0f, 1e-6f));
    }

    // 2. Full bridge step across a 60 -> 144 Hz display refresh transition during live zoom.
    {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.refreshHz = 60;
        shell.setDisplay(disp);

        SensitivitySettings sens = shell.controls().settings();
        sens.invertMouseY = true;
        sens.invertStickY = true;
        sens.scopeZoomSensMultiplier = 0.5f;
        shell.controls().setSettings(sens);

        CHECK(shell.router().selectContract(ContractSelection{"zoom_60_144", "Zoom 60-144", "flat.z"}) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);

        pp::GroundWalkState walk{};
        pp::FieldSession session = makeSession("zoom_60_144");
        CHECK(session.isValid());

        RawFrameInput aimAndLook{};
        aimAndLook.focused = true;
        aimAndLook.padConnected = true;
        aimAndLook.mouseDeltaX = 6.0f;
        aimAndLook.mouseDeltaY = 8.0f;  // +Y up -> inverted downward
        aimAndLook.lookStickY = 0.5f;   // +Y up -> inverted downward
        aimAndLook.setMouse(AppMouseBtn::Right, true);

        // Flush the one-shot input release emitted by the Loading -> LiveHunt transition.
        const auto warmup = advanceAppShellWithFieldSession(
            shell, walk, session, 1.0 / 60.0, RawFrameInput{}, flatGround);
        CHECK(warmup.frame.inputReleased);
        CHECK(approxEq(walk.pitch, 0.0f, 1e-6f));

        // First active frame at 60 Hz with zoomDelta=1.0
        const auto r60 = advanceAppShellWithFieldSession(
            shell, walk, session, 1.0 / 60.0, aimAndLook, flatGround,
            pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(r60.walkedThisFrame && r60.steppedSessionThisFrame);
        CHECK(r60.frame.stepsExecuted == 1);
        const float pitchAfter60 = walk.pitch;
        CHECK(pitchAfter60 < 0.0f); // inverted mouse+stick up pitches down

        // Transition display refresh rate 60 -> 144 Hz mid-hunt while continuing zoomed look.
        disp.refreshHz = 144;
        shell.setDisplay(disp);
        CHECK(shell.display().isHighRefresh());

        double totalDt = 0.0;
        int totalSteps144 = 0;
        for (int i = 0; i < 6; ++i) {
            const auto r144 = advanceAppShellWithFieldSession(
                shell, walk, session, 1.0 / 144.0, aimAndLook, flatGround,
                pp::GroundWalkConfig{}, false, false, 0.0f);
            totalDt += r144.frame.clampedDtSeconds;
            totalSteps144 += r144.frame.stepsExecuted;
            CHECK(r144.frame.interpolationAlpha >= 0.0 &&
                  r144.frame.interpolationAlpha < 1.0);
        }
        CHECK(totalDt > 0.0);
        CHECK(totalSteps144 >= 2);
        CHECK(walk.pitch < pitchAfter60);
        CHECK(walk.yaw > 0.0f);
    }
}

void testWin32DisplayChangeDpiMaximizedNegativeOriginMonitor() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // Negative-origin secondary monitor (left of primary: -2560..0 x 0..1440, 40px taskbar).
    const RectPx negBounds{-2560, 0, 0, 1440};
    const RectPx negWork{-2560, 0, 0, 1400};

    AppShellWin32Host host;
    DisplayConfig cfg = host.driver().controller().shell().display();
    cfg.width = 1920;
    cfg.height = 1080;
    cfg.refreshHz = 144;
    cfg.mode = DisplayMode::Windowed;
    cfg.vsync = false;
    host.driver().controller().shell().setDisplay(cfg);
    host.driver().syncSettingsFromShell();
    host.frameLimiter().configureFromDisplay(cfg, 0);

    // 1. WM_DISPLAYCHANGE -> WM_DPICHANGED (144 DPI = 150%) -> WM_SIZE (kSizeMaximized to work area).
    const std::intptr_t lDisp = (static_cast<std::intptr_t>(1440) << 16) | 2560;
    const std::intptr_t lMaxWork = (static_cast<std::intptr_t>(negWork.height()) << 16) | negWork.width();
    const std::uintptr_t wDpi144 = (static_cast<std::uintptr_t>(144) << 16) | 144u;

    host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, lDisp);
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, wDpi144, 0);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMaximized, lMaxWork);

    const auto rep = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(!host.isMinimized());
    CHECK(rep.displayChanged);
    CHECK(rep.displayChangeWidth == 2560 && rep.displayChangeHeight == 1440);
    CHECK(rep.dpiChanged);
    CHECK(rep.dpiX == 144 && rep.dpiY == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-4f));
    CHECK(rep.displayResized);
    CHECK(rep.prevClientWidth == 1920 && rep.prevClientHeight == 1080);
    CHECK(rep.clientWidth == 2560 && rep.clientHeight == 1400);

    const DisplayConfig afterMax = host.driver().controller().shell().display();
    CHECK(afterMax.width == 2560 && afterMax.height == 1400);
    CHECK(afterMax.refreshHz == 144);

    // computeWindowRect clamps windowed placement strictly inside the negative-origin work area.
    const RectPx windowedRect = computeWindowRect(afterMax, negWork, negBounds);
    CHECK(windowedRect.left == -2560 && windowedRect.top == 0);
    CHECK(windowedRect.width() == 2560 && windowedRect.height() == 1400);

    // Borderless fullscreen on negative-origin monitor covers full negBounds.
    DisplayConfig borderless = afterMax;
    borderless.mode = DisplayMode::BorderlessFullscreen;
    const RectPx fullRect = computeWindowRect(borderless, negWork, negBounds);
    CHECK(fullRect.left == -2560 && fullRect.top == 0);
    CHECK(fullRect.width() == 2560 && fullRect.height() == 1440);

    // Diagnostics string contains canonical display summary, resize transition, displayChanged, and dpi.
    const std::string diag = host.formatFrameDiagnostics(rep);
    CHECK(diag.find(formatDisplaySummaryLine(afterMax)) != std::string::npos);
    CHECK(diag.find("resized=2560x1400(from 1920x1080)") != std::string::npos);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=144") != std::string::npos);
    CHECK(diag.find("scale=1.50") != std::string::npos);

    // Subsequent steady frame clears one-shot transition flags while preserving DPI and size.
    const auto steady = host.stepFrame(1.0 / 144.0, 0.002, noopStep);
    CHECK(!steady.displayChanged && !steady.dpiChanged && !steady.displayResized);
    CHECK(host.windowDpi() == 144);
    CHECK(host.driver().controller().shell().display().width == 2560);
    CHECK(host.driver().controller().shell().display().height == 1400);
}

void testPauseSettingsFooterUpdatesOnCancelConfirmPauseRebind() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "footer_rebind";
    entry.selection.title = "Footer Rebind";
    entry.selection.zoneFile = "ZoneA.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    // Enter PauseMenu with settings overlay open.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());

    // Distinct Pause vs Cancel bindings trigger suppressed-Pause footer mode.
    auto& bindings = driver.controller().shell().controls().bindings();
    bindings.bindKey(AppAction::Pause, AppKey::M, false);
    bindings.bindKey(AppAction::Pause, AppKey::None, true);
    bindings.bindPad(AppAction::Pause, AppPadBtn::Start);
    bindings.bindKey(AppAction::Cancel, AppKey::Escape, false);
    bindings.bindKey(AppAction::Cancel, AppKey::None, true);
    bindings.bindPad(AppAction::Cancel, AppPadBtn::East);
    driver.syncSettingsFromShell();

    CHECK(driver.shouldSuppressPauseToggle());
    CHECK(!driver.pauseAndCancelShareBinding());

    // Initial clean footer on KeyboardMouse and Gamepad.
    const auto kbmClean = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbmClean.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
    CHECK(kbmClean.pauseSettingsFooterText.find("[M] Pause (Suppressed)") != std::string::npos);
    CHECK(kbmClean.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

    const auto padClean = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(padClean.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(padClean.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(padClean.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

    // Dirty the settings model: "Apply / Revert" and compact diff appear in footer immediately.
    driver.settingsModel().setVerticalFovDegrees(78.0f);
    CHECK(driver.settingsModel().isDirty());
    const auto kbmDirty = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbmDirty.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
    CHECK(kbmDirty.pauseSettingsFooterText.find("Apply / Revert (") != std::string::npos);
    CHECK(kbmDirty.pauseSettingsFooterText.find("display.cl_fov") != std::string::npos);

    // Rebind Cancel (Q / Back) and Pause (Tab / North) via live table -> footer updates immediately.
    bindings.bindKey(AppAction::Cancel, AppKey::Q, false);
    bindings.bindPad(AppAction::Cancel, AppPadBtn::Back);
    bindings.bindKey(AppAction::Pause, AppKey::Tab, false);
    bindings.bindPad(AppAction::Pause, AppPadBtn::North);
    driver.syncSettingsFromShell();
    // Re-dirty after syncSettingsFromShell() resets working copy.
    driver.settingsModel().setVerticalFovDegrees(82.0f);

    const auto kbmRebound = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbmRebound.pauseSettingsFooterText.find("[Q] Close") != std::string::npos);
    CHECK(kbmRebound.pauseSettingsFooterText.find("[Tab] Pause (Suppressed)") != std::string::npos);
    CHECK(kbmRebound.pauseSettingsFooterText.find("Apply / Revert (") != std::string::npos);
    CHECK(kbmRebound.pauseSettingsFooterText.find("[Esc]") == std::string::npos);

    const auto padRebound = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(padRebound.pauseSettingsFooterText.find("[Back] Close") != std::string::npos);
    CHECK(padRebound.pauseSettingsFooterText.find("[Y] Pause (Suppressed)") != std::string::npos);
    CHECK(padRebound.pauseSettingsFooterText.find("Apply / Revert (") != std::string::npos);
    CHECK(padRebound.pauseSettingsFooterText.find("[B]") == std::string::npos);

    // Reverting clears "Apply / Revert" while preserving the rebound Close/Pause labels.
    driver.settingsModel().revert();
    const auto kbmReverted = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbmReverted.pauseSettingsFooterText.find("[Q] Close") != std::string::npos);
    CHECK(kbmReverted.pauseSettingsFooterText.find("[Tab] Pause (Suppressed)") != std::string::npos);
    CHECK(kbmReverted.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
}

void testLoadingCoordinatorFinalizeFailureRollbackAndRetryAudioCues() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};
    auto hasCue = [](const std::vector<ShellAudioCueEvent>& cues, ShellAudioCueId id) {
        for (const auto& c : cues) {
            if (c.id == id) return true;
        }
        return false;
    };

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "finalize_retry";
    entry.selection.title = "Finalize Retry";
    entry.selection.zoneFile = "ZoneA.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(32);
    tracker.reset(driver);

    // Begin load: ContractBriefing -> Loading (ZoneGeometry).
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.loader().begin(driver.controller()));
    const auto enterLoad = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto enterLoadCues = tracker.collectAndRecord(driver, enterLoad);
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(hasCue(enterLoadCues, ShellAudioCueId::StateEnterLoading));

    // Advance ZoneGeometry -> CatalogAssets -> SessionEntities -> Finalize.
    CHECK(driver.loader().advanceStage(driver.controller()));
    const auto sCat = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto catCues = tracker.collectAndRecord(driver, sCat);
    CHECK(driver.loader().stage() == LoadStage::CatalogAssets);
    CHECK(hasCue(catCues, ShellAudioCueId::LoadStageAdvanced));

    CHECK(driver.loader().advanceStage(driver.controller()));
    const auto sEnt = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto entCues = tracker.collectAndRecord(driver, sEnt);
    CHECK(driver.loader().stage() == LoadStage::SessionEntities);
    CHECK(hasCue(entCues, ShellAudioCueId::LoadStageAdvanced));

    CHECK(driver.loader().advanceStage(driver.controller()));
    const auto sFin = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto finCues = tracker.collectAndRecord(driver, sFin);
    CHECK(driver.loader().stage() == LoadStage::Finalize);
    CHECK(hasCue(finCues, ShellAudioCueId::LoadStageAdvanced));

    // Inject failure during Finalize: rolls back cleanly to ContractBriefing with LoadFailed cue.
    CHECK(driver.loader().fail(driver.controller(), "Finalize checksum mismatch"));
    const auto failStep = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto failCues = tracker.collectAndRecord(driver, failStep);
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    CHECK(driver.loader().isFailed());
    CHECK(driver.loader().error() == "Finalize checksum mismatch");
    CHECK(hasCue(failCues, ShellAudioCueId::StateEnterBriefing));
    CHECK(hasCue(failCues, ShellAudioCueId::LoadFailed));

    // Idle frame in ContractBriefing emits zero stale cues.
    const auto idleStep = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto idleCues = tracker.collectAndRecord(driver, idleStep);
    CHECK(idleCues.empty());

    // Clear history and retry: should progress cleanly to LiveHunt with zero stale LoadFailed cues.
    tracker.clearHistory();
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.loader().begin(driver.controller()));
    const auto retryStart = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto retryStartCues = tracker.collectAndRecord(driver, retryStart);
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(!driver.loader().isFailed());
    CHECK(driver.loader().error().empty());
    CHECK(hasCue(retryStartCues, ShellAudioCueId::StateEnterLoading));

    for (int i = 0; i < 4; ++i) {
        CHECK(driver.loader().advanceStage(driver.controller()));
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
        tracker.collectAndRecord(driver, step);
    }

    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(driver.loader().isCompleted());
    CHECK(driver.loader().error().empty());
    CHECK(hasCue(tracker.history(), ShellAudioCueId::StateEnterLiveHunt));
    CHECK(hasCue(tracker.history(), ShellAudioCueId::LoadCompleted));
    CHECK(!hasCue(tracker.history(), ShellAudioCueId::LoadFailed));

    // Subsequent LiveHunt idle frame produces zero duplicate cues.
    const auto liveIdle = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    CHECK(tracker.collectAndRecord(driver, liveIdle).empty());
}

void testWin32RawInputAttachPauseResumeFlow() {
    using namespace pp::app;

    // 1. Portable RAWINPUTDEVICE flag computation and HID usage constants.
    CHECK(win32_raw_input::kUsagePageGeneric == 0x01u);
    CHECK(win32_raw_input::kUsageGenericMouse == 0x02u);

    RawMouseRegistrationOptions opts{};
    CHECK(computeRawMouseFlags(true, opts) == 0u);
    opts.disableLegacyMouseMessages = true;
    CHECK(computeRawMouseFlags(true, opts) == win32_raw_input::kFlagNoLegacy);
    opts.captureMouse = true;
    CHECK(computeRawMouseFlags(true, opts) ==
          (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse));
    opts.inputSink = true;
    CHECK(computeRawMouseFlags(true, opts) ==
          (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse |
           win32_raw_input::kFlagInputSink));
    // Unregister always maps strictly to RIDEV_REMOVE regardless of options.
    CHECK(computeRawMouseFlags(false, opts) == win32_raw_input::kFlagRemove);

    // 2. Win32WindowPump raw-mouse attachment defaults & safe WM_INPUT handling across
    //    LiveHunt -> PauseMenu -> WM_CAPTURECHANGED / WM_KILLFOCUS -> LiveHunt resume.
    AppShellWin32Host host;
    CHECK(!host.windowPump().isRawMouseAttached());
#ifdef _WIN32
    // Null HWND must fail cleanly without marking raw mouse attached.
    CHECK(!host.windowPump().attachRawMouse(nullptr, opts));
    CHECK(!host.windowPump().isRawMouseAttached());
    // Detach when not attached is a safe no-op returning true.
    CHECK(host.windowPump().detachRawMouse());
    CHECK(!host.windowPump().isRawMouseAttached());
#endif

    // Null/zero HRAWINPUT WM_INPUT packet must return handled=false without crashing.
    const WindowPumpResult nullRaw = host.dispatchWindowMessage(win32_msg::kInput, 0, 0);
    CHECK(!nullRaw.handled);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "raw_input_resume";
    entry.selection.title = "Raw Input Resume";
    entry.selection.zoneFile = "cretaceous13.zon";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().state() == AppState::LiveHunt);

    auto noop = [](double, const FrameInputSnapshot&) {};
    const double dt = 1.0 / 120.0;

    // Active LiveHunt frame with held movement, primary fire, and raw mouse delta.
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);
    host.dispatchWindowMessage(win32_msg::kLButtonDown, 0, 0);
    host.windowPump().accumulator().addWin32RawMouseCounts(18, -12);
    const auto liveRep = host.stepFrame(dt, 0.002, noop);
    CHECK(liveRep.session.controller.frame.state == AppState::LiveHunt);
    CHECK(host.windowPump().isFocused());

    // Enter PauseMenu via router and simulate WM_CAPTURECHANGED while holding W + LButton + raw delta.
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    host.dispatchWindowMessage(win32_msg::kLButtonDown, 0, 0);
    host.windowPump().accumulator().addWin32RawMouseCounts(40, 20);
    const auto capRes = host.dispatchWindowMessage(win32_msg::kCaptureChanged, 0, 0);
    CHECK(capRes.handled);
    CHECK(host.windowPump().isFocused());
    const RawFrameInput afterCap = host.windowPump().consumeFrameInput();
    CHECK(afterCap.hasKey(AppKey::W));
    CHECK(!afterCap.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(afterCap.mouseDeltaX, 0.0, 1e-5));
    CHECK(approxEq(afterCap.mouseDeltaY, 0.0, 1e-5));

    // Simulate WM_KILLFOCUS while still in PauseMenu: drops W, mouse, raw delta, and focus.
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);
    host.dispatchWindowMessage(win32_msg::kRButtonDown, 0, 0);
    host.windowPump().accumulator().addWin32RawMouseCounts(-35, 15);
    const auto blurRes = host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
    CHECK(blurRes.handled);
    CHECK(!host.windowPump().isFocused());
    const auto pausedBlurRep = host.stepFrame(dt, 0.002, noop);
    CHECK(pausedBlurRep.session.controller.frame.state == AppState::PauseMenu);
    CHECK(pausedBlurRep.session.controller.frame.stepsExecuted == 0);
    CHECK(pausedBlurRep.session.controller.frame.inputReleased);

    // Regain focus and resume into LiveHunt: no stale key, button, or raw-mouse delta leaks.
    host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
    CHECK(host.windowPump().isFocused());
    CHECK(host.driver().controller().shell().router().resume() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    const RawFrameInput onResume = host.windowPump().consumeFrameInput();
    CHECK(onResume.focused);
    CHECK(!onResume.hasKey(AppKey::W));
    CHECK(!onResume.hasMouse(AppMouseBtn::Left));
    CHECK(!onResume.hasMouse(AppMouseBtn::Right));
    CHECK(approxEq(onResume.mouseDeltaX, 0.0, 1e-5));
    CHECK(approxEq(onResume.mouseDeltaY, 0.0, 1e-5));
    CHECK(!host.windowPump().isRawMouseAttached());

    // WM_DESTROY clears transient input cleanly without crashing when raw mouse is detached.
    host.dispatchWindowMessage(win32_msg::kKeyDown, 'D', 0);
    const WindowPumpResult destroyRes = host.dispatchWindowMessage(win32_window_msg::kDestroy, 0, 0);
    CHECK(destroyRes.handled && destroyRes.destroyReceived);
    CHECK(!host.windowPump().isRawMouseAttached());
    const RawFrameInput afterDestroy = host.windowPump().consumeFrameInput();
    CHECK(!afterDestroy.hasKey(AppKey::D));
}

void testHeadlessScenarioHighRefreshCompetitiveUltrawide() {
    using namespace pp::app;

    AppShell seedShell;
    SettingsMenuModel model;
    model.syncFromShell(seedShell);
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    model.setResolution(3440, 1440);
    model.setRefreshHz(240);
    model.setAspectOverride(21.0f / 9.0f);
    model.apply(seedShell);

    const AppSettings initial = captureSettings(seedShell);
    CHECK(initial.display.width == 3440);
    CHECK(initial.display.height == 1440);
    CHECK(initial.display.refreshHz == 240);
    CHECK(!initial.display.vsync);
    CHECK(!initial.sensitivity.autoReload);
    CHECK(!initial.sensitivity.toggleCrouch);
    CHECK(approxEq(initial.display.aspectOverride, 21.0f / 9.0f, 1e-4));

    ContractCatalogEntry contract{};
    contract.selection.contractId = "hr_comp_uw";
    contract.selection.title = "Ultrawide 240Hz Trial";
    contract.selection.zoneFile = "cretaceous13.zon";
    contract.selection.missionKey = "hr_comp_uw:Mission";
    contract.timeOfDay = "08:00";

    pp::HuntSummary summary{};
    summary.missionId = "hr_comp_uw";
    summary.missionName = "Ultrawide 240Hz Trial";
    summary.mapName = "cretaceous13.zon";
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 1500;
    summary.maxPossibleReward = 1500;
    summary.elapsedSeconds = 62.5;

    HeadlessScenarioConfig cfg{};
    cfg.frameDtSeconds = 1.0 / 240.0;
    cfg.loadingFrames = 4;
    cfg.prePauseHuntFrames = 24;
    cfg.pauseFrames = 8;
    cfg.postPauseHuntFrames = 24;
    cfg.fpsCapOverride = 240;

    const HeadlessScenarioResult res = runHeadlessShellScenario(contract, initial, summary, cfg);
    CHECK(res.ok);
    CHECK(res.settingsRoundTripOk);
    CHECK(res.error.empty());
    CHECK(res.sawPauseInputRelease);
    CHECK(res.fixedStepsPrePause > 0);
    CHECK(res.fixedStepsWhilePaused == 0);
    CHECK(res.fixedStepsPostPause > 0);
    CHECK(res.totalFixedSteps == static_cast<std::uint64_t>(res.fixedStepsPrePause + res.fixedStepsPostPause));
    CHECK(res.finalState == AppState::TrophySummary);
    CHECK(res.samplePaceDecision.active);
    CHECK(approxEq(res.samplePaceDecision.targetFrameSeconds, 1.0 / 240.0, 1e-8));
    CHECK(!res.samplePaceDecision.overBudget);
    CHECK(res.briefing.valid());
    CHECK(res.briefing.title == "Ultrawide 240Hz Trial");

    const std::vector<AppState> expectedStates = {
        AppState::MainMenu,
        AppState::ContractBriefing,
        AppState::Loading,
        AppState::LiveHunt,
        AppState::PauseMenu,
        AppState::LiveHunt,
        AppState::TrophySummary,
    };
    CHECK(res.visitedStates == expectedStates);

    // Confirm serialized settings round-trip retains ultrawide aspectOverride, 240 Hz, and preset toggles.
    AppSettings parsed{};
    const AppSettingsParseResult parseRes = parseAppSettings(res.serializedSettings, parsed);
    CHECK(parseRes.ok && parseRes.malformedLines == 0);
    CHECK(parsed.display.width == 3440);
    CHECK(parsed.display.height == 1440);
    CHECK(parsed.display.refreshHz == 240);
    CHECK(!parsed.display.vsync);
    CHECK(!parsed.sensitivity.autoReload);
    CHECK(!parsed.sensitivity.toggleCrouch);
    CHECK(approxEq(parsed.display.aspectOverride, 21.0f / 9.0f, 1e-4));
}

void testMultiSpeciesMissionTriggerBriefingAndTrophyConsistency() {
    using namespace pp::app;

    const int allBits = dino_species_mask::kAllKnownBits;
    std::ostringstream sss;
    sss << "object M_AllSpecies:Mission\n"
        << "{\n"
        << "  set name \"Apex All-Species Contract\"\n"
        << "  set mapname \"cretaceous13.zon\"\n"
        << "  set timeofday \"06:30\"\n"
        << "  set desc \"Track target across dense multi-species basin.\"\n"
        << "  set trigger1 \"TRex 2500 Male 0 2 " << allBits << " 900 0 0 4 42 12000\"\n"
        << "  set trophyhunt \"yes\"\n"
        << "}\n"
        << "object M_EggRun:Mission\n"
        << "{\n"
        << "  set name \"Quetzal Egg Recovery\"\n"
        << "  set mapname \"cretaceous07.zon\"\n"
        << "  set trigger1 \"Quetzalcoatlus 900 Any 1 3 "
        << (dino_species_mask::kUtahraptor | dino_species_mask::kTroodon)
        << " 480 0 0 1 43 0\"\n"
        << "}\n";

    const auto doc = pp::sss::parse(sss.str());
    const auto catalog = buildContractCatalog(doc);
    CHECK(catalog.size() == 2u);
    CHECK(filterTrophyHunts(catalog).size() == 1u);
    CHECK(filterContractsBySpecies(catalog, "trex").size() == 1u);
    CHECK(filterContractsBySpecies(catalog, "quetzalcoatlus").size() == 1u);

    const ContractCatalogEntry* allEntry = findContractById(catalog, "M_AllSpecies");
    CHECK(allEntry != nullptr);
    CHECK(allEntry->hasParsedTrigger1);
    CHECK(allEntry->parsedTrigger1.isPayByPound());
    CHECK(allEntry->isTrophyHunt);

    const BriefingCard brief = buildBriefingCard(*allEntry);
    CHECK(brief.valid());
    CHECK(brief.targetSpecies == "TRex");
    CHECK(brief.quantity == 2);
    CHECK(brief.payDollars == 2500);
    CHECK(brief.isPayByPound);
    CHECK(brief.isTrophyHunt);
    CHECK(brief.weightReqPounds == 12000);
    CHECK(brief.otherSpecies.size() == 9u);

    const std::string briefText = formatBriefingCardText(brief);
    CHECK(briefText.find("Apex All-Species Contract (M_AllSpecies)") != std::string::npos);
    CHECK(briefText.find("TRex x2 [Male] (Any)") != std::string::npos);
    CHECK(briefText.find("$2500 (by weight)") != std::string::npos);
    CHECK(briefText.find("Limit: 15:00") != std::string::npos);
    CHECK(briefText.find("Min Weight: 12000 lb") != std::string::npos);
    CHECK(briefText.find("Type: Trophy Hunt") != std::string::npos);
    for (const std::string& sp : decodeOtherDinosMask(allBits)) {
        CHECK(briefText.find(sp) != std::string::npos);
    }

    const ContractCatalogEntry* eggEntry = findContractById(catalog, "M_EggRun");
    CHECK(eggEntry != nullptr);
    const BriefingCard eggBrief = buildBriefingCard(*eggEntry);
    CHECK(eggBrief.isEggMission);
    CHECK(eggBrief.aliveRequired);
    CHECK(eggBrief.otherSpecies.size() == 2u);
    const std::string eggBriefText = formatBriefingCardText(eggBrief);
    CHECK(eggBriefText.find("Type: Egg Retrieval") != std::string::npos);
    CHECK(eggBriefText.find("Utahraptor, Troodon") != std::string::npos);

    // Build a matching multi-objective, multi-species HuntSummary and verify TrophyCard renders all lines.
    pp::HuntSummary summary{};
    summary.missionId = allEntry->selection.contractId;
    summary.missionName = allEntry->selection.title;
    summary.mapName = allEntry->selection.zoneFile;
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 3250;
    summary.maxPossibleReward = 3500;
    summary.elapsedSeconds = 542.0;
    summary.timeLimitSeconds = 900.0;
    summary.hasTimeLimit = true;
    summary.completedRequiredObjectives = 2u;
    summary.requiredObjectives = 2u;
    summary.completedOptionalObjectives = 1u;
    summary.optionalObjectives = 1u;
    summary.heaviestTargetWeight = 13450.5f;

    pp::ObjectiveProgressSnapshot o1{};
    o1.id = "obj_trex";
    o1.label = "Harvest TRex Pair";
    o1.role = pp::ObjectiveRole::Required;
    o1.status = pp::ObjectiveStatus::Completed;
    o1.currentCount = 2u;
    o1.targetCount = 2u;
    o1.earnedReward = 2500;
    pp::ObjectiveProgressSnapshot o2{};
    o2.id = "obj_bonus";
    o2.label = "Sedate Troodon Scout";
    o2.role = pp::ObjectiveRole::Optional;
    o2.status = pp::ObjectiveStatus::Completed;
    o2.currentCount = 1u;
    o2.targetCount = 1u;
    o2.earnedReward = 750;
    summary.objectives = {o1, o2};

    pp::SpeciesTally s1{};
    s1.speciesTag = "TRex";
    s1.totalTaken = 2u;
    s1.defeatedCount = 2u;
    s1.sedatedCount = 0u;
    s1.heaviestWeight = 13450.5f;
    pp::SpeciesTally s2{};
    s2.speciesTag = "Utahraptor";
    s2.totalTaken = 1u;
    s2.defeatedCount = 0u;
    s2.sedatedCount = 1u;
    s2.heaviestWeight = 620.0f;
    pp::SpeciesTally s3{};
    s3.speciesTag = "Quetzalcoatlus";
    s3.totalTaken = 1u;
    s3.defeatedCount = 1u;
    s3.sedatedCount = 0u;
    s3.heaviestWeight = 480.2f;
    summary.speciesTallies = {s1, s2, s3};

    const TrophyCard trophy = buildTrophyCard(summary);
    CHECK(trophy.succeeded());
    CHECK(trophy.objectives.size() == 2u);
    CHECK(trophy.speciesLines.size() == 3u);
    CHECK(trophy.objectives[0].roleText == "Required");
    CHECK(trophy.objectives[1].roleText == "Optional");

    const std::string trophyText = formatTrophyCardText(trophy);
    CHECK(trophyText.find("Mission: Apex All-Species Contract  Map: cretaceous13.zon") != std::string::npos);
    CHECK(trophyText.find("Status: Succeeded") != std::string::npos);
    CHECK(trophyText.find("Payout: $3250 / $3500") != std::string::npos);
    CHECK(trophyText.find("Time: 9:02 / 15:00") != std::string::npos);
    CHECK(trophyText.find("Objectives: 2/2 required, 1/1 optional") != std::string::npos);
    CHECK(trophyText.find("Heaviest Target: 13450.5 lb") != std::string::npos);
    CHECK(trophyText.find("Species: TRex (total=2, defeated=2, sedated=0, max=13450.5 lb)") != std::string::npos);
    CHECK(trophyText.find("Species: Utahraptor (total=1, defeated=0, sedated=1, max=620.0 lb)") != std::string::npos);
    CHECK(trophyText.find("Species: Quetzalcoatlus (total=1, defeated=1, sedated=0, max=480.2 lb)") != std::string::npos);
}

void testShellHudPauseSnapshotControllerCouchPresetAndRevert() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "couch_sync_01";
    entry.selection.title = "Couch Sync Hunt";
    entry.selection.zoneFile = "cretaceous13.zon";
    driver.controller().setCatalog({entry});

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    auto noop = [](double, const FrameInputSnapshot&) {};
    driver.advanceFrame(0.05, RawFrameInput{}, noop);
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();

    // Open pause settings overlay and verify clean state across both prompt device families.
    CHECK(driver.openSettings());
    ShellHudViewState cleanKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(cleanKm.hasActivePause);
    CHECK(cleanKm.settingsOpen);
    CHECK(!cleanKm.settingsDirty);
    CHECK(cleanKm.settingsDiffSummary.empty());
    CHECK(cleanKm.pause.pendingSettingsDiff.empty());
    CHECK(cleanKm.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
    CHECK(formatShellHudStatusLine(cleanKm).find("pending=[") == std::string::npos);

    // Apply ControllerCouch preset plus an extra FOV edit while dirty.
    applySettingsPreset(driver.settingsModel(), ShellSettingsPreset::ControllerCouch);
    driver.settingsModel().setVerticalFovDegrees(72.0f);
    CHECK(driver.settingsModel().isDirty());
    const std::string expectedDiff = driver.settingsModel().diffSummaryLine();
    CHECK(!expectedDiff.empty());

    // Keyboard/Mouse view keeps footer, settingsDiffSummary, and PauseSnapshot::pendingSettingsDiff aligned.
    ShellHudViewState dirtyKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(dirtyKm.settingsOpen && dirtyKm.settingsDirty);
    CHECK(dirtyKm.settingsDiffSummary == expectedDiff);
    CHECK(dirtyKm.pause.pendingSettingsDiff == expectedDiff);
    CHECK(dirtyKm.pauseSettingsFooterText.find("Apply / Revert (" + expectedDiff + ")") != std::string::npos);
    CHECK(formatShellHudStatusLine(dirtyKm).find("pending=[" + expectedDiff + "]") != std::string::npos);
    CHECK(formatShellHudOverlaySummary(dirtyKm).find("pending: " + expectedDiff) != std::string::npos);

    // Gamepad view keeps the same diff synchronization while updating prompt device labels.
    ShellHudViewState dirtyPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(dirtyPad.promptDevice == PromptDeviceFamily::Gamepad);
    CHECK(dirtyPad.settingsDiffSummary == expectedDiff);
    CHECK(dirtyPad.pause.pendingSettingsDiff == expectedDiff);
    CHECK(dirtyPad.pauseSettingsFooterText.find("Apply / Revert (" + expectedDiff + ")") != std::string::npos);

    // Revert clears diff everywhere simultaneously without mutating committed shell display/controls.
    const float committedFov = driver.controller().shell().display().verticalFovDegrees;
    driver.settingsModel().revert();
    CHECK(!driver.settingsModel().isDirty());
    ShellHudViewState revertedKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(revertedKm.settingsOpen);
    CHECK(!revertedKm.settingsDirty);
    CHECK(revertedKm.settingsDiffSummary.empty());
    CHECK(revertedKm.pause.pendingSettingsDiff.empty());
    CHECK(revertedKm.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
    CHECK(formatShellHudStatusLine(revertedKm).find("pending=[") == std::string::npos);
    CHECK(formatShellHudOverlaySummary(revertedKm).find("pending: ") == std::string::npos);
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, committedFov, 1e-4));
}

void testWin32DisplayModeTransitionsAndShutdownSummary() {
    using namespace pp::app;

    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_app_shell_display_mode_shutdown";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    const std::filesystem::path iniPath = tmpDir / "settings.ini";
    const std::string iniStr = iniPath.string();

    const char* argv[] = {
        "display_mode_host",
        "--settings", iniStr.c_str(),
        "--width", "1920",
        "--height", "1080",
        "--refresh", "144",
        "--mode", "exclusive",
        "--no-vsync",
    };

    AppShellWin32Host host;
    const auto startup = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    CHECK(startup.ok && !startup.exitEarly);

    const RectPx monitorBounds{0, 0, 2560, 1440};
    const RectPx monitorWorkArea{0, 0, 2560, 1400};

    // ExclusiveFullscreen (already set by CLI, so first apply is a no-op)
    // -> BorderlessFullscreen -> Windowed transition verification.
    const DisplayMode sequence[] = {
        DisplayMode::ExclusiveFullscreen,
        DisplayMode::BorderlessFullscreen,
        DisplayMode::Windowed,
    };
    for (std::size_t i = 0; i < 3; ++i) {
        const DisplayMode mode = sequence[i];
        host.driver().settingsModel().setDisplayMode(mode);
        CHECK(host.applyWorkingSettings() == (i != 0));

        const DisplayConfig disp = host.driver().controller().shell().display();
        CHECK(disp.mode == mode);
        const std::string modeStr = displayModeName(mode);
        const std::string dispLine = formatDisplaySummaryLine(disp);
        CHECK(dispLine.find("mode=" + modeStr) != std::string::npos);
        CHECK(dispLine.find("res=1920x1080@144Hz") != std::string::npos);

        const RectPx rect = computeWindowRect(disp, monitorWorkArea, monitorBounds);
        CHECK(rect.valid());
        if (mode == DisplayMode::Windowed) {
            CHECK(rect.width() == 1920 && rect.height() == 1080);
            CHECK(rect.left == 320 && rect.top == 160);
        } else {
            CHECK(rect.width() == 2560 && rect.height() == 1440);
        }

        const std::string previewShutdown = host.formatShutdownSummary(false, false);
        CHECK(previewShutdown.find("settings=skipped") != std::string::npos);
        CHECK(previewShutdown.find(dispLine) != std::string::npos);
    }

    // Also cycle back to ExclusiveFullscreen and BorderlessFullscreen via driver to confirm round-trip.
    host.driver().settingsModel().setDisplayMode(DisplayMode::ExclusiveFullscreen);
    CHECK(host.applyWorkingSettings());
    CHECK(formatDisplaySummaryLine(host.driver().controller().shell().display())
              .find("mode=ExclusiveFullscreen") != std::string::npos);

    host.driver().settingsModel().setDisplayMode(DisplayMode::BorderlessFullscreen);
    CHECK(host.applyWorkingSettings());
    const std::string finalDispLine = formatDisplaySummaryLine(host.driver().controller().shell().display());
    CHECK(finalDispLine.find("mode=BorderlessFullscreen") != std::string::npos);

    // Shutdown with persistSettings=false returns true (no write error), reports
    // settings=skipped, and does not create the INI file.
    CHECK(host.shutdown(false));
    CHECK(host.shouldQuit());
    CHECK(!std::filesystem::exists(iniPath, ec));
    CHECK(host.lastShutdownSummary().find("settings=skipped") != std::string::npos);
    CHECK(host.lastShutdownSummary().find(finalDispLine) != std::string::npos);

    std::filesystem::remove_all(tmpDir, ec);
}

void testMenuNavWrapAroundAndHoverOverrideWithSettingsFocusLoss() {
    using namespace pp::app;

    ShellController ctrl;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "nav_wrap_01";
    entry.selection.title = "Nav Wrap Trial";
    entry.selection.zoneFile = "cretaceous13.zon";
    ctrl.setCatalog({entry});

    auto noop = [](double, const FrameInputSnapshot&) {};
    const double dt = 1.0 / 60.0;

    // 1. MainMenu: settings overlay open, focus loss resets nav edge tracker cleanly.
    CHECK(ctrl.activateMenuItemId("settings"));
    CHECK(ctrl.isSettingsOpen());
    RawFrameInput heldDownBlur{};
    heldDownBlur.focused = false;
    heldDownBlur.setKey(AppKey::Down, true);
    heldDownBlur.setKey(AppKey::Enter, true);
    const auto mainBlurRep = ctrl.advanceFrame(dt, heldDownBlur, noop);
    CHECK(mainBlurRep.settingsOpen);
    CHECK(mainBlurRep.activatedItemId.empty());
    CHECK(!mainBlurRep.cancelled);
    // Focus returns with Escape pressed to close settings overlay.
    RawFrameInput esc{};
    esc.focused = true;
    esc.setKey(AppKey::Escape, true);
    const auto closeMainSettings = ctrl.advanceFrame(dt, esc, noop);
    CHECK(!closeMainSettings.settingsOpen);
    CHECK(closeMainSettings.cancelled);
    CHECK(ctrl.shell().router().state() == AppState::MainMenu);

    // 2. ContractBriefing: wrap-around prev/next, mouse-hover override, and focus-loss edge reset.
    CHECK(ctrl.selectCatalogContractByIndex(0));
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
    CHECK(!ctrl.activateMenuItemId("settings")); // settings overlay unsupported on briefing
    CHECK(ctrl.menu().itemCount() == 2u);
    CHECK(ctrl.menu().selectedIndex() == 0);

    RawFrameInput idle{};
    ctrl.advanceFrame(dt, idle, noop);

    // Up wraps 0 -> 1.
    RawFrameInput upKey{};
    upKey.setKey(AppKey::Up, true);
    ctrl.advanceFrame(dt, upKey, noop);
    CHECK(ctrl.menu().selectedIndex() == 1);

    // Down wraps 1 -> 0.
    ctrl.advanceFrame(dt, idle, noop);
    RawFrameInput downKey{};
    downKey.setKey(AppKey::Down, true);
    ctrl.advanceFrame(dt, downKey, noop);
    CHECK(ctrl.menu().selectedIndex() == 0);

    // Hover index 1 overrides focus; focus loss drops held Enter without activating.
    ctrl.advanceFrame(dt, idle, noop);
    ctrl.advanceFrame(dt, idle, noop, 1.0f, 1.0f, 1, false);
    CHECK(ctrl.menu().selectedIndex() == 1);
    RawFrameInput blurEnter{};
    blurEnter.focused = false;
    blurEnter.setKey(AppKey::Enter, true);
    const auto briefBlur = ctrl.advanceFrame(dt, blurEnter, noop);
    CHECK(briefBlur.stateAfter == AppState::ContractBriefing);
    CHECK(briefBlur.activatedItemId.empty());

    // Enter hunt -> complete -> TrophySummary.
    CHECK(ctrl.activateMenuItemId("start_hunt"));
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    pp::HuntSummary hs{};
    hs.missionId = "nav_wrap_01";
    hs.missionName = "Nav Wrap Trial";
    hs.status = pp::MissionStatus::Succeeded;
    CHECK(ctrl.shell().router().completeHunt(hs) == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::TrophySummary);
    CHECK(!ctrl.activateMenuItemId("settings")); // settings overlay unsupported on trophy summary
    CHECK(ctrl.menu().itemCount() == 3u);
    CHECK(ctrl.menu().selectedIndex() == 0);

    // 3. TrophySummary: Up wraps 0 -> 2, hover overrides to 1, disabled item skipped, hover click activates briefing.
    ctrl.advanceFrame(dt, idle, noop);
    ctrl.advanceFrame(dt, upKey, noop);
    CHECK(ctrl.menu().selectedIndex() == 2);

    ctrl.advanceFrame(dt, idle, noop);
    ctrl.advanceFrame(dt, idle, noop, 1.0f, 1.0f, 1, false);
    CHECK(ctrl.menu().selectedIndex() == 1);

    // Disable item 1 -> selection advances to item 2; re-enable -> hover-click returns to ContractBriefing.
    CHECK(ctrl.menu().setItemEnabled(1, false));
    CHECK(ctrl.menu().selectedIndex() == 2);
    CHECK(ctrl.menu().setItemEnabled(1, true));
    const auto hoverClick = ctrl.advanceFrame(dt, idle, noop, 1.0f, 1.0f, 1, true);
    CHECK(hoverClick.activatedItemId == "briefing");
    CHECK(hoverClick.stateAfter == AppState::ContractBriefing);
}

void testAudioCuePauseSettingsRevertRestartAndReplayRollover() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_restart_replay";
    entry.selection.title = "Cue Restart Replay";
    entry.selection.zoneFile = "cretaceous13.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);

    auto noop = [](double, const FrameInputSnapshot&) {};
    const double dt = 1.0 / 60.0;

    // Briefing -> Loading -> LiveHunt -> PauseMenu.
    CHECK(driver.activateMenuItemId("start_hunt"));
    const auto sLoad = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto loadCues = tracker.collectAndRecord(driver, sLoad);
    CHECK(!loadCues.empty() && loadCues.front().id == ShellAudioCueId::StateEnterLoading);

    CHECK(driver.completeLoad());
    const auto sLive = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto liveCues = tracker.collectAndRecord(driver, sLive);
    CHECK(!liveCues.empty() && liveCues.front().id == ShellAudioCueId::StateEnterLiveHunt);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    const auto sPause = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto pauseCues = tracker.collectAndRecord(driver, sPause);
    CHECK(!pauseCues.empty() && pauseCues.front().id == ShellAudioCueId::StateEnterPauseMenu);

    // Open settings overlay in PauseMenu, make a dirty FOV edit, then cancel via Escape to auto-revert.
    const float committedFov = driver.controller().shell().display().verticalFovDegrees;
    CHECK(driver.openSettings());
    const auto sOpen = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto openCues = tracker.collectAndRecord(driver, sOpen);
    CHECK(openCues.size() == 1u && openCues[0].id == ShellAudioCueId::SettingsOpened);

    driver.settingsModel().setVerticalFovDegrees(committedFov + 12.0f);
    CHECK(driver.settingsModel().isDirty());

    RawFrameInput esc{};
    esc.setKey(AppKey::Escape, true);
    const auto sCancel = driver.advanceFrame(dt, esc, noop);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, committedFov, 1e-4));
    const auto cancelCues = tracker.collectAndRecord(driver, sCancel);
    CHECK(cancelCues.size() >= 2u);
    CHECK(cancelCues[0].id == ShellAudioCueId::MenuCancel);
    CHECK(cancelCues[1].id == ShellAudioCueId::SettingsClosed);

    // PauseMenu -> restartHunt() -> Loading -> HuntRestarted cue ordering.
    CHECK(driver.restartHunt("restarting"));
    const auto sRestart = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto restartCues = tracker.collectAndRecord(driver, sRestart);
    CHECK(restartCues.size() >= 2u);
    CHECK(restartCues[0].id == ShellAudioCueId::StateEnterLoading);
    CHECK(restartCues[1].id == ShellAudioCueId::HuntRestarted);
    CHECK(restartCues[1].detail == "cue_restart_replay");

    // Complete load -> LiveHunt -> TrophySummary.
    CHECK(driver.completeLoad());
    const auto sLive2 = driver.advanceFrame(dt, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sLive2);

    pp::HuntSummary hs{};
    hs.missionId = "cue_restart_replay";
    hs.missionName = "Cue Restart Replay";
    hs.status = pp::MissionStatus::Succeeded;
    CHECK(driver.controller().shell().router().completeHunt(hs) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    const auto sTrophy = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto trophyCues = tracker.collectAndRecord(driver, sTrophy);
    CHECK(!trophyCues.empty() && trophyCues.front().id == ShellAudioCueId::StateEnterTrophySummary);

    // TrophySummary -> activate "replay" -> Loading + HuntRestarted ordering.
    CHECK(driver.activateMenuItemId("replay"));
    const auto sReplay = driver.advanceFrame(dt, RawFrameInput{}, noop);
    const auto replayCues = tracker.collectAndRecord(driver, sReplay);
    CHECK(replayCues.size() >= 2u);
    CHECK(replayCues[0].id == ShellAudioCueId::StateEnterLoading);
    CHECK(replayCues[1].id == ShellAudioCueId::HuntRestarted);

    // setMaxHistory(4) rollover keeps only the 4 most recent cues in exact order.
    CHECK(tracker.history().size() == 4u);
    const std::string histText = formatShellAudioCueHistory(tracker.history());
    CHECK(histText.find("StateEnterTrophySummary") != std::string::npos);
    CHECK(histText.find("StateEnterLoading") != std::string::npos);
    CHECK(histText.find("HuntRestarted(cue_restart_replay)") != std::string::npos);
    CHECK(tracker.history().back().id == replayCues.back().id);
}

void testFieldSessionBridgeCrouchSprintZoomAndEdgesAt120And240Hz() {
    using namespace pp::app;

    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    auto makeSession = [](const char* id) {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = id;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        return pp::FieldSession(sCfg);
    };

    auto runCase = [&](int refreshHz, bool crouch, bool sprint, bool singleBigFrame) {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.refreshHz = refreshHz;
        shell.setDisplay(disp);

        CHECK(shell.router().selectContract(ContractSelection{"edge_120_240", "Edge Test", "flat.z"}) ==
              TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        shell.clock().reset();

        pp::GroundWalkState walkState{};
        pp::FieldSession session = makeSession("edge_120_240");
        CHECK(session.isValid());

        RawFrameInput moveIn{};
        moveIn.focused = true;
        moveIn.setKey(AppKey::W, true);
        if (crouch) {
            moveIn.setKey(AppKey::C, true);
        }
        if (sprint) {
            moveIn.setKey(AppKey::LeftShift, true);
        }
        moveIn.setMouse(AppMouseBtn::Left, true);
        moveIn.setKey(AppKey::R, true);
        moveIn.mouseDeltaX = 16.0f;
        moveIn.mouseDeltaY = -8.0f;

        if (singleBigFrame) {
            const auto res = advanceAppShellWithFieldSession(
                shell, walkState, session, 3.0 / 60.0, moveIn, flatSampler,
                pp::GroundWalkConfig{}, false, false, 1.0f);
            CHECK(res.frame.stepsExecuted == 3);
        } else {
            const auto r1 = advanceAppShellWithFieldSession(
                shell, walkState, session, 1.0 / 60.0, moveIn, flatSampler,
                pp::GroundWalkConfig{}, false, false, 1.0f);
            CHECK(r1.frame.stepsExecuted == 1);

            RawFrameInput holdIn{};
            holdIn.focused = true;
            holdIn.setKey(AppKey::W, true);
            if (crouch) {
                holdIn.setKey(AppKey::C, true);
            }
            if (sprint) {
                holdIn.setKey(AppKey::LeftShift, true);
            }
            holdIn.setMouse(AppMouseBtn::Left, true);

            const auto r2 = advanceAppShellWithFieldSession(
                shell, walkState, session, 1.0 / 60.0, holdIn, flatSampler,
                pp::GroundWalkConfig{}, false, false, 0.0f);
            const auto r3 = advanceAppShellWithFieldSession(
                shell, walkState, session, 1.0 / 60.0, holdIn, flatSampler,
                pp::GroundWalkConfig{}, false, false, 0.0f);
            CHECK(r2.frame.stepsExecuted == 1);
            CHECK(r3.frame.stepsExecuted == 1);
        }

        struct Outcome {
            float dist;
            float yaw;
            float pitch;
            float effectiveZoom;
        };
        return Outcome{
            std::hypot(walkState.x, walkState.z),
            walkState.yaw,
            walkState.pitch,
            session.weaponState().effectiveZoom,
        };
    };

    for (int hz : {120, 240}) {
        const auto big = runCase(hz, true, true, true);
        const auto split = runCase(hz, true, true, false);
        const auto crouchOnly = runCase(hz, true, false, false);
        const auto sprintOnly = runCase(hz, false, true, false);

        // Single-consumption look, reload, and zoomDelta match 3 split frames identically.
        CHECK(approxEq(big.yaw, split.yaw, 1e-4));
        CHECK(approxEq(big.pitch, split.pitch, 1e-4));
        CHECK(approxEq(big.effectiveZoom, split.effectiveZoom, 1e-4));

        // Crouch overrides sprint: distance matches crouchOnly and is strictly less than sprintOnly.
        CHECK(approxEq(split.dist, crouchOnly.dist, 1e-4));
        CHECK(split.dist < sprintOnly.dist);
    }
}

void testWin32DisplayChangeDpiMinimizeRestoreSecondaryMonitor() {
    using namespace pp::app;

    auto packSize = [](std::int32_t w, std::int32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(w) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(h) & 0xFFFFu) << 16));
    };
    auto packDpi = [](std::int32_t dpiX, std::int32_t dpiY) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            (static_cast<std::uint32_t>(dpiX) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(dpiY) & 0xFFFFu) << 16));
    };

    const char* argv[] = {
        "sec_mon_host",
        "--width", "1280",
        "--height", "720",
        "--refresh", "144",
        "--mode", "windowed",
    };

    AppShellWin32Host host;
    const auto startup = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    CHECK(startup.ok && !startup.exitEarly);

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Establish initial client size.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1280, 720));
    const auto rInit = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(rInit.displayResized);
    CHECK(rInit.clientWidth == 1280 && rInit.clientHeight == 720);

    // WM_DISPLAYCHANGE + WM_DPICHANGED + WM_SIZE(MINIMIZED).
    host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32u, packSize(2560, 1440));
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, packDpi(144, 144), 0);
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    CHECK(host.isMinimized());
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5, 1e-4));

    const auto rMin = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(rMin.displayChanged);
    CHECK(rMin.displayChangeWidth == 2560 && rMin.displayChangeHeight == 1440);
    CHECK(rMin.dpiChanged && rMin.dpiX == 144 && rMin.prevDpi == kWin32DefaultDpi);
    CHECK(!rMin.displayResized);
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    // WM_SIZE(RESTORED) preserves previous client dimensions (not clobbered to 0x0).
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1280, 720));
    CHECK(!host.isMinimized());
    const auto rRestore = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(rRestore.displayResized);
    CHECK(rRestore.prevClientWidth == 1280 && rRestore.prevClientHeight == 720);
    CHECK(rRestore.clientWidth == 1280 && rRestore.clientHeight == 720);

    // Secondary monitor bounds (offset to x=1920) keep windowed 1280x720 centered in work area.
    const RectPx secBounds{1920, 0, 4480, 1440};
    const RectPx secWork{1920, 0, 4480, 1400};
    const RectPx centered = computeWindowRect(host.driver().controller().shell().display(), secWork, secBounds);
    CHECK(centered.valid());
    CHECK(centered.width() == 1280 && centered.height() == 720);
    CHECK(centered.left == 1920 + (2560 - 1280) / 2);
    CHECK(centered.top == (1400 - 720) / 2);
}

void testHudWeaponSlotBarAndPauseSettingsFooterAcrossFamilies() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_slots_footer";
    entry.selection.title = "HUD Slots Footer";
    entry.selection.zoneFile = "test.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    // Rebind weapon slots 1..6 and set distinct Pause/Cancel bindings across KB+M and Gamepad.
    driver.settingsModel().syncFromShell(driver.controller().shell());
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot1, AppKey::Q).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot2, AppKey::E).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot3, AppKey::F).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot4, AppKey::Tab).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot5, AppKey::M).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Slot6, AppKey::R).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot1, AppPadBtn::DPadUp).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot2, AppPadBtn::DPadRight).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot3, AppPadBtn::DPadDown).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot4, AppPadBtn::DPadLeft).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot5, AppPadBtn::LB).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Slot6, AppPadBtn::RB).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Pause, AppKey::BracketLeft).ok);
    CHECK(driver.settingsModel().rebindKeyWithReport(AppAction::Cancel, AppKey::Escape).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Pause, AppPadBtn::Start).ok);
    CHECK(driver.settingsModel().rebindPadWithReport(AppAction::Cancel, AppPadBtn::East).ok);
    CHECK(driver.applySettings());

    // Enter LiveHunt and verify weaponSlotBarText reflects rebound slots for both device families.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    const ShellHudViewState liveKbm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveKbm.weaponSlotHints.size() == 6);
    CHECK(liveKbm.weaponSlotBarText.find("[Q] 1") != std::string::npos);
    CHECK(liveKbm.weaponSlotBarText.find("[E] 2") != std::string::npos);
    CHECK(liveKbm.weaponSlotBarText.find("[F] 3") != std::string::npos);
    CHECK(liveKbm.weaponSlotBarText.find("[Tab] 4") != std::string::npos);
    CHECK(liveKbm.weaponSlotBarText.find("[M] 5") != std::string::npos);
    CHECK(liveKbm.weaponSlotBarText.find("[R] 6") != std::string::npos);
    CHECK(liveKbm.pauseSettingsFooterText.empty());

    const ShellHudViewState livePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(livePad.weaponSlotHints.size() == 6);
    CHECK(livePad.weaponSlotBarText.find("[DPadUp] 1") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[DPadRight] 2") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[DPadDown] 3") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[DPadLeft] 4") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[LB] 5") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[RB] 6") != std::string::npos);

    // Pause -> open settings overlay -> make dirty FOV edit and inspect pauseSettingsFooterText.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
    CHECK(driver.activateMenuItemId("settings"));
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.controller().shouldSuppressPauseToggle());
    CHECK(!driver.controller().pauseAndCancelShareBinding());

    driver.settingsModel().setVerticalFovDegrees(92.0f);
    CHECK(driver.settingsModel().isDirty());

    const ShellHudViewState pauseKbm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(pauseKbm.hasActivePause && pauseKbm.settingsOpen && pauseKbm.settingsDirty);
    CHECK(pauseKbm.pauseToggleSuppressed);
    CHECK(pauseKbm.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
    CHECK(pauseKbm.pauseSettingsFooterText.find("[[] Pause (Suppressed)") != std::string::npos);
    CHECK(pauseKbm.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(pauseKbm.pauseSettingsFooterText.find("display.cl_fov") != std::string::npos);

    const ShellHudViewState pausePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(pausePad.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(pausePad.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(pausePad.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(pausePad.pauseSettingsFooterText.find("display.cl_fov") != std::string::npos);

    // Reverting clears dirty diff from pauseSettingsFooterText while keeping suppressed Pause hint.
    driver.settingsModel().revert();
    const ShellHudViewState pauseClean = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(!pauseClean.settingsDirty);
    CHECK(pauseClean.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(pauseClean.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(pauseClean.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
}

void testContractCatalogFilteringAndShellHostPresetFpsCapInit() {
    using namespace pp::app;

    const std::string sssText =
        "object Mission\n"
        "{\n"
        "  set name \"Base Template\"\n"
        "  set mapname \"base.zon\"\n"
        "}\n"
        "object RandomMission:Mission\n"
        "{\n"
        "  set name \"Random Template\"\n"
        "  set random \"yes\"\n"
        "}\n"
        "object m_raptor:Mission\n"
        "{\n"
        "  set name \"Raptor Pack\"\n"
        "  set mapname \"raptor_ridge.zon\"\n"
        "  set timeofday \"06:30\"\n"
        "  set trophyhunt \"yes\"\n"
        "  set trigger1 \"Utahraptor 2500 male 0 2 33 600 0 0 0 11 450\"\n"
        "}\n"
        "object m_trex_egg:Mission\n"
        "{\n"
        "  set name \"Rex Egg Run\"\n"
        "  set mapname \"volcano.zon\"\n"
        "  set trophyhunt \"no\"\n"
        "  set trigger1 \"TRex 5000 any 1 1 10 900 0 0 1 12 0\"\n"
        "}\n"
        "object m_trike_lb:Mission\n"
        "{\n"
        "  set name \"Heavy Trike\"\n"
        "  set mapname \"plains.zon\"\n"
        "  set trophyhunt \"yes\"\n"
        "  set trigger1 \"Triceratops 1200 male 0 1 5 480 0 0 4 13 3200\"\n"
        "}\n";

    const auto doc = pp::sss::parse(sssText);
    const auto catalog = buildContractCatalog(doc);
    CHECK(catalog.size() == 3); // Base and Random templates skipped by default.

    CHECK(filterContractsBySpecies(catalog, "").empty());
    const auto raptors = filterContractsBySpecies(catalog, "utahraptor");
    CHECK(raptors.size() == 1);
    CHECK(raptors[0]->selection.contractId == "m_raptor");

    const auto trophyHunts = filterTrophyHunts(catalog);
    CHECK(trophyHunts.size() == 2);
    CHECK(trophyHunts[0]->selection.contractId == "m_raptor");
    CHECK(trophyHunts[1]->selection.contractId == "m_trike_lb");

    const BriefingCard eggCard = buildBriefingCard(*findContractById(catalog, "m_trex_egg"));
    CHECK(eggCard.valid());
    CHECK(eggCard.isEggMission && !eggCard.isPayByPound && !eggCard.isTrophyHunt);
    CHECK(eggCard.aliveRequired);
    CHECK(eggCard.otherSpecies.size() == 2); // Utahraptor (2) | Iguanodon (8)

    const BriefingCard lbCard = buildBriefingCard(*findContractById(catalog, "m_trike_lb"));
    CHECK(lbCard.isPayByPound && lbCard.isTrophyHunt && !lbCard.isEggMission);
    CHECK(lbCard.weightReqPounds == 3200);

    // Write temp SSS file and initialize ShellHostSession with --contract, --preset, and --fps-cap.
    const std::filesystem::path sssPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_catalog_host_init_test.sss";
    std::error_code ec;
    std::filesystem::remove(sssPath, ec);
    {
        std::ofstream out(sssPath);
        CHECK(out.is_open());
        out << sssText;
    }

    const std::string sssStr = sssPath.string();
    const char* argv[] = {
        "app_shell",
        "--sss", sssStr.c_str(),
        "--contract", "m_raptor",
        "--preset", "high_refresh_competitive",
        "--fps-cap", "165",
    };
    ShellHostSession host{};
    const auto startup = initializeShellHost(host, 9, argv);
    CHECK(startup.ok && !startup.exitEarly);
    CHECK(startup.loadedCatalog && startup.selectedInitialContract);
    CHECK(startup.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(startup.effectiveFpsCap == 165);
    CHECK(host.frameLimiter.isActive());
    CHECK(host.frameLimiter.config().targetFps == 165);
    CHECK(host.controller.briefingCard().contractId == "m_raptor");
    CHECK(host.controller.briefingCard().isTrophyHunt);
    CHECK(startup.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
    CHECK(startup.startupSummary.find("fpsCap=165") != std::string::npos);
    CHECK(startup.startupSummary.find("catalog=loaded") != std::string::npos);

    std::filesystem::remove(sssPath, ec);
}

void testSettingsResetDefaultsBindingIntegrityAndCliDisplayPrecedence() {
    using namespace pp::app;

    const std::filesystem::path iniPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_reset_cli_prec_test.ini";
    std::error_code ec;
    std::filesystem::remove(iniPath, ec);

    // Seed custom INI with non-default display, sensitivity, and rebound controls.
    AppSettings custom{};
    custom.display.width = 1600;
    custom.display.height = 900;
    custom.display.refreshHz = 75;
    custom.display.mode = DisplayMode::Windowed;
    custom.display.vsync = true;
    custom.sensitivity.invertMouseY = true;
    custom.sensitivity.mouseYawDegPerCount = 0.25f;
    custom.bindings[static_cast<std::size_t>(AppAction::Reload)].primaryKey = AppKey::Q;
    custom.bindings[static_cast<std::size_t>(AppAction::Slot1)].primaryKey = AppKey::BracketRight;
    CHECK(saveAppSettingsFile(iniPath.string(), custom));

    // Load into SettingsMenuModel, resetWorkingToDefaults(), verify binding integrity across save/reload.
    AppSettings loaded{};
    CHECK(loadAppSettingsFile(iniPath.string(), loaded).ok);
    SettingsMenuModel model(loaded);
    CHECK(!model.isDirty());
    model.resetWorkingToDefaults();
    CHECK(model.isDirty());

    const auto defaults = makeDefaultBindings();
    for (std::size_t i = 0; i < kAppActionCount; ++i) {
        CHECK(actionBindingEquals(model.working().bindings[i], defaults[i]));
    }
    // Confirm intentional shared Escape binding between Pause and Cancel survived default reset.
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::Escape);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey == AppKey::Escape);

    AppShell shell;
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(saveAppSettingsFile(iniPath.string(), captureSettings(shell)));

    AppSettings reloaded{};
    CHECK(loadAppSettingsFile(iniPath.string(), reloaded).ok);
    CHECK(appSettingsEquals(reloaded, sanitizeAppSettings(AppSettings{})));

    // Verify CLI --width/--height/--refresh/--no-vsync override both INI and --preset.
    AppSettings iniForCli{};
    iniForCli.display.width = 1280;
    iniForCli.display.height = 720;
    iniForCli.display.refreshHz = 60;
    iniForCli.display.vsync = true;
    CHECK(saveAppSettingsFile(iniPath.string(), iniForCli));

    const std::string iniStr = iniPath.string();
    const char* argv[] = {
        "app_shell",
        "--settings", iniStr.c_str(),
        "--preset", "controller_couch",
        "--width", "2560",
        "--height", "1440",
        "--refresh", "144",
        "--no-vsync",
    };
    ShellHostSession host{};
    const auto startup = initializeShellHost(host, 12, argv);
    CHECK(startup.ok && !startup.exitEarly && startup.loadedSettings);
    CHECK(startup.effectivePreset == ShellSettingsPreset::ControllerCouch);
    CHECK(host.controller.shell().display().width == 2560);
    CHECK(host.controller.shell().display().height == 1440);
    CHECK(host.controller.shell().display().refreshHz == 144);
    CHECK(!host.controller.shell().display().vsync);
    // Non-overridden preset property (ControllerCouch enables toggleCrouch/toggleSprint) still applies.
    CHECK(host.controller.shell().controls().settings().toggleCrouch);
    CHECK(host.controller.shell().controls().settings().toggleSprint);
    CHECK(startup.startupSummary.find("res=2560x1440@144Hz") != std::string::npos);

    std::filesystem::remove(iniPath, ec);
}

void testRawMouseFlagsAndWindowSizeCaptureInterleaving() {
    using namespace pp::app;

    // 1. Verify computeRawMouseFlags across all option combinations.
    {
        RawMouseRegistrationOptions opts{};
        CHECK(computeRawMouseFlags(true, opts) == 0u);
        CHECK(computeRawMouseFlags(false, opts) == win32_raw_input::kFlagRemove);

        opts.disableLegacyMouseMessages = true;
        CHECK(computeRawMouseFlags(true, opts) == win32_raw_input::kFlagNoLegacy);
        // enable == false always yields kFlagRemove regardless of option flags.
        CHECK(computeRawMouseFlags(false, opts) == win32_raw_input::kFlagRemove);

        opts.captureMouse = true;
        CHECK(computeRawMouseFlags(true, opts) ==
              (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse));

        opts.inputSink = true;
        CHECK(computeRawMouseFlags(true, opts) ==
              (win32_raw_input::kFlagNoLegacy |
               win32_raw_input::kFlagCaptureMouse |
               win32_raw_input::kFlagInputSink));
        CHECK(computeRawMouseFlags(false, opts) == win32_raw_input::kFlagRemove);

        RawMouseRegistrationOptions sinkOnly{};
        sinkOnly.inputSink = true;
        CHECK(computeRawMouseFlags(true, sinkOnly) == win32_raw_input::kFlagInputSink);

        RawMouseRegistrationOptions capOnly{};
        capOnly.captureMouse = true;
        CHECK(computeRawMouseFlags(true, capOnly) == win32_raw_input::kFlagCaptureMouse);
    }

    // 2. Interleave WM_SIZE minimize / maximize / restore with WM_CAPTURECHANGED on Win32WindowPump.
    {
        auto packSize = [](std::uint16_t w, std::uint16_t h) -> std::intptr_t {
            return static_cast<std::intptr_t>(
                static_cast<std::uint32_t>(w) | (static_cast<std::uint32_t>(h) << 16));
        };
        auto packWheel = [](std::int16_t delta) -> std::uintptr_t {
            return static_cast<std::uintptr_t>(
                static_cast<std::uint32_t>(static_cast<std::uint16_t>(delta)) << 16);
        };

        Win32WindowPump pump;
        CHECK(pump.isFocused());

        // Hold W + Left mouse button + raw counts + sub-notch wheel remainder.
        pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0);
        pump.dispatchMessage(win32_msg::kLButtonDown, 0, 0);
        pump.accumulator().addWin32RawMouseCounts(18, -9);
        pump.dispatchMessage(win32_msg::kMouseWheel, packWheel(60), 0);

        // Minimize via SIZE_MINIMIZED (0x0).
        const auto minRes = pump.dispatchMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
        CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);
        CHECK(minRes.width == 0 && minRes.height == 0);

        // WM_CAPTURECHANGED during minimize clears mouse button, raw deltas, and wheel remainder
        // while preserving focus and held keyboard keys.
        const auto capRes = pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0);
        CHECK(capRes.handled);
        CHECK(pump.isFocused());
        CHECK(pump.accumulator().wheelDeltaRemainder() == 0);
        const RawFrameInput afterMinCap = pump.consumeFrameInput();
        CHECK(afterMinCap.hasKey(AppKey::W));
        CHECK(!afterMinCap.hasMouse(AppMouseBtn::Left));
        CHECK(approxEq(afterMinCap.mouseDeltaX, 0.0, 1e-4));
        CHECK(approxEq(afterMinCap.mouseDeltaY, 0.0, 1e-4));

        // Maximize to 2560x1440 via SIZE_MAXIMIZED.
        const auto maxRes = pump.dispatchMessage(win32_window_msg::kSize, win32_window_msg::kSizeMaximized, packSize(2560, 1440));
        CHECK(maxRes.handled && maxRes.sizeChanged && !maxRes.minimized);
        CHECK(maxRes.width == 2560 && maxRes.height == 1440);

        // Right-click + raw counts then WM_CAPTURECHANGED again before restore.
        pump.dispatchMessage(win32_msg::kRButtonDown, 0, 0);
        pump.accumulator().addWin32RawMouseCounts(-25, 11);
        CHECK(pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0).handled);
        const RawFrameInput afterMaxCap = pump.consumeFrameInput();
        CHECK(afterMaxCap.hasKey(AppKey::W));
        CHECK(!afterMaxCap.hasMouse(AppMouseBtn::Right));
        CHECK(approxEq(afterMaxCap.mouseDeltaX, 0.0, 1e-4));
        CHECK(approxEq(afterMaxCap.mouseDeltaY, 0.0, 1e-4));

        // Restore to 1280x720 via SIZE_RESTORED.
        const auto restRes = pump.dispatchMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1280, 720));
        CHECK(restRes.handled && restRes.sizeChanged && !restRes.minimized);
        CHECK(restRes.width == 1280 && restRes.height == 720);

        // SIZE_RESTORED with 0x0 client area is treated as minimized.
        const auto zeroRest = pump.dispatchMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(0, 0));
        CHECK(zeroRest.handled && zeroRest.sizeChanged && zeroRest.minimized);
    }
}

void testTrophyCardOutcomesAndResetToMainMenuClearsSnapshots() {
    using namespace pp::app;

    // 1. Completed / Failed / Timed-out pp::HuntSummary formatting via buildTrophyCard & formatTrophyCardText.
    {
        pp::HuntSummary okSummary{};
        okSummary.missionId = "m_win";
        okSummary.missionName = "Canyon Stalk";
        okSummary.mapName = "canyon.z";
        okSummary.status = pp::MissionStatus::Succeeded;
        okSummary.earnedReward = 1500;
        okSummary.maxPossibleReward = 2000;
        okSummary.elapsedSeconds = 125.0;
        okSummary.timeLimitSeconds = 300.0;
        okSummary.hasTimeLimit = true;
        okSummary.completedRequiredObjectives = 1;
        okSummary.requiredObjectives = 1;
        okSummary.completedOptionalObjectives = 1;
        okSummary.optionalObjectives = 2;
        okSummary.heaviestTargetWeight = 412.5f;
        pp::ObjectiveProgressSnapshot okObj{};
        okObj.id = "obj_raptor";
        okObj.label = "Tag Utahraptor";
        okObj.role = pp::ObjectiveRole::Required;
        okObj.status = pp::ObjectiveStatus::Completed;
        okObj.currentCount = 1;
        okObj.targetCount = 1;
        okObj.earnedReward = 1500;
        okSummary.objectives.push_back(okObj);
        pp::SpeciesTally sp{};
        sp.speciesTag = "Utahraptor";
        sp.totalTaken = 1;
        sp.defeatedCount = 0;
        sp.sedatedCount = 1;
        sp.heaviestWeight = 412.5f;
        okSummary.speciesTallies.push_back(sp);

        const TrophyCard okCard = buildTrophyCard(okSummary);
        CHECK(okCard.succeeded());
        CHECK(okCard.statusText == "Succeeded");
        const std::string okText = formatTrophyCardText(okCard);
        CHECK(okText.find("Mission: Canyon Stalk  Map: canyon.z") != std::string::npos);
        CHECK(okText.find("Status: Succeeded") != std::string::npos);
        CHECK(okText.find("Payout: $1500 / $2000") != std::string::npos);
        CHECK(okText.find("Time: 2:05 / 5:00") != std::string::npos);
        CHECK(okText.find("Objectives: 1/1 required, 1/2 optional") != std::string::npos);
        CHECK(okText.find("Heaviest Target: 412.5 lb") != std::string::npos);
        CHECK(okText.find("Species: Utahraptor (total=1, defeated=0, sedated=1, max=412.5 lb)") != std::string::npos);

        // Failed (ProhibitedTarget).
        pp::HuntSummary failSummary{};
        failSummary.missionId = "m_fail";
        failSummary.status = pp::MissionStatus::Failed;
        failSummary.failureReason = pp::MissionFailureReason::ProhibitedTarget;
        failSummary.failureDetail = "Shot protected species";
        const TrophyCard failCard = buildTrophyCard(failSummary);
        CHECK(!failCard.succeeded());
        CHECK(failCard.missionName == "m_fail");
        CHECK(failCard.failureReasonText == "Prohibited Target");
        CHECK(formatTrophyCardText(failCard).find("Status: Failed (Prohibited Target)") != std::string::npos);

        // Timed out (TimeExpired).
        pp::HuntSummary timeoutSummary{};
        timeoutSummary.missionId = "m_timeout";
        timeoutSummary.missionName = "Dawn Patrol";
        timeoutSummary.status = pp::MissionStatus::Failed;
        timeoutSummary.failureReason = pp::MissionFailureReason::TimeExpired;
        timeoutSummary.elapsedSeconds = 180.0;
        timeoutSummary.timeLimitSeconds = 180.0;
        timeoutSummary.hasTimeLimit = true;
        const TrophyCard timeoutCard = buildTrophyCard(timeoutSummary);
        CHECK(!timeoutCard.succeeded());
        CHECK(timeoutCard.failureReasonText == "Time Expired");
        const std::string timeoutText = formatTrophyCardText(timeoutCard);
        CHECK(timeoutText.find("Status: Failed (Time Expired)") != std::string::npos);
        CHECK(timeoutText.find("Time: 3:00 / 3:00") != std::string::npos);
    }

    // 2. ShellSessionDriver::resetToMainMenu() clears active trophy/pause/settings/loader snapshots.
    {
        ShellSessionDriver driver;
        ContractCatalogEntry c{};
        c.selection.contractId = "reset_snap";
        c.selection.title = "Reset Snap";
        c.selection.zoneFile = "flat.z";
        driver.controller().setCatalog({c});
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

        // Pause -> open settings -> dirty working copy -> resetToMainMenu().
        CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.openSettings());
        driver.settingsModel().setVerticalFovDegrees(95.0f);
        CHECK(driver.settingsModel().isDirty());
        CHECK(driver.resetToMainMenu());
        CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
        CHECK(!driver.controller().isSettingsOpen());
        CHECK(!driver.settingsModel().isDirty());
        CHECK(!driver.loader().isActive());
        CHECK(driver.controller().pauseSnapshot().contractId.empty());

        // Enter TrophySummary with a real HuntSummary -> resetToMainMenu() clears trophyCard().
        CHECK(driver.controller().selectCatalogContractByIndex(0));
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.completeLoad());
        pp::HuntSummary summary{};
        summary.missionId = "reset_snap";
        summary.missionName = "Reset Snap";
        summary.status = pp::MissionStatus::Succeeded;
        summary.earnedReward = 500;
        CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
        driver.controller().syncAfterExternalTransition();
        CHECK(driver.controller().shell().router().state() == AppState::TrophySummary);
        CHECK(driver.controller().trophyCard().missionId == "reset_snap");
        CHECK(driver.resetToMainMenu());
        CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
        CHECK(driver.controller().trophyCard().missionId.empty());

        // Terminal Exiting state is preserved by resetToMainMenu().
        CHECK(driver.controller().shell().router().requestExit() == TransitionResult::Ok);
        CHECK(!driver.resetToMainMenu());
        CHECK(driver.controller().shell().router().isExiting());
    }
}

void testDynamicRefreshSwitchInterpolationAlphaAndFrameLimiter() {
    using namespace pp::app;

    DisplayConfig disp{};
    disp.width = 1920;
    disp.height = 1080;
    disp.vsync = false;

    ClockConfig clkCfg{};
    clkCfg.fixedStepSeconds = 1.0 / 60.0;
    clkCfg.maxFrameDtSeconds = 0.1;
    clkCfg.maxStepsPerFrame = 8;
    SimulationClock clock(clkCfg);
    FrameLimiter limiter;

    // Switch dynamically across 60 -> 144 -> 240 Hz with FrameLimiter reconfiguration.
    const int rates[] = {60, 144, 240};
    std::uint64_t expectedTotalSteps = 0;
    for (int hz : rates) {
        disp.refreshHz = hz;
        limiter.configureFromDisplay(disp);
        CHECK(limiter.isActive());
        CHECK(limiter.config().targetFps == hz);
        const double dt = 1.0 / static_cast<double>(hz);
        CHECK(approxEq(limiter.targetFrameSeconds(), dt, 1e-9));

        const auto pace = limiter.evaluate(dt * 0.5);
        CHECK(pace.active && !pace.overBudget);
        CHECK(approxEq(pace.remainingSeconds, dt * 0.5, 1e-9));

        const std::uint64_t stepsBefore = clock.totalFixedSteps();
        for (int i = 0; i < hz; ++i) {
            const auto res = clock.advance(dt);
            CHECK(res.interpolationAlpha >= 0.0);
            CHECK(res.interpolationAlpha < 1.0);
            CHECK(!res.droppedTime);
        }
        const std::uint64_t stepsDelta = clock.totalFixedSteps() - stepsBefore;
        // 1.0 second per refresh phase at 60 Hz fixed step yields ~60 ticks.
        CHECK(stepsDelta >= 59 && stepsDelta <= 61);
        expectedTotalSteps += stepsDelta;
        CHECK(clock.totalFixedSteps() == expectedTotalSteps);

        // Pause -> huge spikes produce zero steps, zero alpha, and discard residual cleanly.
        clock.setPaused(true);
        const double simBeforePause = clock.simTimeSeconds();
        const auto p1 = clock.advance(1.5);
        CHECK(p1.stepsToRun == 0 && p1.interpolationAlpha == 0.0);
        CHECK(clock.simTimeSeconds() == simBeforePause);
        CHECK(clock.totalFixedSteps() == expectedTotalSteps);
        CHECK(clock.accumulatorSeconds() == 0.0);
        clock.setPaused(false);
        // After unpausing, residual accumulator starts clean at 0.0.
        CHECK(clock.accumulatorSeconds() == 0.0);
    }

    // Reconfiguring FrameLimiter with vsync=true disables software cap unless overridden.
    disp.vsync = true;
    limiter.configureFromDisplay(disp);
    CHECK(!limiter.isActive());
    CHECK(limiter.config().targetFps == 0);
}

void testWin32VirtualKeyCoverageAndSettingsParserEdgeCases() {
    using namespace pp::app;

    // 1. translateWin32VirtualKey modifier, navigation, and unmapped numpad/function keys.
    CHECK(translateWin32VirtualKey(0x10u) == AppKey::LeftShift);   // VK_SHIFT
    CHECK(translateWin32VirtualKey(0xA0u) == AppKey::LeftShift);   // VK_LSHIFT
    CHECK(translateWin32VirtualKey(0x11u) == AppKey::LeftCtrl);    // VK_CONTROL
    CHECK(translateWin32VirtualKey(0xA2u) == AppKey::LeftCtrl);    // VK_LCONTROL
    CHECK(translateWin32VirtualKey(0x09u) == AppKey::Tab);         // VK_TAB
    CHECK(translateWin32VirtualKey(0x1Bu) == AppKey::Escape);      // VK_ESCAPE
    CHECK(translateWin32VirtualKey(0x0Du) == AppKey::Enter);       // VK_RETURN
    CHECK(translateWin32VirtualKey(0x20u) == AppKey::Space);       // VK_SPACE
    CHECK(translateWin32VirtualKey(0xDBu) == AppKey::BracketLeft); // VK_OEM_4
    CHECK(translateWin32VirtualKey(0xDDu) == AppKey::BracketRight);// VK_OEM_6

    // Numpad (VK_NUMPAD0..9), function keys (VK_F1..VK_F12), and right modifiers are unmapped.
    for (std::uint32_t vk = 0x60u; vk <= 0x69u; ++vk) {
        CHECK(translateWin32VirtualKey(vk) == AppKey::None);
    }
    for (std::uint32_t vk = 0x70u; vk <= 0x7Bu; ++vk) {
        CHECK(translateWin32VirtualKey(vk) == AppKey::None);
    }
    CHECK(translateWin32VirtualKey(0xA1u) == AppKey::None); // VK_RSHIFT
    CHECK(translateWin32VirtualKey(0xA3u) == AppKey::None); // VK_RCONTROL
    CHECK(translateWin32VirtualKey(0x12u) == AppKey::None); // VK_MENU

    // Win32InputAccumulator ignores unmapped keys without setting keyMask or consuming message.
    Win32InputAccumulator acc;
    CHECK(!acc.handleMessage(win32_msg::kKeyDown, 0x70u, 0)); // VK_F1
    CHECK(!acc.handleMessage(win32_msg::kKeyDown, 0x60u, 0)); // VK_NUMPAD0
    CHECK(!acc.handleMessage(win32_msg::kKeyUp, 0xA1u, 0));   // VK_RSHIFT
    CHECK(acc.consumeFrameInput().keyMask == 0);
    // Mapped modifier keys are consumed and reflected in RawFrameInput.
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 0x10u, 0));  // VK_SHIFT
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 0x11u, 0));  // VK_CONTROL
    const RawFrameInput modFrame = acc.consumeFrameInput();
    CHECK(modFrame.hasKey(AppKey::LeftShift));
    CHECK(modFrame.hasKey(AppKey::LeftCtrl));

    // 2. serializeAppSettings / parseAppSettings with comments, unknown keys, malformed lines,
    //    and AppKey::None bindings preserved verbatim across round-trip.
    AppSettings src{};
    src.display.width = 1920;
    src.display.height = 1080;
    src.display.refreshHz = 144;
    auto& crouchBind = src.bindings[static_cast<std::size_t>(AppAction::Crouch)];
    crouchBind.primaryKey = AppKey::None;
    crouchBind.secondaryKey = AppKey::None;
    crouchBind.mouse = AppMouseBtn::None;
    crouchBind.pad = AppPadBtn::None;

    const std::string serialized = serializeAppSettings(src);
    CHECK(serialized.find("Crouch=None,None,None,None") != std::string::npos);

    const std::string noisyIni =
        "; Leading semicolon comment\n"
        "# Hash comment\n"
        "unknownRootKey=123\n"
        "lineWithoutEquals\n"
        "[unknownSection]\n"
        "foo=bar\n"
        + serialized;

    AppSettings dst{};
    const AppSettingsParseResult pr = parseAppSettings(noisyIni, dst);
    CHECK(pr.ok);
    // unknownRootKey, foo, and serialized version=1 (still under [unknownSection]) are ignored.
    CHECK(pr.ignoredKeys == 3);
    CHECK(pr.malformedLines == 1);  // lineWithoutEquals
    CHECK(pr.appliedKeys > 0);
    const auto& parsedCrouch = dst.bindings[static_cast<std::size_t>(AppAction::Crouch)];
    CHECK(parsedCrouch.primaryKey == AppKey::None);
    CHECK(parsedCrouch.secondaryKey == AppKey::None);
    CHECK(parsedCrouch.mouse == AppMouseBtn::None);
    CHECK(parsedCrouch.pad == AppPadBtn::None);
    CHECK(dst.display.width == 1920 && dst.display.height == 1080 && dst.display.refreshHz == 144);
}

void testExternalTransitionSnapshotClearingAcrossHuntCycles() {
    using namespace pp::app;

    auto flatGround = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample g{};
        g.valid = true;
        g.groundY = 0.0f;
        g.hasNormal = true;
        g.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return g;
    };

    auto makeSession = [](const char* id) {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = id;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_ext";
        obj.targetCount = 1u;
        obj.reward = 250;
        sCfg.mission.objectives.push_back(obj);
        return pp::FieldSession(sCfg);
    };

    ShellController ctrl;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "ext_cycle";
    entry.selection.title = "External Cycle";
    entry.selection.zoneFile = "Cycle.zon";
    ctrl.setCatalog({entry});
    CHECK(ctrl.selectCatalogContractByIndex(0));
    CHECK(ctrl.shell().router().startLoad() == TransitionResult::Ok);
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();

    // Pause via advanceFrame -> pauseSnapshot_ is populated.
    RawFrameInput pauseIn{};
    pauseIn.setKey(AppKey::Escape, true);
    auto noopStep = [](double, const FrameInputSnapshot&) {};
    ctrl.advanceFrame(1.0 / 60.0, pauseIn, noopStep);
    CHECK(ctrl.shell().router().state() == AppState::PauseMenu);
    CHECK(ctrl.pauseSnapshot().contractId == "ext_cycle");

    // External transition PauseMenu -> MainMenu clears pauseSnapshot_.
    CHECK(ctrl.shell().router().backToMenu() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::MainMenu);
    CHECK(ctrl.pauseSnapshot().contractId.empty());

    // Enter Briefing -> Loading -> LiveHunt; run FieldSession bridge until abort -> TrophySummary.
    CHECK(ctrl.selectCatalogContractByIndex(0));
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
    CHECK(ctrl.shell().router().startLoad() == TransitionResult::Ok);
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();

    pp::GroundWalkState walk{};
    pp::FieldSession session = makeSession("ext_cycle");
    CHECK(session.isValid());
    const auto res = advanceAppShellWithFieldSession(
        ctrl.shell(), walk, session, 1.0 / 60.0, RawFrameInput{}, flatGround,
        pp::GroundWalkConfig{}, false, true);
    CHECK(res.missionCompletedThisFrame);
    CHECK(ctrl.shell().router().state() == AppState::TrophySummary);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.trophyCard().missionId == "ext_cycle");

    // External transition TrophySummary -> ContractBriefing clears trophyCard_.
    CHECK(ctrl.shell().router().selectContract(entry.selection) == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::ContractBriefing);
    CHECK(ctrl.trophyCard().missionId.empty());

    // Start Loading from briefing -> TrophyCard remains clear, PauseSnapshot remains clear.
    CHECK(ctrl.shell().router().startLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.shell().router().state() == AppState::Loading);
    CHECK(ctrl.trophyCard().missionId.empty());
    CHECK(ctrl.pauseSnapshot().contractId.empty());
}

void testAudioCueHistoryFormattingLoadRetriesAndTeardown() {
    using namespace pp::app;

    ShellSessionDriver driver;
    driver.setAutoBeginLoadOnEnter(false);
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_fmt_01";
    entry.selection.title = "Cue Format";
    entry.selection.zoneFile = "CueFmt.zon";
    driver.controller().setCatalog({entry});

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(32);
    tracker.reset(driver);

    auto noopStep = [](double, const FrameInputSnapshot&) {};
    auto recordEmptyStep = [&]() {
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        tracker.collectAndRecord(driver, step);
    };

    // MainMenu -> ContractBriefing -> Loading.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    recordEmptyStep();
    CHECK(driver.controller().shell().router().startLoad() == TransitionResult::Ok);
    recordEmptyStep();

    // Begin load -> ZoneGeometry -> CatalogAssets -> failLoad() back to ContractBriefing.
    CHECK(driver.loader().begin(driver.controller(), "Loading zone"));
    recordEmptyStep();
    CHECK(driver.loader().advanceStage(driver.controller()));
    recordEmptyStep();
    CHECK(driver.loader().fail(driver.controller(), "disk_read_error"));
    recordEmptyStep();
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);

    // Retry Loading -> progress all stages -> complete -> LiveHunt.
    CHECK(driver.controller().shell().router().startLoad() == TransitionResult::Ok);
    recordEmptyStep();
    CHECK(driver.loader().begin(driver.controller(), "Retry zone"));
    recordEmptyStep();
    while (driver.loader().isActive()) {
        CHECK(driver.loader().advanceStage(driver.controller()));
        recordEmptyStep();
    }
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    // Complete hunt -> TrophySummary -> resetToMainMenu() teardown.
    pp::HuntSummary summary{};
    summary.missionId = "cue_fmt_01";
    summary.status = pp::MissionStatus::Succeeded;
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    recordEmptyStep();

    CHECK(driver.resetToMainMenu());
    recordEmptyStep();

    const std::string withDetail = formatShellAudioCueHistory(tracker.history(), true);
    const std::string noDetail = formatShellAudioCueHistory(tracker.history(), false);

    CHECK(withDetail.find("LoadStageAdvanced(ZoneGeometry)") != std::string::npos);
    CHECK(withDetail.find("LoadStageAdvanced(CatalogAssets)") != std::string::npos);
    CHECK(withDetail.find("LoadFailed(disk_read_error)") != std::string::npos);
    CHECK(withDetail.find("LoadCompleted(Load complete)") != std::string::npos);
    CHECK(withDetail.find("StateEnterTrophySummary(TrophySummary)") != std::string::npos);
    CHECK(withDetail.find("StateEnterMainMenu(MainMenu)") != std::string::npos);

    // includeDetail=false omits parenthesized payloads while keeping arrow separators.
    CHECK(noDetail.find("disk_read_error") == std::string::npos);
    CHECK(noDetail.find("LoadFailed -> StateEnterLoading") != std::string::npos);
    CHECK(noDetail.find("LoadCompleted -> StateEnterTrophySummary -> StateEnterMainMenu") != std::string::npos);

    // Ensure no accidental unused-variable warnings on noopStep.
    (void)noopStep;
}

void testWin32FocusMinimizeInterleavingAndDiagnosticsStability() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    // 1. Win32WindowPump interleaving WM_SETFOCUS / WM_KILLFOCUS with WM_SIZE minimize/restore.
    {
        Win32WindowPump pump;
        CHECK(pump.isFocused());

        // Hold W and add pointer delta while focused.
        CHECK(pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0).handled);
        pump.accumulator().addRawMouseDelta(14.0f, -6.0f);

        // Minimize while unfocused: WM_KILLFOCUS clears keys & raw delta; WM_SIZE sets minimized flag.
        CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0, 0).handled);
        CHECK(!pump.isFocused());
        const auto minRes = pump.dispatchMessage(
            win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
        CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);

        const RawFrameInput minFrame = pump.consumeFrameInput();
        CHECK(!minFrame.focused);
        CHECK(minFrame.keyMask == 0);
        CHECK(approxEq(minFrame.mouseDeltaX, 0.0f, 1e-6f));
        CHECK(approxEq(minFrame.mouseDeltaY, 0.0f, 1e-6f));

        // Restore with WM_SIZE then regain focus with WM_SETFOCUS.
        const std::intptr_t lParam1600x900 = (static_cast<std::intptr_t>(900) << 16) | 1600;
        const auto restRes = pump.dispatchMessage(
            win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1600x900);
        CHECK(restRes.handled && restRes.sizeChanged && !restRes.minimized);
        CHECK(restRes.width == 1600 && restRes.height == 900);
        CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0, 0).handled);
        CHECK(pump.isFocused());

        const RawFrameInput restFrame = pump.consumeFrameInput();
        CHECK(restFrame.focused);
        CHECK(restFrame.keyMask == 0);
    }

    // 2. AppShellWin32Host focus/minimize interleaving and formatFrameDiagnostics stability.
    {
        AppShellWin32Host host;
        const char* argv[] = {"app_shell_focus_min", "--width=1280", "--height=720", "--refresh=120", "--no-vsync"};
        CHECK(host.startup(5, argv).ok);
        CHECK(!host.isMinimized());

        // Enter LiveHunt so focus loss exercises real input release.
        ContractCatalogEntry c{};
        c.selection.contractId = "focus_min_diag";
        c.selection.title = "Focus Min Diag";
        c.selection.zoneFile = "FocusMin.zon";
        host.driver().controller().setCatalog({c});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        host.resetBudgetStats();

        // Frame 1: steady baseline while focused.
        const auto f1 = host.stepFrame(1.0 / 120.0, 0.004, noopStep);
        CHECK(!f1.displayResized && !f1.displayChanged && !f1.dpiChanged);
        const std::string d1 = host.formatFrameDiagnostics(f1);
        CHECK(d1.find("resized=") == std::string::npos);
        CHECK(d1.find("displayChanged=") == std::string::npos);
        CHECK(d1.find("dpi=") == std::string::npos);
        CHECK(d1.find("budget=0/1(") != std::string::npos);
        CHECK(d1.find("res=1280x720@120Hz") != std::string::npos);

        // Interleave key press -> WM_KILLFOCUS -> WM_SIZE(minimize) before Frame 2.
        host.dispatchWindowMessage(win32_msg::kKeyDown, 'W', 0);
        host.dispatchWindowMessage(win32_msg::kKillFocus, 0, 0);
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, 0);
        CHECK(host.isMinimized());

        const auto f2 = host.stepFrame(1.0 / 120.0, 0.003, noopStep);
        CHECK(!f2.displayResized);
        CHECK(f2.session.controller.frame.inputReleased);
        CHECK(host.driver().controller().shell().display().width == 1280);
        CHECK(host.driver().controller().shell().display().height == 720);
        const std::string d2 = host.formatFrameDiagnostics(f2);
        CHECK(d2.find("resized=") == std::string::npos);
        CHECK(d2.find("budget=0/2(") != std::string::npos);

        // Restore to 1920x1080 and regain focus before Frame 3.
        const std::intptr_t lParam1920x1080 = (static_cast<std::intptr_t>(1080) << 16) | 1920;
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, lParam1920x1080);
        host.dispatchWindowMessage(win32_msg::kSetFocus, 0, 0);
        CHECK(!host.isMinimized());

        const auto f3 = host.stepFrame(1.0 / 120.0, 0.003, noopStep);
        CHECK(f3.displayResized);
        CHECK(f3.prevClientWidth == 1280 && f3.prevClientHeight == 720);
        CHECK(f3.clientWidth == 1920 && f3.clientHeight == 1080);
        const std::string d3 = host.formatFrameDiagnostics(f3);
        CHECK(d3.find("resized=1920x1080(from 1280x720)") != std::string::npos);
        CHECK(d3.find("res=1920x1080@120Hz") != std::string::npos);

        // Frame 4: single-frame resize flag is cleared and diagnostics return to stable steady format.
        const auto f4 = host.stepFrame(1.0 / 120.0, 0.003, noopStep);
        CHECK(!f4.displayResized);
        const std::string d4 = host.formatFrameDiagnostics(f4);
        CHECK(d4.find("resized=") == std::string::npos);
        CHECK(d4.find("budget=0/4(") != std::string::npos);
        CHECK(d4.find("res=1920x1080@120Hz") != std::string::npos);
        CHECK(d4.find(" || LiveHunt") != std::string::npos);
    }
}

void testHudStatusAndPauseFooterWithAspectAndClipChanges() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_clip_aspect";
    entry.selection.title = "Clip Aspect Test";
    entry.selection.zoneFile = "ClipAspect.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());

    // Modify aspectOverride, nearClip, and farClip together in the working copy.
    driver.settingsModel().setAspectOverride(2.38889f); // ~21:9 ultrawide override
    driver.settingsModel().setClipPlanes(0.25f, 4500.0f);
    CHECK(driver.settingsModel().isDirty());

    const ShellHudViewState dirtyView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(dirtyView.hasActivePause && dirtyView.settingsOpen && dirtyView.settingsDirty);
    CHECK(dirtyView.settingsDiffSummary.find("display.aspect_override:") != std::string::npos);
    CHECK(dirtyView.settingsDiffSummary.find("display.near_clip:") != std::string::npos);
    CHECK(dirtyView.settingsDiffSummary.find("display.far_clip:") != std::string::npos);

    const std::string statusLine = formatShellHudStatusLine(dirtyView);
    CHECK(statusLine.find("state=PauseMenu") != std::string::npos);
    CHECK(statusLine.find("settings=open/dirty") != std::string::npos);
    CHECK(statusLine.find("pending=[") != std::string::npos);
    CHECK(statusLine.find("display.aspect_override:") != std::string::npos);
    CHECK(statusLine.find("display.near_clip:") != std::string::npos);
    CHECK(statusLine.find("display.far_clip:") != std::string::npos);

    const std::string footer = formatPauseSettingsFooter(dirtyView);
    CHECK(footer.find("Apply / Revert (") != std::string::npos);
    CHECK(footer.find("display.aspect_override:") != std::string::npos);
    CHECK(footer.find("display.near_clip:") != std::string::npos);
    CHECK(footer.find("display.far_clip:") != std::string::npos);

    // Reverting clears dirty flag and removes pending diff from both status line and footer.
    driver.settingsModel().revert();
    CHECK(!driver.settingsModel().isDirty());
    const ShellHudViewState revertedView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(revertedView.settingsDiffSummary.empty());
    CHECK(formatShellHudStatusLine(revertedView).find("pending=[") == std::string::npos);
    CHECK(formatPauseSettingsFooter(revertedView).find("Apply / Revert") == std::string::npos);

    // Modifying again and applying commits aspectOverride/nearClip/farClip to AppShell display config.
    driver.settingsModel().setAspectOverride(2.5f);
    driver.settingsModel().setClipPlanes(0.5f, 3200.0f);
    CHECK(driver.applySettings());
    CHECK(!driver.settingsModel().isDirty());

    const DisplayConfig& liveDisp = driver.controller().shell().display();
    CHECK(approxEq(liveDisp.aspectOverride, 2.5f, 1e-4f));
    CHECK(approxEq(liveDisp.aspectRatio(), 2.5f, 1e-4f));
    CHECK(approxEq(liveDisp.nearClip, 0.5f, 1e-4f));
    CHECK(approxEq(liveDisp.farClip, 3200.0f, 1e-4f));
    const ShellHudViewState cleanView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(formatShellHudStatusLine(cleanView).find("settings=open/clean") != std::string::npos);
    CHECK(formatPauseSettingsFooter(cleanView).find("Apply / Revert") == std::string::npos);
}

void testContractCatalogFilteringAndBriefingCardMultiObjective() {
    using namespace pp::app;

    auto makeEntry = [](
        const char* id,
        const char* title,
        const char* zone,
        const char* species,
        const char* gender,
        std::int32_t pay,
        std::int32_t qty,
        std::int32_t weightReq,
        std::int32_t timeSec,
        std::int32_t otherMask,
        bool alive,
        bool trophy,
        bool payByPound,
        std::int32_t special) {
        ContractCatalogEntry e{};
        e.selection.contractId = id;
        e.selection.title = title;
        e.selection.zoneFile = zone;
        e.timeOfDay = "07:30";
        e.isTrophyHunt = trophy;
        e.hasParsedTrigger1 = true;
        e.parsedTrigger1.species = species;
        e.parsedTrigger1.gender = gender;
        e.parsedTrigger1.pay = pay;
        e.parsedTrigger1.quantity = qty;
        e.parsedTrigger1.weightReqPounds = weightReq;
        e.parsedTrigger1.timeSeconds = timeSec;
        e.parsedTrigger1.otherDinosMask = otherMask;
        e.parsedTrigger1.aliveRequired = alive;
        e.parsedTrigger1.special = special;
        if (payByPound && e.parsedTrigger1.special == 0) {
            e.parsedTrigger1.special = 2; // pay-by-pound flag in MissionTrigger1
        }
        return e;
    };

    const std::vector<ContractCatalogEntry> catalog = {
        makeEntry("m_trex_trophy", "Apex Trophy", "Apex.zon", "TRex", "Male", 5000, 1, 9000, 600,
                  dino_species_mask::kUtahraptor | dino_species_mask::kTroodon | dino_species_mask::kTRex,
                  false, true, false, 0),
        makeEntry("m_raptor_alive", "Live Raptor Pair", "Canyon.zon", "Utahraptor", "Female", 2400, 2, 0, 0,
                  dino_species_mask::kGastonia | dino_species_mask::kIguanodon,
                  true, false, true, 0),
        makeEntry("m_trex_egg", "Nest Retrieval", "Crater.zon", "TRex", "Any", 1800, 3, 0, 305,
                  dino_species_mask::kQuetzalcoatlus,
                  false, false, false, 1), // egg mission flag
    };

    // filterContractsBySpecies: case-insensitive match, empty/unknown return empty.
    CHECK(filterContractsBySpecies(catalog, "").empty());
    CHECK(filterContractsBySpecies(catalog, "Stegosaurus").empty());
    const auto trexHits = filterContractsBySpecies(catalog, "trex");
    CHECK(trexHits.size() == 2);
    CHECK(trexHits[0]->selection.contractId == "m_trex_trophy");
    CHECK(trexHits[1]->selection.contractId == "m_trex_egg");

    const auto raptorHits = filterContractsBySpecies(catalog, "UTAHRAPTOR");
    CHECK(raptorHits.size() == 1);
    CHECK(raptorHits[0]->selection.contractId == "m_raptor_alive");

    // filterTrophyHunts returns only entries marked isTrophyHunt.
    const auto trophies = filterTrophyHunts(catalog);
    CHECK(trophies.size() == 1);
    CHECK(trophies[0]->selection.contractId == "m_trex_trophy");

    // BriefingCard formatting on trophy hunt with multi-species mask & weight requirement.
    const BriefingCard trophyCard = buildBriefingCard(*trophies[0]);
    CHECK(trophyCard.valid());
    CHECK(trophyCard.isTrophyHunt);
    CHECK(!trophyCard.isEggMission);
    CHECK(trophyCard.otherSpecies.size() == 3);
    const std::string trophyText = formatBriefingCardText(trophyCard);
    CHECK(trophyText.find("Contract: Apex Trophy (m_trex_trophy)") != std::string::npos);
    CHECK(trophyText.find("Zone: Apex.zon  Time: 07:30") != std::string::npos);
    CHECK(trophyText.find("Target: TRex [Male] (Any)") != std::string::npos);
    CHECK(trophyText.find("Pay: $5000  Limit: 10:00") != std::string::npos);
    CHECK(trophyText.find("Min Weight: 9000 lb") != std::string::npos);
    CHECK(trophyText.find("Other Wildlife: Utahraptor, Troodon, TRex") != std::string::npos);
    CHECK(trophyText.find("Type: Trophy Hunt") != std::string::npos);

    // BriefingCard formatting on alive multi-quantity unlimited-time contract.
    const BriefingCard raptorCard = buildBriefingCard(*raptorHits[0]);
    const std::string raptorText = formatBriefingCardText(raptorCard);
    CHECK(raptorText.find("Target: Utahraptor x2 [Female] (Alive)") != std::string::npos);
    CHECK(raptorText.find("Limit: Unlimited") != std::string::npos);
    CHECK(raptorText.find("Other Wildlife: Gastonia, Iguanodon") != std::string::npos);

    // BriefingCard formatting on egg retrieval contract with 305s (5:05) time limit.
    const BriefingCard eggCard = buildBriefingCard(*trexHits[1]);
    CHECK(eggCard.isEggMission);
    const std::string eggText = formatBriefingCardText(eggCard);
    CHECK(eggText.find("Limit: 5:05") != std::string::npos);
    CHECK(eggText.find("Type: Egg Retrieval") != std::string::npos);
}

void testWin32DisplayUltrawidePortraitAndShutdownStates() {
    using namespace pp::app;

    // 1. chooseClosestDisplayMode with ultrawide and portrait candidates.
    {
        const std::vector<DisplayModeDesc> candidates = {
            {2560, 1080, 60, 32},
            {2560, 1080, 144, 32},
            {2560, 1080, 144, 16},
            {3440, 1440, 120, 32},
            {3440, 1440, 240, 32},
            {3440, 1440, 240, 8},  // sub-16bpp rejected
            {1080, 1920, 60, 32},
            {1080, 1920, 120, 32},
            {720, 1280, 144, 32},
            {1920, 1080, 240, 32},
        };

        DisplayModeDesc best{};
        // Ultrawide exact match prefers exact refresh and 32bpp over 16bpp.
        CHECK(chooseClosestDisplayMode(candidates, 2560, 1080, 144, best));
        CHECK(best.width == 2560 && best.height == 1080 && best.refreshHz == 144 && best.bitsPerPixel == 32);

        // Ultrawide equidistant refresh tie (180 is equidistant from 120 and 240) prefers higher Hz (240) and 32bpp.
        CHECK(chooseClosestDisplayMode(candidates, 3440, 1440, 180, best));
        CHECK(best.width == 3440 && best.height == 1440 && best.refreshHz == 240 && best.bitsPerPixel == 32);

        // Portrait exact match picks portrait over higher-refresh landscape (1920x1080@240).
        CHECK(chooseClosestDisplayMode(candidates, 1080, 1920, 240, best));
        CHECK(best.width == 1080 && best.height == 1920 && best.refreshHz == 120 && best.bitsPerPixel == 32);

        // Portrait equidistant refresh tie (90 is equidistant from 60 and 120) prefers 120Hz.
        CHECK(chooseClosestDisplayMode(candidates, 1080, 1920, 90, best));
        CHECK(best.width == 1080 && best.height == 1920 && best.refreshHz == 120);

        // Sub-16bpp portrait candidate list returns false.
        const std::vector<DisplayModeDesc> lowBppPortrait = {{1080, 1920, 120, 8}};
        CHECK(!chooseClosestDisplayMode(lowBppPortrait, 1080, 1920, 120, best));
    }

    // 2. formatShutdownSummary across saved, skipped (no persist / empty path), and failed states.
    {
        AppShellWin32Host host;
        DisplayConfig disp = host.driver().controller().shell().display();
        disp.width = 3440;
        disp.height = 1440;
        disp.refreshHz = 144;
        disp.mode = DisplayMode::BorderlessFullscreen;
        disp.vsync = false;
        disp.verticalFovDegrees = 82.0f;
        host.driver().controller().shell().setDisplay(disp);
        host.driver().syncSettingsFromShell();
        host.frameLimiter().configureFromDisplay(disp, 0);

        const std::string expectedDisp = formatDisplaySummaryLine(disp);

        // Without settingsPath, even persistRequested=true reports skipped.
        host.hostSession().startup.settingsPath.clear();
        CHECK(host.formatShutdownSummary(true, true) ==
              "shutdown settings=skipped budget=off " + expectedDisp);
        CHECK(host.formatShutdownSummary(false, false) ==
              "shutdown settings=skipped budget=off " + expectedDisp);

        // With settingsPath present: persistRequested=false -> skipped; saved=true -> saved; saved=false -> failed.
        host.hostSession().startup.settingsPath = "user_settings.ini";
        CHECK(host.formatShutdownSummary(true, false) ==
              "shutdown settings=skipped budget=off " + expectedDisp);
        CHECK(host.formatShutdownSummary(true, true) ==
              "shutdown settings=saved budget=off " + expectedDisp);
        CHECK(host.formatShutdownSummary(false, true) ==
              "shutdown settings=failed budget=off " + expectedDisp);
    }
}

void testWeaponSlotPromptHintsWithUnboundSlotsAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ActionBindingTable bindings = driver.controller().shell().controls().bindings();

    // Slot 2: unbound on keyboard/mouse, bound on gamepad (North/Y).
    bindings.bindKey(AppAction::Slot2, AppKey::None, false);
    bindings.bindKey(AppAction::Slot2, AppKey::None, true);
    bindings.bindMouse(AppAction::Slot2, AppMouseBtn::None);
    bindings.bindPad(AppAction::Slot2, AppPadBtn::North);

    // Slot 4: bound on keyboard (Digit4), unbound on gamepad.
    bindings.bindKey(AppAction::Slot4, AppKey::Digit4, false);
    bindings.bindKey(AppAction::Slot4, AppKey::None, true);
    bindings.bindMouse(AppAction::Slot4, AppMouseBtn::None);
    bindings.bindPad(AppAction::Slot4, AppPadBtn::None);

    // Slot 6: completely unbound on all devices.
    bindings.bindKey(AppAction::Slot6, AppKey::None, false);
    bindings.bindKey(AppAction::Slot6, AppKey::None, true);
    bindings.bindMouse(AppAction::Slot6, AppMouseBtn::None);
    bindings.bindPad(AppAction::Slot6, AppPadBtn::None);

    driver.controller().shell().controls().bindings().setAll(bindings.all());
    driver.syncSettingsFromShell();

    // Direct helper checks across KeyboardMouse, Gamepad, and Auto.
    const auto kbHints = buildWeaponSlotPromptHints(bindings, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbHints.size() == 6);
    CHECK(kbHints[1].preferredLabel == "Unbound");
    CHECK(kbHints[3].preferredLabel == "4");
    CHECK(kbHints[5].preferredLabel == "Unbound");
    const std::string kbBar = formatWeaponSlotPromptBar(kbHints);
    CHECK(kbBar.find("[Unbound] 2") != std::string::npos);
    CHECK(kbBar.find("[4] 4") != std::string::npos);
    CHECK(kbBar.find("[Unbound] 6") != std::string::npos);

    const auto padHints = buildWeaponSlotPromptHints(bindings, PromptDeviceFamily::Gamepad);
    CHECK(padHints.size() == 6);
    CHECK(padHints[1].preferredLabel == "Y");
    CHECK(padHints[3].preferredLabel == "4"); // Gamepad falls back to keyboard label when pad unbound.
    CHECK(padHints[5].preferredLabel == "Unbound");
    const std::string padBar = formatWeaponSlotPromptBar(padHints);
    CHECK(padBar.find("[Y] 2") != std::string::npos);
    CHECK(padBar.find("[4] 4") != std::string::npos);
    CHECK(padBar.find("[Unbound] 6") != std::string::npos);

    const auto autoHints = buildWeaponSlotPromptHints(bindings, PromptDeviceFamily::Auto);
    CHECK(autoHints.size() == 6);
    CHECK(autoHints[1].preferredLabel == "Y"); // Auto falls back to gamepad when keyboard unbound.
    CHECK(autoHints[3].preferredLabel == "4");
    CHECK(autoHints[5].preferredLabel == "Unbound");

    // Enter LiveHunt so buildShellHudViewState populates weaponSlotHints and weaponSlotBarText.
    ContractCatalogEntry entry{};
    entry.selection.contractId = "slot_unbound_01";
    entry.selection.title = "Unbound Slots Hunt";
    entry.selection.zoneFile = "slot.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    const ShellHudViewState liveKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveKb.weaponSlotHints.size() == 6);
    CHECK(liveKb.weaponSlotBarText == kbBar);

    const ShellHudViewState livePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(livePad.weaponSlotHints.size() == 6);
    CHECK(livePad.weaponSlotBarText == padBar);
}

void testZoneWalkFieldBridgeCompletionClearsPauseSnapshot() {
    using namespace pp::app;

    // Minimal valid SMAP with single PlayerStart actor and flat terrain quad.
    std::vector<char> bytes;
    auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
    auto pushU16 = [&](std::uint16_t v) {
        pushU8(static_cast<std::uint8_t>(v & 0xFFu));
        pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    };
    auto pushU32 = [&](std::uint32_t v) {
        pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
        pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    };
    auto pushF32 = [&](float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        pushU32(bits);
    };
    auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
    auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

    pushRaw("SMAP", 4u);
    pushU16(0x0202u);
    pushU32(1u); pushU32(1u);
    pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
    pushZeros(14u); pushU32(0u);
    const char psName[] = "PlayerStart";
    pushU16(5u); pushU32(66u); pushU32(1u);
    pushU16(11u); pushRaw(psName, 11u);
    pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
    pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
    pushZeros(29u);
    pushU16(7u); pushU32(4u); pushU32(0u);
    pushU16(10u); pushU32(4u); pushU32(0u);
    pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
    pushU16(13u); pushU32(4u); pushU32(0u);
    pushU16(15u); pushU32(4u); pushU16(0u);
    pushU16(16u); pushU32(4u); pushU32(0u);
    pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
    pushU16(20u); pushU32(1u); pushU8(0u);
    pushU16(21u); pushU32(1u); pushU8(0u);
    pushU16(22u); pushU32(0u); pushU32(0u);
    pushU16(23u); pushU32(4u); pushU32(0u);
    pushU8(2u);

    pp::Reader reader(bytes);
    pp::ZoneMap map(reader);
    map.vertices = {
        {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
        {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
    };
    pp::ZoneMap::Triangle t0{};
    t0.code = 0x07u;
    t0.vertices = {0u, 2u, 1u};
    pp::ZoneMap::Triangle t1{};
    t1.code = 0x07u;
    t1.vertices = {0u, 3u, 2u};
    map.triangles = {t0, t1};

    pp::ZoneWalkSamplerOptions sOpts{};
    sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
    pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
    pp::ZonePlayerStartInfo start{};
    start.found = true;
    start.x = 50.0f;
    start.z = 50.0f;
    start.yawRadians = 0.0f;
    pp::ZoneWalkOptions wOpts{};
    wOpts.sampler = sOpts;
    wOpts.syncBoundsFromSampler = false;
    pp::ZoneWalkSession zoneWalk(std::move(sampler), start, wOpts);

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "zw_complete_01";
    entry.selection.title = "ZoneWalk Extraction Hunt";
    entry.selection.zoneFile = "zw.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    pp::FieldSessionConfig sCfg{};
    pp::FieldSession session(sCfg);

    // Pause once to verify PauseSnapshot is active before completion.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(!driver.controller().pauseSnapshot().contractId.empty());
    CHECK(buildShellHudViewState(driver).hasActivePause);

    // Resume into LiveHunt and trigger mission completion via advanceAppShellWithZoneWalkSession.
    CHECK(driver.controller().shell().router().resume() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(driver.controller().pauseSnapshot().contractId.empty());

    RawFrameInput input{};
    input.focused = true;
    const auto bridgeRes = advanceAppShellWithZoneWalkSession(
        driver.controller().shell(),
        zoneWalk,
        session,
        1.0 / 60.0,
        input,
        /*requestExtract=*/true,
        /*requestAbort=*/false,
        /*zoomDelta=*/0.0f);

    CHECK(bridgeRes.walkedThisFrame);
    CHECK(bridgeRes.steppedSessionThisFrame);
    CHECK(bridgeRes.missionCompletedThisFrame);
    CHECK(bridgeRes.frame.state == AppState::TrophySummary);
    CHECK(driver.controller().shell().router().state() == AppState::TrophySummary);

    // Syncing after external transition populates TrophyCard and keeps PauseSnapshot cleared.
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().pauseSnapshot().contractId.empty());
    CHECK(!driver.controller().trophyCard().statusText.empty());
    const ShellHudViewState trophyHud = buildShellHudViewState(driver);
    CHECK(trophyHud.state == AppState::TrophySummary);
    CHECK(!trophyHud.hasActivePause);
    CHECK(trophyHud.hasActiveTrophy);
    CHECK(!trophyHud.trophy.statusText.empty());
}

void testSettingsPresetSwitchDiffsAndRevertsRebinds() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);

    const std::size_t slot1 = static_cast<std::size_t>(AppAction::Slot1);
    const std::size_t slot2 = static_cast<std::size_t>(AppAction::Slot2);

    // Custom rebind weapon slot 1 to F and slot 2 to Q on committed settings.
    const auto r1 = model.rebindKeyWithReport(AppAction::Slot1, AppKey::F, false);
    const auto r2 = model.rebindKeyWithReport(AppAction::Slot2, AppKey::Q, false);
    CHECK(r1.ok);
    CHECK(r2.ok);
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    CHECK(model.committed().bindings[slot1].primaryKey == AppKey::F);
    CHECK(model.committed().bindings[slot2].primaryKey == AppKey::Q);

    // HighRefreshCompetitive preserves custom weapon slot rebinds from working().
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    CHECK(model.working().display.refreshHz == 240);
    CHECK(!model.working().display.vsync);
    CHECK(model.working().bindings[slot1].primaryKey == AppKey::F);
    CHECK(model.working().bindings[slot2].primaryKey == AppKey::Q);
    const std::string compDiff = model.diffSummaryLine();
    CHECK(compDiff.find("display.refresh_hz:") != std::string::npos);

    // ControllerCouch also preserves custom weapon slot rebinds while switching display/input.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    CHECK(model.working().display.refreshHz == 60);
    CHECK(model.working().display.vsync);
    CHECK(model.working().sensitivity.autoReload);
    CHECK(model.working().bindings[slot1].primaryKey == AppKey::F);
    CHECK(model.working().bindings[slot2].primaryKey == AppKey::Q);

    // Default calls resetWorkingToDefaults(), which diffs the custom weapon slot rebinds.
    applySettingsPreset(model, ShellSettingsPreset::Default);
    CHECK(model.isDirty());
    CHECK(model.working().bindings[slot1].primaryKey == AppKey::Digit1);
    CHECK(model.working().bindings[slot2].primaryKey == AppKey::Digit2);
    const auto defaultDiff = collectSettingsDiff(model);
    CHECK(!defaultDiff.empty());

    // Revert restores committed custom weapon slot rebinds cleanly.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(model.working().bindings[slot1].primaryKey == AppKey::F);
    CHECK(model.working().bindings[slot2].primaryKey == AppKey::Q);

    // Applying HighRefreshCompetitive preserves custom rebinds through INI round-trip.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.apply(shell));
    const std::string ini = serializeAppSettings(captureSettings(shell));
    AppSettings parsed{};
    const auto parseRes = parseAppSettings(ini, parsed);
    CHECK(parseRes.ok);
    CHECK(parsed.display.refreshHz == 240);
    CHECK(!parsed.display.vsync);
    CHECK(parsed.bindings[slot1].primaryKey == AppKey::F);
    CHECK(parsed.bindings[slot2].primaryKey == AppKey::Q);
}

void testWin32RawMouseFlagsAndScaleSanitization() {
    using namespace pp::app;

    // 1. computeRawMouseFlags combinations.
    {
        RawMouseRegistrationOptions opts{};
        CHECK(computeRawMouseFlags(true, opts) == 0u);

        opts.disableLegacyMouseMessages = true;
        CHECK(computeRawMouseFlags(true, opts) == win32_raw_input::kFlagNoLegacy);

        opts.captureMouse = true;
        CHECK(computeRawMouseFlags(true, opts) ==
              (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse));

        opts.inputSink = true;
        CHECK(computeRawMouseFlags(true, opts) ==
              (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse |
               win32_raw_input::kFlagInputSink));

        // Disabling raw mouse always returns kFlagRemove regardless of option bits.
        CHECK(computeRawMouseFlags(false, opts) == win32_raw_input::kFlagRemove);
    }

    // 2. setRawMouseScale sanitization for non-finite, zero, negative, and huge values.
    {
        Win32InputAccumulator acc;
        acc.handleMessage(win32_msg::kSetFocus, 0, 0);
        CHECK(approxEq(acc.rawMouseScale(), 1.0f));

        acc.setRawMouseScale(2.5f);
        CHECK(approxEq(acc.rawMouseScale(), 2.5f));

        // Non-finite inputs reset to 1.0f.
        acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
        CHECK(approxEq(acc.rawMouseScale(), 1.0f));

        acc.setRawMouseScale(std::numeric_limits<float>::infinity());
        CHECK(approxEq(acc.rawMouseScale(), 1.0f));

        acc.setRawMouseScale(-std::numeric_limits<float>::infinity());
        CHECK(approxEq(acc.rawMouseScale(), 1.0f));

        // Zero and negative clamp to lower bound 0.05f.
        acc.setRawMouseScale(0.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05f));

        acc.setRawMouseScale(-3.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05f));

        // Excessive scale clamps to upper bound 10.0f.
        acc.setRawMouseScale(50.0f);
        CHECK(approxEq(acc.rawMouseScale(), 10.0f));

        // addRawMouseDelta ignores non-finite counts while scaling finite counts.
        acc.setRawMouseScale(2.0f);
        acc.addRawMouseDelta(std::numeric_limits<float>::quiet_NaN(), 3.0f);
        acc.addRawMouseDelta(4.0f, std::numeric_limits<float>::infinity());
        const RawFrameInput snap = acc.consumeFrameInput();
        CHECK(approxEq(snap.mouseDeltaX, 8.0f));
        CHECK(approxEq(snap.mouseDeltaY, 6.0f));

        // addWin32RawMouseCounts flips Y (+Y down -> +Y up) and scales.
        acc.addWin32RawMouseCounts(5, 7);
        const RawFrameInput winSnap = acc.consumeFrameInput();
        CHECK(approxEq(winSnap.mouseDeltaX, 10.0f));
        CHECK(approxEq(winSnap.mouseDeltaY, -14.0f));
    }
}

void testLoadingCoordinatorStagesAndAudioCueRollover() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "lc_rollover_01";
    entry.selection.title = "Loading Rollover Test";
    entry.selection.zoneFile = "rollover.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    LoadingCoordinator& loader = driver.loader();
    ShellAudioCueTracker cues;
    cues.setMaxHistory(4u);
    cues.reset(driver);

    // Reject calls when router is not in AppState::Loading.
    CHECK(!loader.begin(driver.controller()));
    CHECK(!loader.setStageProgress(driver.controller(), LoadStage::ZoneGeometry, 0.5f));
    CHECK(!loader.advanceStage(driver.controller()));
    CHECK(!loader.complete(driver.controller()));
    CHECK(!loader.fail(driver.controller(), "not loading"));

    // Enter Loading and verify non-loading stage targets are rejected.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(loader.isActive());
    CHECK(!loader.setStageProgress(driver.controller(), LoadStage::Idle, 0.5f));
    CHECK(!loader.setStageProgress(driver.controller(), LoadStage::Completed, 0.5f));
    CHECK(!loader.setStageProgress(driver.controller(), LoadStage::Failed, 0.5f));

    // Stage fraction clamping stays inside [base, end].
    CHECK(loader.setStageProgress(driver.controller(), LoadStage::ZoneGeometry, 2.5f));
    CHECK(approxEq(loader.progress(), loadStageEndProgress(LoadStage::ZoneGeometry)));
    CHECK(loader.setStageProgress(driver.controller(), LoadStage::ZoneGeometry, -1.0f));
    CHECK(approxEq(loader.progress(), loadStageBaseProgress(LoadStage::ZoneGeometry)));

    // Step through all stages and record cues into bounded ring of size 4.
    ShellSessionStepReport step{};
    step.loadStatus = loader.status();
    cues.collectAndRecord(driver, step);

    CHECK(loader.advanceStage(driver.controller())); // CatalogAssets
    step.loadStatus = loader.status();
    cues.collectAndRecord(driver, step);

    CHECK(loader.advanceStage(driver.controller())); // SessionEntities
    step.loadStatus = loader.status();
    cues.collectAndRecord(driver, step);

    CHECK(loader.advanceStage(driver.controller())); // Finalize
    step.loadStatus = loader.status();
    cues.collectAndRecord(driver, step);

    CHECK(loader.advanceStage(driver.controller())); // Completed -> LiveHunt
    step.loadStatus = loader.status();
    cues.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(loader.isCompleted());

    // History ring keeps only the 4 newest cues in chronological order:
    //   [0] LoadStageAdvanced(SessionEntities)
    //   [1] LoadStageAdvanced(Finalize)
    //   [2] StateEnterLiveHunt
    //   [3] LoadCompleted
    const auto& hist = cues.history();
    CHECK(hist.size() == 4u);
    CHECK(hist[0].id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(hist[0].loadStage == LoadStage::SessionEntities);
    CHECK(hist[1].id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(hist[1].loadStage == LoadStage::Finalize);
    CHECK(hist[2].id == ShellAudioCueId::StateEnterLiveHunt);
    CHECK(hist[3].id == ShellAudioCueId::LoadCompleted);

    // Idle steady LiveHunt frames emit zero duplicate cues and leave ring untouched.
    const std::size_t sizeBeforeIdle = cues.history().size();
    for (int i = 0; i < 5; ++i) {
        ShellSessionStepReport idleStep{};
        idleStep.loadStatus = loader.status();
        const auto idleEvents = cues.collectAndRecord(driver, idleStep);
        CHECK(idleEvents.empty());
    }
    CHECK(cues.history().size() == sizeBeforeIdle);
}

void testCliPresetFpsCapFovPrecedenceAndFailedParseNonMutation() {
    using namespace pp::app;

    // 1. Both `--flag value` and `--flag=value` syntax produce identical overrides
    //    and apply on top of --preset in initializeShellHost.
    {
        const char* argvSplit[] = {
            "app_shell",
            "--preset", "high_refresh_competitive",
            "--fps-cap", "165",
            "--fov", "82.5",
            "--width", "2560",
            "--height", "1440",
        };
        const char* argvInline[] = {
            "app_shell",
            "--preset=high_refresh_competitive",
            "--fps-cap=165",
            "--fov=82.5",
            "--width=2560",
            "--height=1440",
        };

        ShellHostSession sSplit{};
        const auto rSplit = initializeShellHost(sSplit, 11, argvSplit);
        CHECK(rSplit.ok);
        CHECK(!rSplit.exitEarly);
        CHECK(rSplit.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(rSplit.effectiveFpsCap == 165);
        CHECK(sSplit.controller.shell().display().width == 2560);
        CHECK(sSplit.controller.shell().display().height == 1440);
        CHECK(sSplit.controller.shell().display().refreshHz == 240);
        CHECK(!sSplit.controller.shell().display().vsync);
        CHECK(approxEq(sSplit.controller.shell().display().verticalFovDegrees, 82.5f));
        CHECK(sSplit.frameLimiter.isActive());
        CHECK(sSplit.frameLimiter.config().targetFps == 165);
        CHECK(rSplit.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(rSplit.startupSummary.find("fpsCap=165") != std::string::npos);

        ShellHostSession sInline{};
        const auto rInline = initializeShellHost(sInline, 6, argvInline);
        CHECK(rInline.ok);
        CHECK(!rInline.exitEarly);
        CHECK(rInline.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(rInline.effectiveFpsCap == 165);
        CHECK(sInline.controller.shell().display().width == 2560);
        CHECK(sInline.controller.shell().display().height == 1440);
        CHECK(sInline.controller.shell().display().refreshHz == 240);
        CHECK(!sInline.controller.shell().display().vsync);
        CHECK(approxEq(sInline.controller.shell().display().verticalFovDegrees, 82.5f));
        CHECK(sInline.frameLimiter.config().targetFps == 165);
    }

    // 2. Failed CLI parse does not mutate DisplayConfig or fpsCap in applyCliOverrides.
    {
        DisplayConfig display{};
        display.width = 1920;
        display.height = 1080;
        display.refreshHz = 144;
        display.mode = DisplayMode::Windowed;
        display.vsync = false;
        display.verticalFovDegrees = 75.0f;
        int fpsCap = 120;

        const char* badFov[] = {
            "app_shell",
            "--width=3840",
            "--fps-cap=240",
            "--fov=999.0",
        };
        const auto parsedBad = parseShellCliArgs(4, badFov);
        CHECK(!parsedBad.ok);
        applyCliOverrides(parsedBad, display, fpsCap);
        CHECK(display.width == 1920);
        CHECK(display.height == 1080);
        CHECK(display.refreshHz == 144);
        CHECK(display.mode == DisplayMode::Windowed);
        CHECK(!display.vsync);
        CHECK(approxEq(display.verticalFovDegrees, 75.0f));
        CHECK(fpsCap == 120);

        const char* badPreset[] = {
            "app_shell",
            "--preset=ultra_bogus",
        };
        const auto parsedBadPreset = parseShellCliArgs(2, badPreset);
        CHECK(!parsedBadPreset.ok);
        ShellHostSession badSession{};
        const auto badStart = initializeShellHost(badSession, 2, badPreset);
        CHECK(!badStart.ok);
        CHECK(badStart.exitEarly);
        CHECK(!badStart.message.empty());
    }
}

void testRouterExitingTerminalRejectionAndMenuNavFocusLoss() {
    using namespace pp::app;

    // 1. Exiting is strictly terminal across every GameStateRouter transition method.
    {
        GameStateRouter router;
        ContractSelection contract{};
        contract.contractId = "term_01";
        contract.title = "Terminal State Test";
        contract.zoneFile = "term.zon";

        CHECK(router.selectContract(contract) == TransitionResult::Ok);
        CHECK(router.requestExit() == TransitionResult::Ok);
        CHECK(router.isExiting());
        CHECK(router.state() == AppState::Exiting);
        const std::size_t histCount = router.history().size();

        pp::HuntSummary summary{};
        CHECK(router.selectContract(contract) == TransitionResult::TerminalState);
        CHECK(router.startLoad() == TransitionResult::TerminalState);
        CHECK(router.completeLoad() == TransitionResult::TerminalState);
        CHECK(router.failLoad("late failure") == TransitionResult::TerminalState);
        CHECK(router.requestPause() == TransitionResult::TerminalState);
        CHECK(router.resume() == TransitionResult::TerminalState);
        CHECK(router.completeHunt(summary) == TransitionResult::TerminalState);
        CHECK(router.restartHunt() == TransitionResult::TerminalState);
        CHECK(router.backToMenu() == TransitionResult::TerminalState);
        CHECK(router.requestExit() == TransitionResult::TerminalState);

        CHECK(router.state() == AppState::Exiting);
        CHECK(router.history().size() == histCount);
    }

    // 2. MenuNavEdgeTracker resets edge memory on focus loss so held keys do not
    //    spuriously swallow the next rising edge after focus returns.
    {
        ActionBindingTable bindings;
        MenuNavEdgeTracker tracker;

        RawFrameInput held{};
        held.focused = true;
        held.setKey(AppKey::Down, true);
        held.setKey(AppKey::Enter, true);

        const MenuNavInput first = tracker.sample(held, bindings);
        CHECK(first.moveNextPressed);
        CHECK(first.confirmPressed);

        // Still held while focused -> no new edges.
        const MenuNavInput repeat = tracker.sample(held, bindings);
        CHECK(!repeat.moveNextPressed);
        CHECK(!repeat.confirmPressed);

        // Focus loss clears tracker state even though keys remain held in raw input.
        held.focused = false;
        const MenuNavInput blurred = tracker.sample(held, bindings);
        CHECK(!blurred.movePrevPressed);
        CHECK(!blurred.moveNextPressed);
        CHECK(!blurred.confirmPressed);
        CHECK(!blurred.cancelPressed);

        // Regaining focus with keys still held emits clean fresh edges because tracker reset.
        held.focused = true;
        const MenuNavInput refocused = tracker.sample(held, bindings);
        CHECK(refocused.moveNextPressed);
        CHECK(refocused.confirmPressed);
    }
}

void testFrameLimiterModesAndBudgetStatsPercentileReset() {
    using namespace pp::app;

    // 1. FrameLimiter uncapped vs VSync vs explicit refresh modes.
    {
        DisplayConfig display{};
        display.vsync = true;
        display.refreshHz = 144;

        FrameLimiter limiter;
        // VSync on with no override -> software limiter inactive.
        limiter.configureFromDisplay(display, 0);
        CHECK(!limiter.isActive());
        const auto vsyncEval = limiter.evaluate(0.002);
        CHECK(!vsyncEval.active);
        CHECK(!vsyncEval.overBudget);
        CHECK(approxEq(vsyncEval.sleepSeconds, 0.0));
        CHECK(approxEq(vsyncEval.spinSeconds, 0.0));

        // VSync on with explicit fpsCapOverride -> still inactive (VSync owns pacing).
        limiter.configureFromDisplay(display, 120);
        CHECK(!limiter.isActive());
        CHECK(limiter.config().targetFps == 120);
        CHECK(approxEq(limiter.targetFrameSeconds(), 1.0 / 120.0));

        // VSync off with refreshHz 0 and override 0 -> uncapped, inactive.
        display.vsync = false;
        display.refreshHz = 0;
        limiter.configureFromDisplay(display, 0);
        CHECK(!limiter.isActive());
        CHECK(limiter.config().targetFps == 0);
        CHECK(approxEq(limiter.targetFrameSeconds(), 0.0));

        // VSync off with explicit 240 Hz refresh -> active hybrid sleep/spin.
        display.refreshHz = 240;
        limiter.configureFromDisplay(display, 0);
        CHECK(limiter.isActive());
        CHECK(limiter.config().targetFps == 240);
        const double target240 = 1.0 / 240.0;
        const auto under = limiter.evaluate(0.001);
        CHECK(under.active);
        CHECK(!under.overBudget);
        CHECK(approxEq(under.remainingSeconds, target240 - 0.001));
        CHECK(under.sleepSeconds > 0.0);
        CHECK(approxEq(under.sleepSeconds + under.spinSeconds, under.remainingSeconds));

        const auto over = limiter.evaluate(0.010);
        CHECK(over.active);
        CHECK(over.overBudget);
        CHECK(approxEq(over.remainingSeconds, 0.0));
        CHECK(approxEq(over.sleepSeconds, 0.0));
        CHECK(approxEq(over.spinSeconds, 0.0));
    }

    // 2. Win32FrameBudgetStats rolling percentiles & clean reset.
    {
        Win32FrameBudgetStats stats;
        FrameLimiter limiter(FrameLimiterConfig{120, false, 0.0015});

        // Feed 10 ordered frame durations (1ms..10ms).
        for (int i = 1; i <= 10; ++i) {
            const auto d = limiter.evaluate(static_cast<double>(i) * 0.001);
            stats.record(d, AppState::LiveHunt);
        }
        CHECK(stats.totalFrames == 10u);
        CHECK(stats.pacedFrames == 10u);
        CHECK(stats.overBudgetFrames == 2u); // 9ms and 10ms exceed 8.333ms
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.010));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.0), 0.001));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(1.0), 0.010));
        const double p50 = stats.recentPercentileElapsedSeconds(0.5);
        CHECK(p50 >= 0.005 && p50 <= 0.006);
        const double p95 = stats.recentPercentileElapsedSeconds(0.95);
        CHECK(p95 >= 0.009 && p95 <= 0.010);

        // Reset clears all counters, per-state buckets, and rolling window.
        stats.reset();
        CHECK(stats.totalFrames == 0u);
        CHECK(stats.pacedFrames == 0u);
        CHECK(stats.overBudgetFrames == 0u);
        CHECK(stats.recentCount == 0u);
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.0));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.5), 0.0));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.0));
        CHECK(stats.stateStats(AppState::LiveHunt).pacedFrames == 0u);
        CHECK(formatWin32FrameBudgetStats(stats) == "budget=off");

        // Post-reset recording tracks only the new sample.
        stats.record(limiter.evaluate(0.003), AppState::MainMenu);
        CHECK(stats.totalFrames == 1u);
        CHECK(stats.recentCount == 1u);
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), 0.003));
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), 0.003));
    }
}

void testWin32DpiDisplayMinimizeDuringPauseSettingsOverlay() {
    using namespace pp::app;

    auto packSize = [](std::int32_t w, std::int32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(w) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(h) & 0xFFFFu) << 16));
    };
    auto packDpi = [](std::int32_t x, std::int32_t y) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            (static_cast<std::uint32_t>(x) & 0xFFFFu) |
            ((static_cast<std::uint32_t>(y) & 0xFFFFu) << 16));
    };
    auto noop = [](double, const FrameInputSnapshot&) {};

    AppShellWin32Host host;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "pause_dpi_display";
    entry.selection.title = "Pause DPI Display";
    entry.selection.zoneFile = "flat.z";
    host.driver().controller().setCatalog({entry});
    CHECK(host.driver().controller().selectCatalogContractByIndex(0));
    CHECK(host.driver().activateMenuItemId("start_hunt"));
    CHECK(host.driver().completeLoad());
    CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();

    // Open settings overlay in PauseMenu and stage dirty edits.
    CHECK(host.driver().activateMenuItemId("settings"));
    host.driver().settingsModel().syncFromShell(host.driver().controller().shell());
    host.driver().settingsModel().setVerticalFovDegrees(82.0f);
    host.driver().settingsModel().setMouseSensitivity(0.14f, 0.12f);
    CHECK(host.driver().controller().isSettingsOpen());
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(host.windowPump().isFocused());

    // Initial size -> 1280x720.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1280, 720));
    const auto rInit = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(rInit.displayResized && rInit.clientWidth == 1280 && rInit.clientHeight == 720);
    CHECK(!host.isMinimized());

    // WM_DPICHANGED (144 = 150%) + WM_DISPLAYCHANGE (2560x1440) during open dirty PauseMenu overlay.
    host.dispatchWindowMessage(win32_window_msg::kDpiChanged, packDpi(144, 144), 0);
    host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, packSize(2560, 1440));
    const auto rDpiDisp = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(rDpiDisp.dpiChanged && rDpiDisp.dpiX == 144 && rDpiDisp.dpiY == 144);
    CHECK(rDpiDisp.displayChanged && rDpiDisp.displayChangeWidth == 2560 && rDpiDisp.displayChangeHeight == 1440);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5, 1e-4));
    CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
    CHECK(host.driver().controller().isSettingsOpen());
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(approxEq(host.driver().settingsModel().working().display.verticalFovDegrees, 82.0, 1e-4));
    CHECK(approxEq(host.driver().settingsModel().working().sensitivity.mouseYawDegPerCount, 0.14, 1e-4));
    CHECK(host.windowPump().isFocused());

    // Minimize -> focus/dirty edits preserved, minimized=true, client dimensions not clobbered.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    const auto rMin = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(host.isMinimized());
    CHECK(!rMin.displayResized);
    CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
    CHECK(host.driver().controller().isSettingsOpen());
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(host.windowPump().isFocused());

    // Restore to 1920x1080 -> prevClientSize reflects pre-minimize 1280x720, dirty edits intact.
    host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1920, 1080));
    const auto rRest = host.stepFrame(1.0 / 60.0, 0.001, noop);
    CHECK(!host.isMinimized());
    CHECK(rRest.displayResized);
    CHECK(rRest.prevClientWidth == 1280 && rRest.prevClientHeight == 720);
    CHECK(rRest.clientWidth == 1920 && rRest.clientHeight == 1080);
    CHECK(host.driver().controller().shell().router().state() == AppState::PauseMenu);
    CHECK(host.driver().controller().isSettingsOpen());
    CHECK(host.driver().settingsModel().isDirty());
    CHECK(approxEq(host.driver().settingsModel().working().display.verticalFovDegrees, 82.0, 1e-4));
    CHECK(approxEq(host.driver().settingsModel().working().sensitivity.mouseYawDegPerCount, 0.14, 1e-4));
    CHECK(host.windowPump().isFocused());
}

void testHudViewStateAndStatusLineAcrossAllStatesAndDevices() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};
    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_all_states";
    entry.selection.title = "Hud All States";
    entry.selection.zoneFile = "flat.z";
    driver.controller().setCatalog({entry});

    auto checkBothDevices = [&](AppState expectedState, const char* expectedTag) {
        const auto kb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        const auto pad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(kb.state == expectedState);
        CHECK(pad.state == expectedState);
        CHECK(std::string(kb.layoutTag) == expectedTag);
        CHECK(kb.promptDevice == PromptDeviceFamily::KeyboardMouse);
        CHECK(pad.promptDevice == PromptDeviceFamily::Gamepad);

        const std::string kbStatus = formatShellHudStatusLine(kb);
        const std::string padStatus = formatShellHudStatusLine(pad);
        CHECK(kbStatus.find(std::string("state=") + appStateName(expectedState)) != std::string::npos);
        CHECK(kbStatus.find(std::string("tag=") + expectedTag) != std::string::npos);
        CHECK(padStatus.find(std::string("state=") + appStateName(expectedState)) != std::string::npos);

        if (expectedState == AppState::LiveHunt) {
            CHECK(!kb.weaponSlotHints.empty());
            CHECK(!pad.weaponSlotHints.empty());
            CHECK(!kb.weaponSlotBarText.empty());
            CHECK(!pad.weaponSlotBarText.empty());
        } else {
            CHECK(kb.weaponSlotHints.empty());
            CHECK(pad.weaponSlotHints.empty());
        }
        return std::pair<ShellHudViewState, ShellHudViewState>{kb, pad};
    };

    // MainMenu
    {
        const auto [kb, pad] = checkBothDevices(AppState::MainMenu, "screen:mainmenu");
        CHECK(!kb.promptHints.empty());
        CHECK(!pad.promptHints.empty());
        CHECK(kb.promptBarText != pad.promptBarText);
    }

    // ContractBriefing
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    {
        const auto [kb, pad] = checkBothDevices(AppState::ContractBriefing, "gameinfo:missiondialog");
        CHECK(kb.hasActiveBriefing && pad.hasActiveBriefing);
        CHECK(kb.briefing.title == "Hud All States");
        CHECK(kb.promptBarText != pad.promptBarText);
    }

    // Loading
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.beginLoad());
    {
        const auto [kb, pad] = checkBothDevices(AppState::Loading, "screen:loading_screen");
        CHECK(kb.promptHints.empty());
        CHECK(pad.promptHints.empty());
    }

    // LiveHunt
    CHECK(driver.completeLoad());
    driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    {
        const auto [kb, pad] = checkBothDevices(AppState::LiveHunt, "hud:live");
        CHECK(kb.promptBarText != pad.promptBarText);
        CHECK(kb.weaponSlotHints.size() == 6u);
        CHECK(pad.weaponSlotHints.size() == 6u);
    }

    // PauseMenu
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    {
        const auto [kb, pad] = checkBothDevices(AppState::PauseMenu, "menu:pause");
        CHECK(kb.hasActivePause && pad.hasActivePause);
        CHECK(kb.promptBarText != pad.promptBarText);
    }

    // TrophySummary
    pp::HuntSummary summary{};
    summary.missionId = "hud_all_states";
    summary.missionName = "Hud All States";
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    {
        const auto [kb, pad] = checkBothDevices(AppState::TrophySummary, "gameinfo:trophydialog");
        CHECK(kb.hasActiveTrophy && pad.hasActiveTrophy);
        CHECK(kb.trophy.missionName == "Hud All States");
        CHECK(kb.promptBarText != pad.promptBarText);
    }
}

void testSettingsMalformedPartialIniAndAllBindingsRoundTrip() {
    using namespace pp::app;

    // 1. Malformed/partial INI keeps safe defaults for missing/corrupt keys
    //    while still applying valid keys.
    const std::string partialIni =
        "# comment line\n"
        "garbage_without_equals\n"
        "[display]\n"
        "width=1920\n"
        "height=not_a_number\n"
        "refreshHz=9999\n"
        "cl_fov=77.5\n"
        "[sensitivity]\n"
        "mouseYawDegPerCount=nan\n"
        "invertMouseY=true\n"
        "[bindings]\n"
        "PrimaryFire=F,None,Left,RT\n"
        "Reload=BadFormatHere\n";

    AppSettings parsed{};
    const auto parseRes = parseAppSettings(partialIni, parsed);
    CHECK(parseRes.malformedLines == 1u);
    CHECK(parseRes.appliedKeys >= 4u);
    CHECK(parseRes.ignoredKeys >= 2u);
    const AppSettings defaults{};
    // Valid keys applied.
    CHECK(parsed.display.width == 1920);
    CHECK(approxEq(parsed.display.verticalFovDegrees, 77.5, 1e-4));
    CHECK(parsed.sensitivity.invertMouseY);
    const auto pfIdx = static_cast<std::size_t>(AppAction::PrimaryFire);
    const auto rlIdx = static_cast<std::size_t>(AppAction::Reload);
    CHECK(parsed.bindings[pfIdx].primaryKey == AppKey::F);
    CHECK(parsed.bindings[pfIdx].mouse == AppMouseBtn::Left);
    CHECK(parsed.bindings[pfIdx].pad == AppPadBtn::RT);
    // Missing/corrupt keys stay at safe defaults or clamped bounds.
    CHECK(parsed.display.height == defaults.display.height);
    CHECK(parsed.display.refreshHz <= 1000 && parsed.display.refreshHz >= 30);
    CHECK(approxEq(parsed.sensitivity.mouseYawDegPerCount, defaults.sensitivity.mouseYawDegPerCount, 1e-4));
    CHECK(parsed.bindings[rlIdx].primaryKey == defaults.bindings[rlIdx].primaryKey);
    CHECK(parsed.display.mode == defaults.display.mode);

    // 2. Round-trip all 23 action bindings verbatim through serialize/parse and SettingsMenuModel.
    AppSettings custom{};
    for (std::size_t i = 0; i < custom.bindings.size(); ++i) {
        ActionBinding b{};
        b.action = static_cast<AppAction>(i);
        b.primaryKey = static_cast<AppKey>((i % 26u) + 1u); // A..Z
        b.secondaryKey = (i % 2u == 0u) ? AppKey::None : AppKey::Space;
        b.mouse = (i == static_cast<std::size_t>(AppAction::PrimaryFire))
            ? AppMouseBtn::Left
            : ((i == static_cast<std::size_t>(AppAction::SecondaryAim)) ? AppMouseBtn::Right : AppMouseBtn::None);
        b.pad = (i % 3u == 0u) ? AppPadBtn::South : AppPadBtn::East;
        custom.bindings[i] = b;
    }

    const std::string serialized = serializeAppSettings(custom);
    AppSettings reloaded{};
    const auto reloadRes = parseAppSettings(serialized, reloaded);
    CHECK(reloadRes.malformedLines == 0u);
    CHECK(reloadRes.ignoredKeys == 0u);
    for (std::size_t i = 0; i < custom.bindings.size(); ++i) {
        const auto& a = custom.bindings[i];
        const auto& b = reloaded.bindings[i];
        CHECK(a.primaryKey == b.primaryKey);
        CHECK(a.secondaryKey == b.secondaryKey);
        CHECK(a.mouse == b.mouse);
        CHECK(a.pad == b.pad);
    }

    AppShell shell;
    applySettings(shell, reloaded);
    SettingsMenuModel model;
    model.syncFromShell(shell);
    CHECK(!model.isDirty());
    CHECK(!model.apply(shell));
    for (std::size_t i = 0; i < custom.bindings.size(); ++i) {
        const auto action = static_cast<AppAction>(i);
        const auto& a = custom.bindings[i];
        const auto& b = shell.controls().bindings().get(action);
        CHECK(a.primaryKey == b.primaryKey);
        CHECK(a.secondaryKey == b.secondaryKey);
        CHECK(a.mouse == b.mouse);
        CHECK(a.pad == b.pad);
    }
}

void testWin32CloseDestroyDuringPauseSettingsOverlayShutdown() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};
    const auto tmpDir = std::filesystem::temp_directory_path() / "pp_app_shell_pause_close_destroy";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    auto runCase = [&](bool useDestroy, bool persistSettings, const char* fileName) {
        const auto iniPath = tmpDir / fileName;
        const std::string iniArg = iniPath.string();
        const char* argv[] = {
            "app_shell",
            "--settings",
            iniArg.c_str(),
            "--refresh",
            "120",
            "--no-vsync",
            "--fov",
            "70"
        };

        AppShellWin32Host host;
        const auto start = host.startup(8, argv);
        CHECK(start.ok && !start.exitEarly);
        CHECK(approxEq(host.driver().controller().shell().display().verticalFovDegrees, 70.0, 1e-4));

        ContractCatalogEntry entry{};
        entry.selection.contractId = "pause_close_destroy";
        entry.selection.title = "Pause Close Destroy";
        entry.selection.zoneFile = "flat.z";
        host.driver().controller().setCatalog({entry});
        CHECK(host.driver().controller().selectCatalogContractByIndex(0));
        CHECK(host.driver().activateMenuItemId("start_hunt"));
        CHECK(host.driver().completeLoad());
        CHECK(host.driver().controller().shell().router().requestPause() == TransitionResult::Ok);
        host.driver().controller().syncAfterExternalTransition();

        // Step one frame so budgetStats has paced frames.
        const auto paced = host.stepFrame(1.0 / 120.0, 0.003, noop);
        CHECK(!paced.shouldQuit);

        // Open PauseMenu settings overlay and stage an UNAPPLIED dirty edit.
        CHECK(host.driver().openSettings());
        host.driver().settingsModel().setVerticalFovDegrees(88.0f);
        CHECK(host.driver().controller().isSettingsOpen());
        CHECK(host.driver().settingsModel().isDirty());

        // Hold a key so we verify transient state is cleared on close/destroy.
        host.dispatchWindowMessage(win32_msg::kKeyDown, static_cast<std::uintptr_t>('W'), 0);

        // Dispatch WM_CLOSE or WM_DESTROY while overlay is open and dirty.
        const std::uint32_t msg = useDestroy ? win32_window_msg::kDestroy : win32_window_msg::kClose;
        const auto wmRes = host.dispatchWindowMessage(msg, 0, 0);
        CHECK(useDestroy ? wmRes.destroyReceived : wmRes.closeRequested);
        CHECK(host.shouldQuit());
        CHECK(host.driver().controller().shell().router().state() == AppState::Exiting);

        const auto afterClose = host.stepFrame(1.0 / 120.0, 0.002, noop);
        CHECK(afterClose.shouldQuit);

        const bool saved = host.shutdown(persistSettings);
        const std::string summary = host.lastShutdownSummary();
        CHECK(summary.find(formatDisplaySummaryLine(host.driver().controller().shell().display())) !=
              std::string::npos);
        CHECK(summary.find("budget=") != std::string::npos);
        if (persistSettings) {
            CHECK(saved);
            CHECK(summary.find("shutdown settings=saved ") == 0);
            CHECK(std::filesystem::exists(iniPath, ec));
            AppSettings reloaded{};
            CHECK(loadAppSettingsFile(iniPath.string(), reloaded).ok);
            // Must persist the applied shell FOV (70), NOT the unapplied dirty edit (88).
            CHECK(approxEq(reloaded.display.verticalFovDegrees, 70.0, 1e-4));
        } else {
            CHECK(saved);
            CHECK(summary.find("shutdown settings=skipped ") == 0);
            CHECK(!std::filesystem::exists(iniPath, ec));
        }
    };

    runCase(false, false, "wm_close_skip.ini");
    runCase(true, true, "wm_destroy_save.ini");
    std::filesystem::remove_all(tmpDir, ec);
}

void testLoadingFailRetryCompleteCueOrderingAndRollover() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "fail_retry_rollover";
    entry.selection.title = "Fail Retry Rollover";
    entry.selection.zoneFile = "rollover.z";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker fullCues;
    ShellAudioCueTracker ringCues;
    ringCues.setMaxHistory(6u);
    fullCues.reset(driver);
    ringCues.reset(driver);

    std::vector<ShellAudioCueEvent> allEvents;
    auto recordStep = [&](const ShellSessionStepReport& step) {
        const auto evs = fullCues.collect(driver, step);
        allEvents.insert(allEvents.end(), evs.begin(), evs.end());
        (void)ringCues.collectAndRecord(driver, step);
    };

    // Attempt 1: Briefing -> Loading -> CatalogAssets -> Fail back to Briefing.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    {
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        recordStep(step);
    }
    CHECK(driver.loader().advanceStage(driver.controller())); // CatalogAssets
    {
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        recordStep(step);
    }
    CHECK(driver.failLoad("missing texture"));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    CHECK(driver.loader().stage() == LoadStage::Failed);
    {
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        recordStep(step);
    }

    // Attempt 2: Retry -> walk all stages -> Completed -> LiveHunt.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    {
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        recordStep(step);
    }
    for (int i = 0; i < 4; ++i) {
        CHECK(driver.loader().advanceStage(driver.controller()));
        ShellSessionStepReport step{};
        step.loadStatus = driver.loader().status();
        recordStep(step);
    }
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(driver.loader().stage() == LoadStage::Completed);

    // Exact expected cue ordering across fail -> retry -> complete.
    const std::vector<ShellAudioCueId> expectedIds = {
        ShellAudioCueId::StateEnterLoading,
        ShellAudioCueId::LoadStageAdvanced,   // ZoneGeometry
        ShellAudioCueId::LoadStageAdvanced,   // CatalogAssets
        ShellAudioCueId::StateEnterBriefing,
        ShellAudioCueId::LoadFailed,
        ShellAudioCueId::StateEnterLoading,
        ShellAudioCueId::LoadStageAdvanced,   // ZoneGeometry (retry)
        ShellAudioCueId::LoadStageAdvanced,   // CatalogAssets
        ShellAudioCueId::LoadStageAdvanced,   // SessionEntities
        ShellAudioCueId::LoadStageAdvanced,   // Finalize
        ShellAudioCueId::StateEnterLiveHunt,
        ShellAudioCueId::LoadCompleted,
    };
    CHECK(allEvents.size() == expectedIds.size());
    for (std::size_t i = 0; i < expectedIds.size() && i < allEvents.size(); ++i) {
        CHECK(allEvents[i].id == expectedIds[i]);
    }
    // Check failure detail preserved.
    CHECK(allEvents[4].detail == "missing texture");

    // Bounded ring keeps only the last 6 events verbatim.
    const auto& ring = ringCues.history();
    CHECK(ring.size() == 6u);
    const std::size_t offset = allEvents.size() - ring.size();
    for (std::size_t i = 0; i < ring.size(); ++i) {
        CHECK(ring[i].id == allEvents[offset + i].id);
        CHECK(ring[i].detail == allEvents[offset + i].detail);
    }
    CHECK(formatShellAudioCueHistory(ring, true) ==
          "LoadStageAdvanced(ZoneGeometry) -> LoadStageAdvanced(CatalogAssets) -> "
          "LoadStageAdvanced(SessionEntities) -> LoadStageAdvanced(Finalize) -> "
          "StateEnterLiveHunt(LiveHunt) -> LoadCompleted(Load complete)");
}

void testFieldSessionBridgeCrouchSprintInvertYAndScopeZoomAcrossPause120And240Hz() {
    using namespace pp::app;

    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    auto makeSession = [](const char* id) {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = id;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        return pp::FieldSession(sCfg);
    };

    auto runAtRefresh = [&](int refreshHz, bool invertY, bool aimZoom) {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.refreshHz = refreshHz;
        shell.setDisplay(disp);

        SensitivitySettings sens = shell.controls().settings();
        sens.invertMouseY = invertY;
        sens.scopeZoomSensMultiplier = 0.5f;
        shell.controls().setSettings(sens);

        CHECK(shell.router().selectContract(ContractSelection{"bridge_inv_zoom", "Bridge Inv Zoom", "flat.z"}) ==
              TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        shell.clock().reset();

        pp::GroundWalkState walkState{};
        pp::FieldSession session = makeSession("bridge_inv_zoom");
        CHECK(session.isValid());

        const double dt = 1.0 / static_cast<double>(refreshHz);
        const int framesPerQuarterSec = refreshHz / 4; // 30 @ 120Hz, 60 @ 240Hz

        // Phase 1: crouch + sprint held simultaneously (crouch must override sprint).
        for (int i = 0; i < framesPerQuarterSec; ++i) {
            RawFrameInput in{};
            in.focused = true;
            in.setKey(AppKey::W, true);
            in.setKey(AppKey::C, true);
            in.setKey(AppKey::LeftShift, true);
            if (aimZoom) {
                in.setMouse(AppMouseBtn::Right, true);
            }
            if (i == 0) {
                in.mouseDeltaX = 20.0f;
                in.mouseDeltaY = 10.0f;
            }
            (void)advanceAppShellWithFieldSession(shell, walkState, session, dt, in, flatSampler);
        }
        const float yawAfterP1 = walkState.yaw;
        const float pitchAfterP1 = walkState.pitch;
        const float zAfterP1 = walkState.z;

        // Pause -> send held input + look delta -> verify completely dropped / frozen.
        CHECK(shell.router().requestPause() == TransitionResult::Ok);
        RawFrameInput pausedIn{};
        pausedIn.focused = true;
        pausedIn.setKey(AppKey::W, true);
        pausedIn.setKey(AppKey::C, true);
        pausedIn.mouseDeltaX = 100.0f;
        pausedIn.mouseDeltaY = 50.0f;
        const auto pausedRes = advanceAppShellWithFieldSession(shell, walkState, session, dt, pausedIn, flatSampler);
        CHECK(pausedRes.frame.stepsExecuted == 0);
        CHECK(!pausedRes.walkedThisFrame);
        CHECK(approxEq(walkState.yaw, yawAfterP1, 1e-6));
        CHECK(approxEq(walkState.pitch, pitchAfterP1, 1e-6));
        CHECK(approxEq(walkState.z, zAfterP1, 1e-6));

        // Resume and step another 0.25s.
        CHECK(shell.router().resume() == TransitionResult::Ok);
        for (int i = 0; i < framesPerQuarterSec; ++i) {
            RawFrameInput in{};
            in.focused = true;
            in.setKey(AppKey::W, true);
            in.setKey(AppKey::C, true);
            in.setKey(AppKey::LeftShift, true);
            if (aimZoom) {
                in.setMouse(AppMouseBtn::Right, true);
            }
            if (i == 0) {
                in.mouseDeltaX = 20.0f;
                in.mouseDeltaY = 10.0f;
            }
            (void)advanceAppShellWithFieldSession(shell, walkState, session, dt, in, flatSampler);
        }
        return std::tuple<float, float, float, bool, bool>{
            walkState.yaw, walkState.pitch, walkState.z,
            walkState.stance == pp::GroundStance::Crouching,
            walkState.stance == pp::GroundStance::Sprinting};
    };

    const auto [yaw120, pitch120, z120, crouch120, sprint120] = runAtRefresh(120, false, false);
    const auto [yaw240, pitch240, z240, crouch240, sprint240] = runAtRefresh(240, false, false);
    CHECK(crouch120 && crouch240);
    CHECK(!sprint120 && !sprint240);
    CHECK(approxEq(yaw120, yaw240, 1e-4));
    CHECK(approxEq(pitch120, pitch240, 1e-4));
    CHECK(approxEq(z120, z240, 1e-4));

    // invertMouseY flips pitch sign exactly.
    const auto [yawInv, pitchInv, _zInv, _cInv, _sInv] = runAtRefresh(120, true, false);
    CHECK(approxEq(yawInv, yaw120, 1e-5));
    CHECK(approxEq(pitchInv, -pitch120, 1e-5));

    // SecondaryAim applies scopeZoomSensMultiplier (0.5x) identically at 120 Hz and 240 Hz.
    const auto [yawZoom120, pitchZoom120, _zZ120, _cZ120, _sZ120] = runAtRefresh(120, false, true);
    const auto [yawZoom240, pitchZoom240, _zZ240, _cZ240, _sZ240] = runAtRefresh(240, false, true);
    CHECK(approxEq(yawZoom120, yawZoom240, 1e-4));
    CHECK(approxEq(pitchZoom120, pitchZoom240, 1e-4));
    CHECK(approxEq(yawZoom120, yaw120 * 0.5, 1e-4));
    CHECK(approxEq(pitchZoom120, pitch120 * 0.5, 1e-4));
}

void testWin32RawMouseInputCaptureChangedAndKillFocusState() {
    using namespace pp::app;

    // Raw mouse registration constants and flag computation.
    CHECK(win32_raw_input::kUsagePageGeneric == 0x01u);
    CHECK(win32_raw_input::kUsageGenericMouse == 0x02u);
    CHECK(computeRawMouseFlags(false) == win32_raw_input::kFlagRemove);
    RawMouseRegistrationOptions opts{};
    opts.disableLegacyMouseMessages = true;
    opts.captureMouse = true;
    opts.inputSink = false;
    const std::uint32_t enabledFlags = computeRawMouseFlags(true, opts);
    CHECK((enabledFlags & win32_raw_input::kFlagNoLegacy) == win32_raw_input::kFlagNoLegacy);
    CHECK((enabledFlags & win32_raw_input::kFlagCaptureMouse) == win32_raw_input::kFlagCaptureMouse);
    CHECK((enabledFlags & win32_raw_input::kFlagInputSink) == 0u);
    opts.inputSink = true;
    CHECK((computeRawMouseFlags(true, opts) & win32_raw_input::kFlagInputSink) ==
          win32_raw_input::kFlagInputSink);

    Win32InputAccumulator acc;
    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
    CHECK(acc.isFocused());

    // Scale clamps out-of-range/non-finite safely and applies to raw counts.
    acc.setRawMouseScale(2.0f);
    CHECK(approxEq(acc.rawMouseScale(), 2.0f, 1e-6));
    acc.addWin32RawMouseCounts(10, -5); // +X right, -(-5) = +5 up -> scaled (20, 10)
    acc.addWin32RawMouseCounts(3, 4);   // scaled (6, -8) -> total (26, 2)

    // Hold W and left mouse button, add fractional high-DPI wheel tick.
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0, 0));
    const std::uintptr_t halfWheel =
        static_cast<std::uintptr_t>(static_cast<std::uint16_t>(win32_msg::kWheelDelta / 2)) << 16;
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, halfWheel, 0));
    CHECK(acc.wheelDeltaRemainder() == win32_msg::kWheelDelta / 2);

    // WM_CAPTURECHANGED clears mouse buttons, raw deltas, and wheel remainder,
    // while preserving focus and held keyboard keys.
    CHECK(acc.handleMessage(win32_msg::kCaptureChanged, 0, 0));
    CHECK(acc.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput afterCapture = acc.consumeFrameInput();
    CHECK(afterCapture.focused);
    CHECK(afterCapture.hasKey(AppKey::W));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(afterCapture.mouseDeltaX, 0.0f, 1e-6));
    CHECK(approxEq(afterCapture.mouseDeltaY, 0.0f, 1e-6));

    // Accumulate new raw counts + button + key, then WM_KILLFOCUS clears everything.
    acc.addWin32RawMouseCounts(12, -6);
    CHECK(acc.handleMessage(win32_msg::kRButtonDown, 0, 0));
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, halfWheel, 0));
    CHECK(acc.handleMessage(win32_msg::kKillFocus, 0, 0));
    CHECK(!acc.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput afterBlur = acc.consumeFrameInput();
    CHECK(!afterBlur.focused);
    CHECK(!afterBlur.hasKey(AppKey::W));
    CHECK(!afterBlur.hasMouse(AppMouseBtn::Right));
    CHECK(approxEq(afterBlur.mouseDeltaX, 0.0f, 1e-6));
    CHECK(approxEq(afterBlur.mouseDeltaY, 0.0f, 1e-6));
}

void testShellCliPresetRefreshFovOverControllerCouchIni() {
    using namespace pp::app;

    namespace fs = std::filesystem;
    const fs::path iniPath = fs::temp_directory_path() / "pp_app_shell_preset_cli_over_couch.ini";
    std::error_code ec;
    fs::remove(iniPath, ec);

    // Save a ControllerCouch INI first.
    const AppSettings couch = buildShellSettingsPreset(ShellSettingsPreset::ControllerCouch);
    CHECK(saveAppSettingsFile(iniPath.string(), couch));
    CHECK(couch.display.refreshHz == 60);
    CHECK(couch.display.vsync);
    CHECK(approxEq(couch.display.verticalFovDegrees, 68.0f, 1e-4));

    const std::string iniArg = iniPath.string();
    const char* argv[] = {
        "app_shell_test",
        "--settings", iniArg.c_str(),
        "--preset", "high_refresh_competitive",
        "--refresh", "144",
        "--fov", "82.5",
        "--width", "2560",
        "--height", "1440",
    };

    ShellHostSession host{};
    const auto res = initializeShellHost(host, 13, argv);
    CHECK(res.ok && !res.exitEarly);
    CHECK(res.loadedSettings);
    CHECK(res.effectivePresetName == "high_refresh_competitive");

    const DisplayConfig& disp = host.controller.shell().display();
    CHECK(disp.width == 2560);
    CHECK(disp.height == 1440);
    CHECK(approxEq(disp.aspectRatio(), 2560.0f / 1440.0f, 1e-4));
    CHECK(disp.refreshHz == 144);
    CHECK(!disp.vsync);
    CHECK(disp.mode == DisplayMode::BorderlessFullscreen);
    CHECK(approxEq(disp.verticalFovDegrees, 82.5f, 1e-4));

    // Sensitivity/toggle settings from HighRefreshCompetitive override ControllerCouch INI.
    const SensitivitySettings& sens = host.controller.shell().controls().settings();
    CHECK(approxEq(sens.mouseYawDegPerCount, 0.018f, 1e-5));
    CHECK(!sens.toggleCrouch);
    CHECK(!sens.toggleSprint);
    CHECK(!sens.autoReload);

    // Syncing into SettingsMenuModel leaves no stale dirty state.
    SettingsMenuModel model(captureSettings(host.controller.shell()));
    CHECK(!model.isDirty());
    CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
    CHECK(res.startupSummary.find(formatDisplaySummaryLine(disp)) != std::string::npos);

    fs::remove(iniPath, ec);
}

void testBriefingAndTrophyCardMultiObjectiveTimeLimitMixedSpecies() {
    using namespace pp::app;

    // 1. BriefingCard with Trigger1, time limit, weight requirement, alive flag, and multiple other species.
    ContractCatalogEntry entry{};
    entry.selection.contractId = "multi_obj_timed_01";
    entry.selection.title = "Canyon Multi-Target";
    entry.selection.zoneFile = "canyon01.zon";
    entry.selection.missionKey = "mission_canyon_01";
    entry.timeOfDay = "06:30";
    entry.isTrophyHunt = false;
    entry.hasParsedTrigger1 = true;
    entry.parsedTrigger1.species = "Tyrannosaur";
    entry.parsedTrigger1.gender = "M";
    entry.parsedTrigger1.pay = 4500;
    entry.parsedTrigger1.quantity = 2;
    entry.parsedTrigger1.weightReqPounds = 12000;
    entry.parsedTrigger1.timeSeconds = 750; // 12:30
    entry.parsedTrigger1.aliveRequired = true;
    entry.parsedTrigger1.otherDinosMask =
        dino_species_mask::kUtahraptor | dino_species_mask::kTriceratops;

    const BriefingCard brief = buildBriefingCard(entry);
    CHECK(brief.valid());
    CHECK(brief.timeLimitSeconds == 750);
    CHECK(brief.aliveRequired);
    CHECK(brief.otherSpecies.size() == 2u);
    const std::string briefText = formatBriefingCardText(brief);
    CHECK(briefText.find("Contract: Canyon Multi-Target (multi_obj_timed_01)") != std::string::npos);
    CHECK(briefText.find("Target: Tyrannosaur x2 [M] (Alive)") != std::string::npos);
    CHECK(briefText.find("Pay: $4500  Limit: 12:30") != std::string::npos);
    CHECK(briefText.find("Min Weight: 12000 lb") != std::string::npos);
    CHECK(briefText.find("Other Wildlife:") != std::string::npos);

    // 2. TrophyCard with multi-objective progress, time limit, and mixed species outcomes.
    pp::HuntSummary summary{};
    summary.missionId = "multi_obj_timed_01";
    summary.missionName = "Canyon Multi-Target";
    summary.mapName = "canyon01.zon";
    summary.status = pp::MissionStatus::Succeeded;
    summary.earnedReward = 5250;
    summary.maxPossibleReward = 6000;
    summary.elapsedSeconds = 515.0; // 8:35
    summary.timeLimitSeconds = 750.0; // 12:30
    summary.hasTimeLimit = true;
    summary.requiredObjectives = 2u;
    summary.completedRequiredObjectives = 2u;
    summary.optionalObjectives = 1u;
    summary.completedOptionalObjectives = 1u;
    summary.uniqueTargetsTaken = 3u;
    summary.defeatedCount = 1u;
    summary.sedatedCount = 2u;
    summary.heaviestTargetWeight = 13450.5f;

    pp::ObjectiveProgressSnapshot o1{};
    o1.id = "req_trex";
    o1.label = "Sedate Tyrannosaur";
    o1.role = pp::ObjectiveRole::Required;
    o1.status = pp::ObjectiveStatus::Completed;
    o1.currentCount = 2u;
    o1.targetCount = 2u;
    o1.earnedReward = 4500;
    summary.objectives.push_back(o1);

    pp::ObjectiveProgressSnapshot o2{};
    o2.id = "opt_raptor";
    o2.label = "Remove Raptor";
    o2.role = pp::ObjectiveRole::Optional;
    o2.status = pp::ObjectiveStatus::Completed;
    o2.currentCount = 1u;
    o2.targetCount = 1u;
    o2.earnedReward = 750;
    summary.objectives.push_back(o2);

    pp::SpeciesTally s1{};
    s1.speciesTag = "Tyrannosaur";
    s1.totalTaken = 2u;
    s1.defeatedCount = 0u;
    s1.sedatedCount = 2u;
    s1.heaviestWeight = 13450.5f;
    summary.speciesTallies.push_back(s1);

    pp::SpeciesTally s2{};
    s2.speciesTag = "Raptor";
    s2.totalTaken = 1u;
    s2.defeatedCount = 1u;
    s2.sedatedCount = 0u;
    s2.heaviestWeight = 420.0f;
    summary.speciesTallies.push_back(s2);

    const TrophyCard trophy = buildTrophyCard(summary);
    CHECK(trophy.succeeded());
    CHECK(trophy.objectives.size() == 2u);
    CHECK(trophy.speciesLines.size() == 2u);
    const std::string trophyText = formatTrophyCardText(trophy);
    CHECK(trophyText.find("Status: Succeeded") != std::string::npos);
    CHECK(trophyText.find("Payout: $5250 / $6000") != std::string::npos);
    CHECK(trophyText.find("Time: 8:35 / 12:30") != std::string::npos);
    CHECK(trophyText.find("Objectives: 2/2 required, 1/1 optional") != std::string::npos);
    CHECK(trophyText.find("Heaviest Target: 13450.5 lb") != std::string::npos);
    CHECK(trophyText.find("Species: Tyrannosaur (total=2, defeated=0, sedated=2, max=13450.5 lb)") != std::string::npos);
    CHECK(trophyText.find("Species: Raptor (total=1, defeated=1, sedated=0, max=420.0 lb)") != std::string::npos);
}

void testAudioCueHuntRestartedOrderingAndBoundedRingTruncation() {
    using namespace pp::app;

    ContractCatalogEntry entry{};
    entry.selection.contractId = "restart_cue_01";
    entry.selection.title = "Restart Cue Hunt";
    entry.selection.zoneFile = "canyon01.zon";

    ShellSessionDriver driver;
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    driver.setAutoBeginLoadOnEnter(true);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);
    CHECK(tracker.maxHistory() == 4u);
    CHECK(tracker.history().empty());

    auto noopStep = [](double, const auto&) {};

    // Enter Briefing (already selected above) -> Loading -> LiveHunt.
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    driver.controller().syncAfterExternalTransition();
    auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);

    CHECK(driver.activateMenuItemId("start_hunt"));
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);
    CHECK(driver.completeLoad());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(tracker.history().size() <= 4u);

    // 1. Restart from PauseMenu: verify StateEnterLoading -> HuntRestarted ordering.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    CHECK(driver.restartHunt());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const auto pauseRestartCues = tracker.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::Loading);

    bool sawEnterLoading = false;
    bool sawRestartAfterLoading = false;
    for (const auto& ev : pauseRestartCues) {
        if (ev.id == ShellAudioCueId::StateEnterLoading) {
            sawEnterLoading = true;
        } else if (ev.id == ShellAudioCueId::HuntRestarted && sawEnterLoading) {
            sawRestartAfterLoading = true;
            CHECK(ev.detail == "restart_cue_01");
        }
    }
    CHECK(sawEnterLoading);
    CHECK(sawRestartAfterLoading);
    CHECK(tracker.history().size() == 4u);

    // Complete load and finish hunt -> TrophySummary.
    CHECK(driver.completeLoad());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);
    pp::HuntSummary summary{};
    summary.missionId = "restart_cue_01";
    summary.status = pp::MissionStatus::Succeeded;
    CHECK(driver.controller().shell().router().completeHunt(summary) == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    tracker.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::TrophySummary);

    // 2. Restart from TrophySummary: verify ordering and bounded ring truncation.
    CHECK(driver.restartHunt());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
    const std::vector<ShellAudioCueEvent> trophyRestartCues = tracker.collectAndRecord(driver, step);
    CHECK(driver.controller().shell().router().state() == AppState::Loading);

    bool sawTrophyLoading = false;
    bool sawTrophyRestart = false;
    for (const auto& ev : trophyRestartCues) {
        if (ev.id == ShellAudioCueId::StateEnterLoading) {
            sawTrophyLoading = true;
        } else if (ev.id == ShellAudioCueId::HuntRestarted && sawTrophyLoading) {
            sawTrophyRestart = true;
            CHECK(ev.detail == "restart_cue_01");
        }
    }
    CHECK(sawTrophyLoading);
    CHECK(sawTrophyRestart);
    CHECK(tracker.history().size() == 4u);

    // Shrink cap dynamically and verify tail truncation.
    tracker.setMaxHistory(2);
    CHECK(tracker.history().size() == 2u);
    tracker.clearHistory();
    CHECK(tracker.history().empty());
}

void testWin32DisplayDpiMinimizeRestoreNegativeOriginMonitor() {
    using namespace pp::app;

    auto packSize = [](std::uint16_t w, std::uint16_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(static_cast<std::uint32_t>(w) |
                                          (static_cast<std::uint32_t>(h) << 16));
    };
    auto packDpi = [](std::uint16_t x, std::uint16_t y) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(x) |
                                           (static_cast<std::uint32_t>(y) << 16));
    };

    // Secondary monitor to the left of primary (negative X and negative Y origin).
    const RectPx secBounds{-2560, -1440, 0, 0};
    const RectPx secWork{-2560, -1400, 0, 0};

    Win32WindowPump pump;
    DisplayConfig cfg{};
    cfg.width = 1600;
    cfg.height = 900;
    cfg.refreshHz = 144;
    cfg.mode = DisplayMode::Windowed;
    cfg.verticalFovDegrees = 70.0f;

    // 1. WM_DISPLAYCHANGE to 2560x1440.
    const auto dispRes = pump.dispatchMessage(
        win32_window_msg::kDisplayChange, 32u, packSize(2560u, 1440u));
    CHECK(dispRes.handled && dispRes.displayChanged);
    CHECK(dispRes.width == 2560 && dispRes.height == 1440);

    // 2. WM_DPICHANGED to 144 DPI (150% scale).
    const auto dpiRes = pump.dispatchMessage(
        win32_window_msg::kDpiChanged, packDpi(144u, 144u), 0);
    CHECK(dpiRes.handled && dpiRes.dpiChanged);
    CHECK(dpiRes.dpiX == 144 && dpiRes.dpiY == 144);
    CHECK(approxEq(dpiScaleFactor(dpiRes.dpiX), 1.5f, 1e-4));
    CHECK(scalePxForDpi(100, dpiRes.dpiX) == 150);

    // 3. WM_SIZE minimize reports minimized=true and 0x0; keep last valid config aspect ratio.
    const float preMinAspect = cfg.aspectRatio();
    CHECK(approxEq(preMinAspect, 1600.0f / 900.0f, 1e-4));
    const auto minRes = pump.dispatchMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0u, 0u));
    CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);
    CHECK(minRes.width == 0 && minRes.height == 0);
    CHECK(approxEq(cfg.aspectRatio(), preMinAspect, 1e-4));

    // 4. WM_SIZE restore back to 1600x900; placement stays centered inside negative-origin monitor.
    const auto restRes = pump.dispatchMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1600u, 900u));
    CHECK(restRes.handled && restRes.sizeChanged && !restRes.minimized);
    cfg.width = restRes.width;
    cfg.height = restRes.height;
    CHECK(approxEq(cfg.aspectRatio(), 1600.0f / 900.0f, 1e-4));

    const RectPx winRect = computeWindowRect(cfg, secWork, secBounds);
    CHECK(winRect.valid());
    CHECK(winRect.left == -2080);
    CHECK(winRect.top == -1150);
    CHECK(winRect.width() == 1600);
    CHECK(winRect.height() == 900);
    CHECK(winRect.left >= secWork.left && winRect.right <= secWork.right);
    CHECK(winRect.top >= secWork.top && winRect.bottom <= secWork.bottom);

    // Borderless fullscreen fills the entire negative-origin secondary monitor bounds.
    cfg.mode = DisplayMode::BorderlessFullscreen;
    const RectPx borderRect = computeWindowRect(cfg, secWork, secBounds);
    CHECK(borderRect.left == secBounds.left && borderRect.top == secBounds.top);
    CHECK(borderRect.right == secBounds.right && borderRect.bottom == secBounds.bottom);
    CHECK(borderRect.width() == 2560 && borderRect.height() == 1440);
}

void testSettingsClipPlanesAndAspectOverrideRoundTripAndSanitization() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());

    // 1. Valid setClipPlanes & setAspectOverride dirty tracking + compact diff + revert.
    const float origNear = model.committed().display.nearClip;
    const float origFar = model.committed().display.farClip;
    const float origAspect = model.committed().display.aspectOverride;

    model.setClipPlanes(0.5f, 2400.0f);
    model.setAspectOverride(2.38889f);
    CHECK(model.isDirty());
    const std::string diff = formatSettingsDiffCompact(model);
    CHECK(diff.find("display.near_clip:") != std::string::npos);
    CHECK(diff.find("display.far_clip:") != std::string::npos);
    CHECK(diff.find("display.aspect_override:") != std::string::npos);

    model.revert();
    CHECK(!model.isDirty());
    CHECK(approxEq(model.working().display.nearClip, origNear, 1e-5));
    CHECK(approxEq(model.working().display.farClip, origFar, 1e-4));
    CHECK(approxEq(model.working().display.aspectOverride, origAspect, 1e-5));

    // 2. Non-finite and out-of-range sanitization.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    model.setClipPlanes(nanVal, -50.0f);
    CHECK(approxEq(model.working().display.nearClip, 0.01f, 1e-5));
    CHECK(model.working().display.farClip > model.working().display.nearClip + 1.0f);

    model.setClipPlanes(2.0f, infVal);
    CHECK(approxEq(model.working().display.nearClip, 2.0f, 1e-5));
    CHECK(std::isfinite(model.working().display.farClip));
    CHECK(model.working().display.farClip >= 102.0f);

    model.setAspectOverride(-1.5f);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-5));
    model.setAspectOverride(nanVal);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-5));
    model.setAspectOverride(infVal);
    CHECK(approxEq(model.working().display.aspectOverride, 0.0f, 1e-5));
    model.setAspectOverride(0.2f);
    CHECK(approxEq(model.working().display.aspectOverride, 0.5f, 1e-5));
    model.setAspectOverride(9.5f);
    CHECK(approxEq(model.working().display.aspectOverride, 6.0f, 1e-5));

    // 3. Apply valid values, serialize to INI, parse back, and verify round-trip.
    model.setClipPlanes(0.35f, 1850.0f);
    model.setAspectOverride(1.6f);
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    const std::string ini = serializeAppSettings(captureSettings(shell));
    AppSettings parsed{};
    const auto parseRes = parseAppSettings(ini, parsed);
    CHECK(parseRes.ok && parseRes.malformedLines == 0);
    CHECK(approxEq(parsed.display.nearClip, 0.35f, 1e-4));
    CHECK(approxEq(parsed.display.farClip, 1850.0f, 1e-2));
    CHECK(approxEq(parsed.display.aspectOverride, 1.6f, 1e-4));
}

void testPauseFooterAndPendingDiffAspectClipDistinctBindings() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "footer_aspect_clip";
    entry.selection.title = "Aspect Clip Pause Overlay";
    entry.selection.zoneFile = "cretaceous13.zon";
    driver.controller().setCatalog({entry});

    // Rebind Pause (M / Start) and Cancel (Escape / East) so they do not share a binding.
    ActionBindingTable& binds = driver.controller().shell().controls().bindings();
    binds.bindKey(AppAction::Pause, AppKey::M, false);
    binds.bindPad(AppAction::Pause, AppPadBtn::Start);
    binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
    binds.bindPad(AppAction::Cancel, AppPadBtn::East);
    driver.syncSettingsFromShell();
    CHECK(!driver.pauseAndCancelShareBinding());

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    CHECK(driver.shouldSuppressPauseToggle());

    // Edit aspectOverride, nearClip, and farClip without applying yet.
    driver.settingsModel().setAspectOverride(2.39f);
    driver.settingsModel().setClipPlanes(0.25f, 2200.0f);
    CHECK(driver.settingsModel().isDirty());

    const auto kbView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbView.hasActivePause);
    CHECK(kbView.settingsOpen);
    CHECK(kbView.settingsDirty);
    CHECK(kbView.pauseToggleSuppressed);
    CHECK(!kbView.pauseAndCancelShareBinding);
    CHECK(kbView.settingsDiffSummary.find("display.aspect_override:") != std::string::npos);
    CHECK(kbView.settingsDiffSummary.find("display.near_clip:") != std::string::npos);
    CHECK(kbView.settingsDiffSummary.find("display.far_clip:") != std::string::npos);
    CHECK(kbView.pause.pendingSettingsDiff == kbView.settingsDiffSummary);

    CHECK(kbView.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText.find("[M] Pause (Suppressed)") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText.find("display.aspect_override:") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText.find("display.near_clip:") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText.find("display.far_clip:") != std::string::npos);
    CHECK(kbView.pauseSettingsFooterText == formatPauseSettingsFooter(kbView));

    const std::string pauseText = formatPauseSnapshotText(kbView.pause);
    CHECK(pauseText.find("Pending: " + kbView.settingsDiffSummary) != std::string::npos);
    const std::string statusLine = formatShellHudStatusLine(kbView);
    CHECK(statusLine.find("pending=[") != std::string::npos);
    CHECK(statusLine.find("display.aspect_override:") != std::string::npos);
    const std::string overlayText = formatShellHudOverlaySummary(kbView);
    CHECK(overlayText.find(" | pending: ") != std::string::npos);

    const auto padView = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(padView.pause.pendingSettingsDiff == kbView.settingsDiffSummary);
    CHECK(padView.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(padView.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(padView.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(padView.pauseSettingsFooterText.find("display.aspect_override:") != std::string::npos);
    CHECK(padView.pauseSettingsFooterText.find("display.near_clip:") != std::string::npos);
    CHECK(padView.pauseSettingsFooterText.find("display.far_clip:") != std::string::npos);

    // Reverting clears pending diff while preserving distinct-binding suppressed Pause hint.
    driver.revertSettings();
    const auto cleanKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(!cleanKb.settingsDirty);
    CHECK(cleanKb.settingsDiffSummary.empty());
    CHECK(cleanKb.pause.pendingSettingsDiff.empty());
    CHECK(cleanKb.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
    CHECK(cleanKb.pauseSettingsFooterText.find("[M] Pause (Suppressed)") != std::string::npos);
    CHECK(cleanKb.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);
}

void testShellHostHeadlessAndContractPrecedenceStartupSummary() {
    using namespace pp::app;

    const auto tmpDir = std::filesystem::temp_directory_path();
    const auto tmpIni = tmpDir / "pp_app_shell_headless_contract.ini";
    const auto tmpSss = tmpDir / "pp_app_shell_headless_contract_Missions.sss";
    std::error_code ec;
    std::filesystem::remove(tmpIni, ec);
    std::filesystem::remove(tmpSss, ec);

    // Write INI defaults (1280x720@60, FOV=65, windowed).
    AppSettings iniSettings{};
    iniSettings.display.width = 1280;
    iniSettings.display.height = 720;
    iniSettings.display.refreshHz = 60;
    iniSettings.display.verticalFovDegrees = 65.0f;
    iniSettings.display.mode = DisplayMode::Windowed;
    iniSettings.display.vsync = false;
    CHECK(saveAppSettingsFile(tmpIni.string(), iniSettings));

    // Write minimal Missions.sss with two contracts.
    {
        std::ofstream out(tmpSss);
        CHECK(out.is_open());
        out << "object Mission\n"
               "{\n"
               "    set name \"Base Template\"\n"
               "}\n"
               "object alpha_hunt:Mission\n"
               "{\n"
               "    set name \"Alpha Hunt\"\n"
               "    set mapname \"alpha.z\"\n"
               "}\n"
               "object beta_hunt:Mission\n"
               "{\n"
               "    set name \"Beta Hunt\"\n"
               "    set mapname \"beta.z\"\n"
               "}\n";
    }

    const std::string iniStr = tmpIni.string();
    const std::string sssStr = tmpSss.string();

    // 1. --headless + --contract=beta_hunt preserves INI display settings and selects beta_hunt.
    {
        ShellHostSession session;
        const std::string contractArg = "--contract=beta_hunt";
        const char* argv[] = {
            "app_shell",
            "--headless",
            "--settings",
            iniStr.c_str(),
            "--sss",
            sssStr.c_str(),
            contractArg.c_str(),
        };
        const auto res = initializeShellHost(session, 7, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(session.cli.headless);
        CHECK(res.loadedSettings);
        CHECK(res.loadedCatalog);
        CHECK(res.selectedInitialContract);
        CHECK(session.controller.shell().display().width == 1280);
        CHECK(session.controller.shell().display().height == 720);
        CHECK(session.controller.shell().display().refreshHz == 60);
        CHECK(approxEq(session.controller.shell().display().verticalFovDegrees, 65.0f, 1e-3));
        CHECK(session.controller.shell().router().selectedContract().contractId == "beta_hunt");
        CHECK(res.startupSummary.find("preset=default") != std::string::npos);
        CHECK(res.startupSummary.find("1280x720@60Hz") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);
    }

    // 2. --contract without --sss fails early with populated startupSummary.
    {
        ShellHostSession session;
        const char* argv[] = {
            "app_shell",
            "--headless",
            "--settings",
            iniStr.c_str(),
            "--contract",
            "beta_hunt",
        };
        const auto res = initializeShellHost(session, 6, argv);
        CHECK(!res.ok && res.exitEarly);
        CHECK(session.cli.headless);
        CHECK(res.loadedSettings);
        CHECK(!res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("without a loaded --sss catalog") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=none") != std::string::npos);
    }

    // 3. Invalid --contract with loaded --sss fails early with populated startupSummary.
    {
        ShellHostSession session;
        const char* argv[] = {
            "app_shell",
            "--headless",
            "--settings",
            iniStr.c_str(),
            "--sss",
            sssStr.c_str(),
            "--contract",
            "missing_contract_id",
        };
        const auto res = initializeShellHost(session, 8, argv);
        CHECK(!res.ok && res.exitEarly);
        CHECK(res.loadedSettings);
        CHECK(res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("missing_contract_id") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=loaded") != std::string::npos);
    }

    std::filesystem::remove(tmpIni, ec);
    std::filesystem::remove(tmpSss, ec);
}

void testFieldSessionBridgeReleasedGatingAndZoomDeltaPause144And240Hz() {
    using namespace pp::app;

    // 1. Direct toFieldWeaponInput gating across focused/released combinations.
    {
        FrameInputSnapshot snap{};
        snap.primaryFire = true;
        snap.secondaryAim = true;
        snap.reloadPressed = true;
        snap.released = false;

        const auto active = toFieldWeaponInput(snap, true, 1.5f);
        CHECK(active.focused);
        CHECK(active.fireHeld);
        CHECK(active.aimHeld);
        CHECK(active.reloadHeld);
        CHECK(approxEq(active.zoomDelta, 1.5f, 1e-6));

        const auto unfocused = toFieldWeaponInput(snap, false, 1.5f);
        CHECK(!unfocused.focused);
        CHECK(!unfocused.fireHeld);
        CHECK(!unfocused.aimHeld);
        CHECK(!unfocused.reloadHeld);
        CHECK(approxEq(unfocused.zoomDelta, 0.0f, 1e-6));

        snap.released = true;
        const auto releasedFocused = toFieldWeaponInput(snap, true, 1.5f);
        CHECK(!releasedFocused.focused);
        CHECK(!releasedFocused.fireHeld);
        CHECK(!releasedFocused.aimHeld);
        CHECK(!releasedFocused.reloadHeld);
        CHECK(approxEq(releasedFocused.zoomDelta, 0.0f, 1e-6));
    }

    // 2. Multi-step single-consumption zoomDelta and released gating across PauseMenu at 144Hz & 240Hz.
    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    auto makeSession = [](const char* id) {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = id;
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_1";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        return pp::FieldSession(sCfg);
    };

    auto runAtRefresh = [&](int refreshHz) {
        AppShell shell;
        DisplayConfig disp = shell.display();
        disp.refreshHz = refreshHz;
        shell.setDisplay(disp);

        CHECK(shell.router().selectContract(ContractSelection{"zoom_gate", "Zoom Gate", "flat.z"}) ==
              TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        (void)shell.router().consumeInputRelease();
        shell.clock().reset();

        pp::GroundWalkState walkState{};
        pp::FieldSession session = makeSession("zoom_gate");
        CHECK(session.isValid());

        const double fixedDt = shell.clock().config().fixedStepSeconds;
        const double multiStepDt = fixedDt * 3.0 + 1e-5; // forces 3 fixed steps in a single render frame

        // Step a single-step zoom frame first to measure expected 1x zoomDelta effect on aimZoomTarget.
        RawFrameInput aimIn{};
        aimIn.focused = true;
        aimIn.setMouse(AppMouseBtn::Right, true);

        const float zoomBefore = session.weaponState().aimZoomTarget;
        const auto singleRes = advanceAppShellWithFieldSession(
            shell, walkState, session, fixedDt + 1e-5, aimIn, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(singleRes.frame.stepsExecuted == 1);
        const float singleZoomDelta = session.weaponState().aimZoomTarget - zoomBefore;

        // Multi-step frame with the same zoomDelta must apply it at most once (not 3x).
        const float zoomBeforeMulti = session.weaponState().aimZoomTarget;
        const auto multiRes = advanceAppShellWithFieldSession(
            shell, walkState, session, multiStepDt, aimIn, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(multiRes.frame.stepsExecuted == 3);
        const float multiZoomDelta = session.weaponState().aimZoomTarget - zoomBeforeMulti;
        CHECK(approxEq(multiZoomDelta, singleZoomDelta, 1e-4));

        // Open PauseMenu while fire/aim/reload/zoomDelta are held -> released=true, no session step.
        const float zoomBeforePause = session.weaponState().aimZoomTarget;
        RawFrameInput pauseIn{};
        pauseIn.focused = true;
        pauseIn.setKey(AppKey::Escape, true);
        pauseIn.setMouse(AppMouseBtn::Left, true);
        pauseIn.setMouse(AppMouseBtn::Right, true);
        pauseIn.setKey(AppKey::R, true);
        const auto pausedRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / static_cast<double>(refreshHz), pauseIn, flatSampler,
            pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(shell.router().state() == AppState::PauseMenu);
        CHECK(pausedRes.frame.inputReleased);
        CHECK(pausedRes.frame.stepsExecuted == 0);
        CHECK(!pausedRes.steppedSessionThisFrame);
        CHECK(approxEq(session.weaponState().aimZoomTarget, zoomBeforePause, 1e-6));

        // While paused, held trigger + zoomDelta remain frozen.
        RawFrameInput heldIn{};
        heldIn.focused = true;
        heldIn.setMouse(AppMouseBtn::Left, true);
        heldIn.setMouse(AppMouseBtn::Right, true);
        heldIn.setKey(AppKey::R, true);
        const auto stillPaused = advanceAppShellWithFieldSession(
            shell, walkState, session, multiStepDt, heldIn, flatSampler,
            pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(stillPaused.frame.stepsExecuted == 0);
        CHECK(!stillPaused.steppedSessionThisFrame);
        CHECK(approxEq(session.weaponState().aimZoomTarget, zoomBeforePause, 1e-6));

        // Close PauseMenu (Escape rising edge after clearing key).
        RawFrameInput clearEsc{};
        clearEsc.focused = true;
        (void)advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / static_cast<double>(refreshHz), clearEsc, flatSampler);
        RawFrameInput resumeIn{};
        resumeIn.focused = true;
        resumeIn.setKey(AppKey::Escape, true);
        const auto resumed = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / static_cast<double>(refreshHz), resumeIn, flatSampler);
        CHECK(shell.router().state() == AppState::LiveHunt);
        CHECK(resumed.frame.stepsExecuted <= 1);
        (void)shell.router().consumeInputRelease();

        // Resume multi-step frame with zoomDelta=1.0 -> again applied at most once.
        const float zoomBeforeResume = session.weaponState().aimZoomTarget;
        const auto postResumeMulti = advanceAppShellWithFieldSession(
            shell, walkState, session, multiStepDt, aimIn, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(postResumeMulti.frame.stepsExecuted == 3);
        CHECK(approxEq(session.weaponState().aimZoomTarget - zoomBeforeResume, singleZoomDelta, 1e-4));
    };

    runAtRefresh(144);
    runAtRefresh(240);
}

void testAudioCueLoadFailedCatalogVsFinalizeBoundedRing3() {
    using namespace pp::app;

    auto runFailureStage = [](LoadStage failStage, const std::string& reason) {
        ShellSessionDriver driver;
        driver.setAutoBeginLoadOnEnter(true);
        ContractCatalogEntry entry{};
        entry.selection.contractId = "cue_fail_stage";
        entry.selection.title = "Cue Fail Stage";
        entry.selection.zoneFile = "ZoneFail.zon";
        driver.controller().setCatalog({entry});
        CHECK(driver.controller().selectCatalogContractByIndex(0));

        ShellAudioCueTracker tracker;
        tracker.setMaxHistory(3);
        tracker.reset(driver);
        CHECK(tracker.maxHistory() == 3);

        // Start hunt from ContractBriefing -> Loading (auto-begins ZoneGeometry).
        ShellSessionStepReport startStep{};
        CHECK(driver.activateMenuItemId("start_hunt"));
        startStep.controller.activatedItemId = "start_hunt";
        startStep.controller.stateAfter = driver.controller().shell().router().state();
        CHECK(startStep.controller.stateAfter == AppState::Loading);
        CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
        tracker.collectAndRecord(driver, startStep);

        // Advance to target failStage.
        while (driver.loader().stage() != failStage) {
            CHECK(driver.advanceLoadStage());
            ShellSessionStepReport stageStep{};
            stageStep.controller.stateAfter = driver.controller().shell().router().state();
            tracker.collectAndRecord(driver, stageStep);
        }
        CHECK(driver.loader().stage() == failStage);

        // Fail at failStage -> transitions back to ContractBriefing.
        CHECK(driver.failLoad(reason));
        CHECK(driver.loader().stage() == LoadStage::Failed);
        CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
        ShellSessionStepReport failStep{};
        failStep.controller.stateAfter = AppState::ContractBriefing;
        failStep.loadStatus = driver.loader().status();
        const auto failCues = tracker.collectAndRecord(driver, failStep);
        bool sawEnterBriefing = false;
        bool sawLoadFailed = false;
        for (const auto& ev : failCues) {
            if (ev.id == ShellAudioCueId::StateEnterBriefing) sawEnterBriefing = true;
            if (ev.id == ShellAudioCueId::LoadFailed && ev.detail == reason) sawLoadFailed = true;
        }
        CHECK(sawEnterBriefing);
        CHECK(sawLoadFailed);
        CHECK(tracker.history().size() <= 3);
        CHECK(tracker.history().back().id == ShellAudioCueId::LoadFailed);
        CHECK(tracker.history().back().detail == reason);

        // Retry start_hunt -> Loading -> advance all stages -> LoadCompleted (LiveHunt).
        CHECK(driver.activateMenuItemId("start_hunt"));
        CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
        ShellSessionStepReport retryStep{};
        retryStep.controller.activatedItemId = "start_hunt";
        retryStep.controller.stateAfter = AppState::Loading;
        tracker.collectAndRecord(driver, retryStep);

        for (int i = 0; i < 4; ++i) {
            CHECK(driver.advanceLoadStage());
            ShellSessionStepReport advStep{};
            advStep.controller.stateAfter = driver.controller().shell().router().state();
            advStep.loadStatus = driver.loader().status();
            tracker.collectAndRecord(driver, advStep);
        }

        CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
        CHECK(driver.loader().stage() == LoadStage::Completed);
        CHECK(tracker.history().size() == 3);
        CHECK(tracker.history()[0].id == ShellAudioCueId::LoadStageAdvanced);
        CHECK(tracker.history()[0].detail == "Finalize");
        CHECK(tracker.history()[1].id == ShellAudioCueId::StateEnterLiveHunt);
        CHECK(tracker.history()[2].id == ShellAudioCueId::LoadCompleted);
    };

    runFailureStage(LoadStage::CatalogAssets, "missing catalog asset");
    runFailureStage(LoadStage::Finalize, "finalize check failed");
}

void testWin32DisplayExactResTieBreakMixedBppAndExtremeDpiClamp() {
    using namespace pp::app;

    // 1. Mixed 16/24/32 bpp and 60/120/144/240 Hz duplicates with an invalid <16 bpp mode.
    const std::vector<DisplayModeDesc> rawModes = {
        {1920, 1080, 60, 8},    // rejected (<16 bpp)
        {1920, 1080, 60, 16},
        {1920, 1080, 60, 24},
        {1920, 1080, 60, 32},
        {1920, 1080, 120, 16},
        {1920, 1080, 120, 32},
        {1920, 1080, 144, 24},
        {1920, 1080, 144, 32},
        {1920, 1080, 240, 16},
        {1920, 1080, 240, 32},
        {2560, 1440, 144, 32},
    };

    // dedupeDisplayModes drops <16 bpp and keeps highest bpp per (w, h, refreshHz).
    const std::vector<DisplayModeDesc> deduped = dedupeDisplayModes(rawModes);
    CHECK(deduped.size() == 5);
    CHECK(deduped[0] == (DisplayModeDesc{1920, 1080, 60, 32}));
    CHECK(deduped[1] == (DisplayModeDesc{1920, 1080, 120, 32}));
    CHECK(deduped[2] == (DisplayModeDesc{1920, 1080, 144, 32}));
    CHECK(deduped[3] == (DisplayModeDesc{1920, 1080, 240, 32}));
    CHECK(deduped[4] == (DisplayModeDesc{2560, 1440, 144, 32}));

    // Exact-resolution tie-breaking on raw list:
    // - Target 1920x1080 @ 132Hz (equidistant from 120Hz and 144Hz) picks HIGHER Hz (144Hz) and HIGHEST bpp (32).
    DisplayModeDesc best{};
    CHECK(chooseClosestDisplayMode(rawModes, 1920, 1080, 132, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 144, 32}));

    // - Target 1920x1080 @ 192Hz (equidistant from 144Hz and 240Hz) picks 240Hz @ 32bpp.
    CHECK(chooseClosestDisplayMode(rawModes, 1920, 1080, 192, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 240, 32}));

    // - Target 1920x1080 @ 60Hz picks 60Hz @ 32bpp (ignoring 8bpp, 16bpp, 24bpp).
    CHECK(chooseClosestDisplayMode(rawModes, 1920, 1080, 60, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 60, 32}));

    // 2. WM_DPICHANGED extreme clamping via Win32WindowPump + dpiScaleFactor + scalePxForDpi.
    Win32WindowPump pump;
    const auto pumpDpi = [&](std::uint16_t dx, std::uint16_t dy) {
        const std::uintptr_t wp = (static_cast<std::uintptr_t>(dy) << 16) | dx;
        return pump.dispatchMessage(win32_window_msg::kDpiChanged, wp, 0);
    };

    const auto rZero = pumpDpi(0, 0);
    CHECK(rZero.handled && rZero.dpiChanged && rZero.dpiX == 0 && rZero.dpiY == 0);
    CHECK(approxEq(dpiScaleFactor(rZero.dpiX), 1.0f, 1e-6f));
    CHECK(scalePxForDpi(100, rZero.dpiX) == 100);

    const auto rLow = pumpDpi(24, 24);
    CHECK(rLow.handled && rLow.dpiChanged && rLow.dpiX == 24);
    CHECK(approxEq(dpiScaleFactor(rLow.dpiX), 0.5f, 1e-6f));
    CHECK(scalePxForDpi(100, rLow.dpiX) == 50);

    const auto rHigh = pumpDpi(960, 960);
    CHECK(rHigh.handled && rHigh.dpiChanged && rHigh.dpiX == 960);
    CHECK(approxEq(dpiScaleFactor(rHigh.dpiX), 4.0f, 1e-6f));
    CHECK(scalePxForDpi(100, rHigh.dpiX) == 400);
}

void testShellSessionDriverHoverWrapAndRestartClearsDirtySettings() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hover_wrap_restart";
    entry.selection.title = "Hover Wrap Restart";
    entry.selection.zoneFile = "ZoneHover.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    // Return to MainMenu and verify disabled-item wrap-around + hover override.
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    auto& nav = driver.controller().menu();
    CHECK(nav.itemCount() >= 3);
    CHECK(nav.setItemEnabled(1, false)); // Disable middle "settings" item
    CHECK(nav.selectIndex(0));
    CHECK(nav.moveNext());
    CHECK(nav.selectedIndex() == 2); // Skips disabled index 1
    CHECK(nav.moveNext());
    CHECK(nav.selectedIndex() == 0); // Wraps forward 2 -> 0
    CHECK(nav.movePrev());
    CHECK(nav.selectedIndex() == 2); // Wraps backward 0 -> 2

    // Hovering disabled item 1 is ignored; hovering enabled item 2 overrides focus.
    MenuNavInput hoverDisabled{};
    hoverDisabled.hoveredIndex = 1;
    (void)nav.step(hoverDisabled);
    CHECK(nav.selectedIndex() == 2);
    CHECK(nav.selectIndex(0));
    MenuNavInput hoverEnabled{};
    hoverEnabled.hoveredIndex = 2;
    const auto hoverRes = nav.step(hoverEnabled);
    CHECK(hoverRes.selectionChanged && hoverRes.action == MenuAction::HoverSelect);
    CHECK(nav.selectedIndex() == 2);

    // Restore item 1, enter LiveHunt -> PauseMenu, test hover focus override + dirty settings + restartHunt().
    CHECK(nav.setItemEnabled(1, true));
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    // PauseMenu disabled-item wrap-around + hover override via advanceFrame.
    auto& pnav = driver.controller().menu();
    CHECK(pnav.itemCount() >= 3);
    CHECK(pnav.setItemEnabled(1, false));
    CHECK(pnav.selectIndex(0));
    CHECK(pnav.moveNext());
    CHECK(pnav.selectedIndex() == 2);
    RawFrameInput focused{};
    focused.focused = true;
    (void)driver.advanceFrame(1.0 / 60.0, focused, noopStep, 1.0f, 1.0f, 0, false);
    CHECK(pnav.selectedIndex() == 0);

    // Open settings overlay in PauseMenu and dirty working copy.
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());
    const float committedFov = driver.controller().shell().display().verticalFovDegrees;
    driver.settingsModel().setVerticalFovDegrees(committedFov + 12.0f);
    CHECK(driver.settingsModel().isDirty());

    // restartHunt() must close settings overlay, clear dirty edits, and enter Loading cleanly.
    CHECK(driver.restartHunt("Restarting after dirty pause settings"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, committedFov, 1e-5f));
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(driver.loader().isActive());
}

void testHudWeaponSlotsAllUnboundAndConflictingAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_slots_unbound_conflict";
    entry.selection.title = "HUD Slots Unbound Conflict";
    entry.selection.zoneFile = "ZoneHud.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    // 1. Unbind all weapon slots 1..6 across keyboard, mouse, and gamepad.
    auto& bindings = driver.controller().shell().controls().bindings();
    constexpr AppAction kSlotActions[6] = {
        AppAction::Slot1, AppAction::Slot2, AppAction::Slot3,
        AppAction::Slot4, AppAction::Slot5, AppAction::Slot6,
    };
    auto allBindings = bindings.all();
    for (AppAction act : kSlotActions) {
        allBindings[static_cast<std::size_t>(act)] =
            ActionBinding{act, AppKey::None, AppKey::None, AppMouseBtn::None, AppPadBtn::None};
    }
    bindings.setAll(allBindings);

    const auto kbUnboundView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto padUnboundView = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(kbUnboundView.weaponSlotHints.size() == 6);
    CHECK(padUnboundView.weaponSlotHints.size() == 6);
    for (int i = 0; i < 6; ++i) {
        const std::string expected = "[Unbound] " + std::to_string(i + 1);
        CHECK(kbUnboundView.weaponSlotHints[static_cast<std::size_t>(i)].preferredLabel == "Unbound");
        CHECK(padUnboundView.weaponSlotHints[static_cast<std::size_t>(i)].preferredLabel == "Unbound");
        CHECK(kbUnboundView.weaponSlotBarText.find(expected) != std::string::npos);
        CHECK(padUnboundView.weaponSlotBarText.find(expected) != std::string::npos);
    }

    // 2. Rebind all weapon slots to conflicting key/pad values via setAll.
    for (AppAction act : kSlotActions) {
        allBindings[static_cast<std::size_t>(act)] =
            ActionBinding{act, AppKey::Digit1, AppKey::None, AppMouseBtn::None, AppPadBtn::South};
    }
    bindings.setAll(allBindings);

    const auto kbConflictView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto padConflictView = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    for (int i = 0; i < 6; ++i) {
        const std::string slotLabel = std::to_string(i + 1);
        CHECK(kbConflictView.weaponSlotBarText.find("[1] " + slotLabel) != std::string::npos);
        CHECK(padConflictView.weaponSlotBarText.find("[A] " + slotLabel) != std::string::npos);
    }

    // 3. PauseMenu settings footer with distinct Pause/Cancel bindings across devices.
    allBindings[static_cast<std::size_t>(AppAction::Pause)] =
        ActionBinding{AppAction::Pause, AppKey::Escape, AppKey::None, AppMouseBtn::None, AppPadBtn::Start};
    allBindings[static_cast<std::size_t>(AppAction::Cancel)] =
        ActionBinding{AppAction::Cancel, AppKey::M, AppKey::None, AppMouseBtn::None, AppPadBtn::East};
    bindings.setAll(allBindings);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(78.0f);
    CHECK(driver.settingsModel().isDirty());

    const auto kbPauseView = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(kbPauseView.hasActivePause && kbPauseView.settingsOpen && kbPauseView.settingsDirty);
    CHECK(kbPauseView.pauseToggleSuppressed);
    CHECK(kbPauseView.pauseSettingsFooterText.find("[M] Close") != std::string::npos);
    CHECK(kbPauseView.pauseSettingsFooterText.find("[Esc] Pause (Suppressed)") != std::string::npos);
    CHECK(kbPauseView.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);

    const auto padPauseView = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(padPauseView.pauseToggleSuppressed);
    CHECK(padPauseView.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(padPauseView.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(padPauseView.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
}

void testSettingsRebindConflictClearingPauseCancelConfirmAndIniRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);

    // Baseline default: Confirm=Enter/South, Cancel=Escape/East, Pause=Escape/Start.
    // 1. Rebind Confirm primaryKey -> Escape: conflicts with Pause & Cancel (PrimaryKey).
    const auto rConfirmKey = model.rebindKeyWithReport(AppAction::Confirm, AppKey::Escape, false);
    CHECK(rConfirmKey.ok && rConfirmKey.hadConflict());
    CHECK(rConfirmKey.conflicts.size() == 2);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Confirm)].primaryKey == AppKey::Escape);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey == AppKey::None);

    // 2. Rebind Pause primaryKey -> Enter, then Confirm primaryKey -> Enter to clear Pause.
    const auto rPauseKey = model.rebindKeyWithReport(AppAction::Pause, AppKey::Enter, false);
    CHECK(rPauseKey.ok && !rPauseKey.hadConflict());
    const auto rConfirmEnter = model.rebindKeyWithReport(AppAction::Confirm, AppKey::Enter, false);
    CHECK(rConfirmEnter.ok && rConfirmEnter.hadConflict());
    CHECK(rConfirmEnter.conflicts.size() == 1);
    CHECK(rConfirmEnter.conflicts[0].action == AppAction::Pause);
    CHECK(rConfirmEnter.conflicts[0].slot == SettingsRebindSlot::PrimaryKey);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::None);

    // 3. Rebind Cancel pad -> Start: conflicts with Pause (Pad), clearing Pause's pad binding.
    const auto rCancelPad = model.rebindPadWithReport(AppAction::Cancel, AppPadBtn::Start);
    CHECK(rCancelPad.ok && rCancelPad.hadConflict());
    CHECK(rCancelPad.conflicts.size() == 1);
    CHECK(rCancelPad.conflicts[0].action == AppAction::Pause);
    CHECK(rCancelPad.conflicts[0].slot == SettingsRebindSlot::Pad);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Cancel)].pad == AppPadBtn::Start);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Pause)].pad == AppPadBtn::None);

    // 4. Rebind Pause primaryKey -> M: conflicts with ToggleRadar (PrimaryKey), preserving its secondary Tab.
    const auto rPauseM = model.rebindKeyWithReport(AppAction::Pause, AppKey::M, false);
    CHECK(rPauseM.ok && rPauseM.hadConflict());
    CHECK(rPauseM.conflicts.size() == 1);
    CHECK(rPauseM.conflicts[0].action == AppAction::ToggleRadar);
    CHECK(rPauseM.conflicts[0].slot == SettingsRebindSlot::PrimaryKey);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::ToggleRadar)].primaryKey == AppKey::None);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::ToggleRadar)].secondaryKey == AppKey::Tab);
    CHECK(model.isDirty());
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    // 5. Full INI round-trip preserves all 23 bindings, display, and sensitivity verbatim.
    const AppSettings captured = captureSettings(shell);
    const std::string ini = serializeAppSettings(captured);
    AppSettings parsed{};
    const auto parseRes = parseAppSettings(ini, parsed);
    CHECK(parseRes.ok && parseRes.malformedLines == 0 && parseRes.ignoredKeys == 0);
    CHECK(appSettingsEquals(captured, parsed));

    AppShell restored;
    applySettings(restored, parsed);
    CHECK(appSettingsEquals(captured, captureSettings(restored)));
    CHECK(restored.controls().bindings().get(AppAction::Pause).primaryKey == AppKey::M);
    CHECK(restored.controls().bindings().get(AppAction::Pause).pad == AppPadBtn::None);
    CHECK(restored.controls().bindings().get(AppAction::Cancel).pad == AppPadBtn::Start);
    CHECK(restored.controls().bindings().get(AppAction::Confirm).primaryKey == AppKey::Enter);
}

void testFieldSessionBridgeAlphaMonotonicityAndRefreshTransitions() {
    using namespace pp::app;

    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    AppShell shell;
    DisplayConfig disp = shell.display();
    disp.refreshHz = 60;
    shell.setDisplay(disp);
    CHECK(!shell.display().isHighRefresh());

    ContractSelection contract{};
    contract.contractId = "alpha_mono_hz";
    contract.title = "Alpha Monotonicity Hz";
    contract.zoneFile = "ZoneAlpha.zon";
    CHECK(shell.router().selectContract(contract) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().state() == AppState::LiveHunt);
    (void)shell.router().consumeInputRelease();
    shell.clock().reset();

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "alpha_mono_hz";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 100;
    sCfg.mission.objectives.push_back(obj);
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());
    pp::GroundWalkState walkState{};

    RawFrameInput input{};
    input.focused = true;
    input.setKey(AppKey::W, true);

    // 1. 60 Hz sub-step accumulation: alpha strictly increases inside [0, 1) and wraps on step.
    double prevAlpha = -1.0;
    for (int i = 0; i < 3; ++i) {
        const auto res = advanceAppShellWithFieldSession(
            shell, walkState, session, 0.004, input, flatSampler);
        CHECK(res.frame.stepsExecuted == 0);
        CHECK(!res.walkedThisFrame && !res.steppedSessionThisFrame);
        CHECK(res.frame.interpolationAlpha >= 0.0 && res.frame.interpolationAlpha < 1.0);
        CHECK(res.frame.interpolationAlpha > prevAlpha);
        prevAlpha = res.frame.interpolationAlpha;
    }
    const auto stepRes60 = advanceAppShellWithFieldSession(
        shell, walkState, session, 0.005, input, flatSampler);
    CHECK(stepRes60.frame.stepsExecuted == 1);
    CHECK(stepRes60.walkedThisFrame && stepRes60.steppedSessionThisFrame);
    CHECK(stepRes60.frame.interpolationAlpha >= 0.0 &&
          stepRes60.frame.interpolationAlpha < prevAlpha);

    // 2. Dynamic refresh transition 60 -> 144 Hz: sub-step alpha stays monotonic in [0, 1).
    disp.refreshHz = 144;
    shell.setDisplay(disp);
    CHECK(shell.display().refreshHz == 144 && shell.display().isHighRefresh());
    const double dt144 = 1.0 / 144.0;
    prevAlpha = shell.clock().accumulatorSeconds() / shell.clock().config().fixedStepSeconds;
    bool sawStep144 = false;
    for (int i = 0; i < 4; ++i) {
        const auto res = advanceAppShellWithFieldSession(
            shell, walkState, session, dt144, input, flatSampler);
        CHECK(res.frame.interpolationAlpha >= 0.0 && res.frame.interpolationAlpha < 1.0);
        if (res.frame.stepsExecuted == 0) {
            CHECK(res.frame.interpolationAlpha > prevAlpha);
        } else {
            sawStep144 = true;
        }
        prevAlpha = res.frame.interpolationAlpha;
    }
    CHECK(sawStep144);

    // 3. Dynamic refresh transition 144 -> 240 Hz: sub-step alpha stays monotonic in [0, 1).
    disp.refreshHz = 240;
    shell.setDisplay(disp);
    CHECK(shell.display().refreshHz == 240 && shell.display().isHighRefresh());
    const double dt240 = 1.0 / 240.0;
    const auto sub1 = advanceAppShellWithFieldSession(
        shell, walkState, session, dt240, input, flatSampler);
    CHECK(sub1.frame.interpolationAlpha >= 0.0 && sub1.frame.interpolationAlpha < 1.0);
    if (shell.clock().accumulatorSeconds() <= 0.0) {
        (void)advanceAppShellWithFieldSession(
            shell, walkState, session, dt240, input, flatSampler);
    }
    CHECK(shell.clock().accumulatorSeconds() > 0.0);

    // 4. PauseMenu clears clock residual and suppresses sim stepping.
    RawFrameInput pauseIn{};
    pauseIn.focused = true;
    pauseIn.setKey(AppKey::Escape, true);
    const auto pausedRes = advanceAppShellWithFieldSession(
        shell, walkState, session, dt240, pauseIn, flatSampler);
    CHECK(pausedRes.frame.state == AppState::PauseMenu);
    CHECK(pausedRes.frame.stepsExecuted == 0);
    CHECK(!pausedRes.walkedThisFrame && !pausedRes.steppedSessionThisFrame);
    CHECK(shell.clock().accumulatorSeconds() == 0.0);
    CHECK(pausedRes.frame.interpolationAlpha == 0.0);

    // 5. Resume followed by focus-loss also keeps residual cleared and steps zero.
    CHECK(shell.router().resume() == TransitionResult::Ok);
    RawFrameInput blurIn{};
    blurIn.focused = false;
    const auto blurRes = advanceAppShellWithFieldSession(
        shell, walkState, session, 0.025, blurIn, flatSampler);
    CHECK(blurRes.frame.stepsExecuted == 0);
    CHECK(!blurRes.walkedThisFrame && !blurRes.steppedSessionThisFrame);
    CHECK(shell.clock().accumulatorSeconds() == 0.0);
    CHECK(blurRes.frame.interpolationAlpha == 0.0);
}

void testWin32WheelDirectionFlipsCaptureChangedAndKillFocusState() {
    using namespace pp::app;

    Win32WindowPump pump;
    auto& acc = pump.accumulator();

    // 1. Focus window and establish held keys, mouse button, and cursor delta.
    CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0, 0).handled);
    CHECK(pump.isFocused());
    CHECK(pump.dispatchMessage(win32_msg::kKeyDown, 'W', 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kKeyDown, 0xA0u, 0).handled); // VK_LSHIFT
    CHECK(pump.dispatchMessage(win32_msg::kLButtonDown, 0, 0).handled);

    const std::intptr_t pos0 = (static_cast<std::intptr_t>(200) << 16) | 100;
    const std::intptr_t pos1 = (static_cast<std::intptr_t>(180) << 16) | 125;
    CHECK(pump.dispatchMessage(win32_msg::kMouseMove, 0, pos0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kMouseMove, 0, pos1).handled);

    // 2. High-DPI WM_MOUSEWHEEL accumulation across direction flips.
    const auto sendWheel = [&](std::int16_t delta) {
        const std::uintptr_t wp =
            (static_cast<std::uintptr_t>(static_cast<std::uint16_t>(delta)) << 16);
        CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, wp, 0).handled);
    };

    sendWheel(60);
    CHECK(acc.wheelDeltaRemainder() == 60);
    // Reversing direction resets residual before adding the new notch.
    sendWheel(-40);
    CHECK(acc.wheelDeltaRemainder() == -40);
    // Completing a full negative notch triggers WheelDown with zero remainder.
    sendWheel(-80);
    CHECK(acc.wheelDeltaRemainder() == 0);
    // Reversing to +180 triggers WheelUp and preserves +60 remainder.
    sendWheel(180);
    CHECK(acc.wheelDeltaRemainder() == 60);

    // 3. WM_CAPTURECHANGED clears pointer/wheel state and cursor anchor while
    //    preserving window focus and unrelated held keyboard keys.
    CHECK(pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0).handled);
    CHECK(pump.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);

    const RawFrameInput afterCapture = pump.consumeFrameInput();
    CHECK(afterCapture.focused);
    CHECK(afterCapture.hasKey(AppKey::W));
    CHECK(afterCapture.hasKey(AppKey::LeftShift));
    CHECK(afterCapture.mouseMask == 0);
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Left));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::WheelUp));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::WheelDown));
    CHECK(approxEq(afterCapture.mouseDeltaX, 0.0f, 1e-6f));
    CHECK(approxEq(afterCapture.mouseDeltaY, 0.0f, 1e-6f));

    // Anchor reset verified: first WM_MOUSEMOVE after WM_CAPTURECHANGED yields zero delta.
    const std::intptr_t pos2 = (static_cast<std::intptr_t>(300) << 16) | 400;
    CHECK(pump.dispatchMessage(win32_msg::kMouseMove, 0, pos2).handled);
    const RawFrameInput afterFirstMove = pump.consumeFrameInput();
    CHECK(approxEq(afterFirstMove.mouseDeltaX, 0.0f, 1e-6f));
    CHECK(approxEq(afterFirstMove.mouseDeltaY, 0.0f, 1e-6f));

    // 4. WM_KILLFOCUS clears focus, held keys, mouse buttons, deltas, and wheel remainder.
    CHECK(pump.dispatchMessage(win32_msg::kRButtonDown, 0, 0).handled);
    sendWheel(60);
    CHECK(acc.wheelDeltaRemainder() == 60);
    CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0, 0).handled);
    CHECK(!pump.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);

    const RawFrameInput afterKill = pump.consumeFrameInput();
    CHECK(!afterKill.focused);
    CHECK(afterKill.keyMask == 0);
    CHECK(afterKill.mouseMask == 0);
    CHECK(approxEq(afterKill.mouseDeltaX, 0.0f, 1e-6f));
    CHECK(approxEq(afterKill.mouseDeltaY, 0.0f, 1e-6f));
}

void testCliErrorCasesPreserveIniDisplayAndFpsCapVsValidOverrides() {
    using namespace pp::app;

    // Seed non-default baseline display & fpsCap matching a persisted INI file.
    AppSettings iniSettings{};
    iniSettings.display.width = 1600;
    iniSettings.display.height = 900;
    iniSettings.display.refreshHz = 120;
    iniSettings.display.mode = DisplayMode::Windowed;
    iniSettings.display.vsync = true;
    iniSettings.display.verticalFovDegrees = 72.0f;
    const DisplayConfig baseDisplay = iniSettings.display;
    const int baseFpsCap = 120;

    // 1. parseShellCliArgs error cases must fail cleanly and leave display/fpsCap unmutated.
    const char* badWidth[] = {"app_shell", "--width", "100"};
    const char* badRefresh[] = {"app_shell", "--refresh", "1000"};
    const char* badFovNan[] = {"app_shell", "--fov", "nan"};
    const char* badPreset[] = {"app_shell", "--preset", "ultra_turbo"};
    const char* missingMode[] = {"app_shell", "--mode"};
    const char* unknownFlag[] = {"app_shell", "--bogus-flag", "1"};

    const struct {
        int argc;
        const char* const* argv;
    } errorCases[] = {
        {3, badWidth},
        {3, badRefresh},
        {3, badFovNan},
        {3, badPreset},
        {2, missingMode},
        {3, unknownFlag},
    };

    for (const auto& tc : errorCases) {
        const ShellCliArgs args = parseShellCliArgs(tc.argc, tc.argv);
        CHECK(!args.ok);
        CHECK(!args.error.empty());

        DisplayConfig disp = baseDisplay;
        int fpsCap = baseFpsCap;
        applyCliOverrides(args, disp, fpsCap);
        CHECK(disp.width == baseDisplay.width);
        CHECK(disp.height == baseDisplay.height);
        CHECK(disp.refreshHz == baseDisplay.refreshHz);
        CHECK(disp.mode == baseDisplay.mode);
        CHECK(disp.vsync == baseDisplay.vsync);
        CHECK(approxEq(disp.verticalFovDegrees, baseDisplay.verticalFovDegrees, 1e-5f));
        CHECK(fpsCap == baseFpsCap);
    }

    // 2. Valid --preset, --refresh, --fov, and --fps-cap override INI values via initializeShellHost.
    const std::filesystem::path tmpIni =
        std::filesystem::temp_directory_path() / "pp_app_shell_cli_override_test.ini";
    CHECK(saveAppSettingsFile(tmpIni.string(), iniSettings));
    const std::string iniStr = tmpIni.string();

    const char* validArgv[] = {
        "app_shell",
        "--settings", iniStr.c_str(),
        "--preset", "high_refresh_competitive",
        "--refresh", "240",
        "--fov", "88.5",
        "--fps-cap", "240",
        "--headless",
    };
    ShellHostSession host{};
    const auto res = initializeShellHost(host, 11, validArgv);
    CHECK(res.ok);
    CHECK(!res.exitEarly);
    CHECK(res.loadedSettings);
    const DisplayConfig& actual = host.controller.shell().display();
    CHECK(actual.refreshHz == 240);
    CHECK(approxEq(actual.verticalFovDegrees, 88.5f, 1e-4f));
    CHECK(!actual.vsync);
    CHECK(host.frameLimiter.config().targetFps == 240);
    CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
    CHECK(res.startupSummary.find("240Hz") != std::string::npos);
    CHECK(res.startupSummary.find("fpsCap=240") != std::string::npos);

    std::error_code ec;
    std::filesystem::remove(tmpIni, ec);
}

void testAudioCueSettingsAppliedVsRevertedMainMenuAndPauseBoundedRing() {
    using namespace pp::app;

    auto noopStep = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_settings_ring";
    entry.selection.title = "Cue Settings Ring";
    entry.selection.zoneFile = "ZoneCue.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);

    const auto pumpStep = [&]() {
        const auto step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noopStep);
        return tracker.collectAndRecord(driver, step);
    };

    // 1. MainMenu: open settings, dirty edit, revert (explicit cue), close.
    CHECK(driver.openSettings());
    (void)pumpStep();
    driver.settingsModel().setVerticalFovDegrees(78.0f);
    CHECK(driver.settingsModel().isDirty());
    driver.revertSettings();
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsRevertedCue(
        driver.controller().shell().router().state(), "MainMenu revert")});
    driver.controller().closeSettings();
    CHECK(!driver.controller().isSettingsOpen());
    (void)pumpStep();
    CHECK(tracker.history().size() == 3);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(tracker.history()[1].id == ShellAudioCueId::SettingsReverted);
    CHECK(tracker.history()[2].id == ShellAudioCueId::SettingsClosed);

    // 2. MainMenu: reopen settings, edit FOV, apply (explicit cue), close -> ring capped at 4.
    CHECK(driver.openSettings());
    (void)pumpStep();
    driver.settingsModel().setVerticalFovDegrees(82.0f);
    CHECK(driver.applySettings());
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsAppliedCue(
        driver.controller().shell().router().state(), "MainMenu apply")});
    driver.controller().closeSettings();
    CHECK(!driver.controller().isSettingsOpen());
    (void)pumpStep();
    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsClosed);
    CHECK(tracker.history()[1].id == ShellAudioCueId::SettingsOpened);
    CHECK(tracker.history()[2].id == ShellAudioCueId::SettingsApplied);
    CHECK(tracker.history()[3].id == ShellAudioCueId::SettingsClosed);

    // 3. PauseMenu: enter LiveHunt -> PauseMenu, open settings, revert then apply, close.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
    (void)pumpStep();

    CHECK(driver.openSettings());
    (void)pumpStep();
    driver.settingsModel().setMouseSensitivity(0.25f, 0.25f);
    CHECK(driver.settingsModel().isDirty());
    driver.revertSettings();
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsRevertedCue(
        AppState::PauseMenu, "PauseMenu revert")});
    driver.settingsModel().setMouseSensitivity(0.18f, 0.18f);
    CHECK(driver.applySettings());
    tracker.recordHistory({ShellAudioCueTracker::makeSettingsAppliedCue(
        AppState::PauseMenu, "PauseMenu apply")});
    driver.controller().closeSettings();
    CHECK(!driver.controller().isSettingsOpen());
    (void)pumpStep();

    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(tracker.history()[1].id == ShellAudioCueId::SettingsReverted);
    CHECK(tracker.history()[2].id == ShellAudioCueId::SettingsApplied);
    CHECK(tracker.history()[3].id == ShellAudioCueId::SettingsClosed);
    CHECK(formatShellAudioCueHistory(tracker.history(), false) ==
          "SettingsOpened -> SettingsReverted -> SettingsApplied -> SettingsClosed");
}

void testWin32RawMouseFlagsDisplayDpiLiveHuntAndCloseShutdown() {
    using namespace pp::app;

    // 1. computeRawMouseFlags combinations.
    RawMouseRegistrationOptions allOpts{};
    allOpts.disableLegacyMouseMessages = true;
    allOpts.captureMouse = true;
    allOpts.inputSink = true;
    CHECK(computeRawMouseFlags(false, allOpts) == win32_raw_input::kFlagRemove);
    CHECK(computeRawMouseFlags(false) == win32_raw_input::kFlagRemove);
    CHECK(computeRawMouseFlags(true) == 0u);
    CHECK(computeRawMouseFlags(true, allOpts) ==
          (win32_raw_input::kFlagNoLegacy |
           win32_raw_input::kFlagCaptureMouse |
           win32_raw_input::kFlagInputSink));

    RawMouseRegistrationOptions sinkOnly{};
    sinkOnly.inputSink = true;
    CHECK(computeRawMouseFlags(true, sinkOnly) == win32_raw_input::kFlagInputSink);

    RawMouseRegistrationOptions legacyCapture{};
    legacyCapture.disableLegacyMouseMessages = true;
    legacyCapture.captureMouse = true;
    CHECK(computeRawMouseFlags(true, legacyCapture) ==
          (win32_raw_input::kFlagNoLegacy | win32_raw_input::kFlagCaptureMouse));

    // 2. WM_DISPLAYCHANGE + WM_DPICHANGED diagnostics during active LiveHunt.
    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width", "1280", "--height", "720", "--refresh", "144", "--no-vsync", "--headless"};
    const auto startup = host.startup(9, argv);
    CHECK(startup.ok);
    CHECK(!startup.exitEarly);

    ContractSelection contract{};
    contract.contractId = "win32_live_diag";
    contract.title = "Live Hunt Diagnostics";
    contract.zoneFile = "ZoneDiag.zon";
    auto& router = host.driver().controller().shell().router();
    CHECK(router.selectContract(contract) == TransitionResult::Ok);
    CHECK(router.startLoad() == TransitionResult::Ok);
    CHECK(router.completeLoad() == TransitionResult::Ok);
    host.driver().controller().syncAfterExternalTransition();
    CHECK(router.state() == AppState::LiveHunt);

    const std::intptr_t displayLParam =
        static_cast<std::intptr_t>((1440u << 16) | 2560u);
    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange, 32u, displayLParam);
    CHECK(dispRes.displayChanged);
    CHECK(dispRes.width == 2560);
    CHECK(dispRes.height == 1440);

    const std::uintptr_t dpiWParam =
        (static_cast<std::uintptr_t>(144u) << 16) | static_cast<std::uintptr_t>(144u);
    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged, dpiWParam, 0);
    CHECK(dpiRes.dpiChanged);
    CHECK(dpiRes.dpiX == 144);
    CHECK(dpiRes.dpiY == 144);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-4f));

    auto noopStep = [](double, const FrameInputSnapshot&) {};
    const auto report = host.stepFrame(1.0 / 144.0, 0.004, noopStep);
    CHECK(report.displayChanged);
    CHECK(report.displayChangeWidth == 2560);
    CHECK(report.displayChangeHeight == 1440);
    CHECK(report.dpiChanged);
    CHECK(report.prevDpi == kWin32DefaultDpi);
    CHECK(report.dpiX == 144);
    CHECK(report.dpiY == 144);
    CHECK(!report.shouldQuit);

    const std::string diag = host.formatFrameDiagnostics(report);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
    CHECK(diag.find("LiveHunt") != std::string::npos);

    // 3. Clean WM_CLOSE / WM_DESTROY shutdown summary reporting.
    const auto closeRes = host.dispatchWindowMessage(win32_window_msg::kClose, 0, 0);
    CHECK(closeRes.closeRequested);
    CHECK(host.shouldQuit());
    CHECK(router.isExiting());

    const auto destroyRes = host.dispatchWindowMessage(win32_window_msg::kDestroy, 0, 0);
    CHECK(destroyRes.destroyReceived);
    CHECK(host.shouldQuit());

    CHECK(host.shutdown(false));
    const std::string shutdownSummary = host.lastShutdownSummary();
    CHECK(shutdownSummary.find("shutdown settings=skipped") != std::string::npos);
    CHECK(shutdownSummary.find("LiveHunt=0/1") != std::string::npos);
    CHECK(shutdownSummary.find("res=1280x720@144Hz") != std::string::npos);
}

void testContractCatalogFiltersAndCardFormattingEdgeCases() {
    using namespace pp::app;

    // 1. Species mask decoding including unknown high bits.
    CHECK(std::string(speciesNameFromMask(0)) == "");
    CHECK(std::string(speciesNameFromMask(512)) == "");
    CHECK(decodeOtherDinosMask(0).empty());
    const std::int32_t mixedMask =
        dino_species_mask::kUtahraptor |
        dino_species_mask::kTriceratops |
        dino_species_mask::kTRex |
        1024; // unknown bit ignored
    const auto decoded = decodeOtherDinosMask(mixedMask);
    CHECK(decoded.size() == 3);
    CHECK(decoded[0] == "Utahraptor");
    CHECK(decoded[1] == "Triceratops");
    CHECK(decoded[2] == "TRex");
    CHECK(joinSpeciesList(decoded) == "Utahraptor, Triceratops, TRex");
    CHECK(joinSpeciesList({}) == "None");

    // 2. filterContractsBySpecies & filterTrophyHunts.
    std::vector<ContractCatalogEntry> catalog;

    ContractCatalogEntry c1{};
    c1.selection.contractId = "c_raptor";
    c1.selection.title = "Raptor Sweep";
    c1.selection.zoneFile = "z1.zon";
    c1.trigger1 = "Utahraptor 500 male 0 2 0 0 0 0 0 1 0";
    c1.hasParsedTrigger1 = parseMissionTrigger1(c1.trigger1, c1.parsedTrigger1);
    CHECK(c1.hasParsedTrigger1);
    catalog.push_back(c1);

    ContractCatalogEntry c2{};
    c2.selection.contractId = "c_trex_trophy";
    c2.selection.title = "Apex Trophy";
    c2.selection.zoneFile = "z2.zon";
    c2.isTrophyHunt = true;
    c2.trigger1 = "TRex 5000 male 0 1 " + std::to_string(mixedMask) + " 600 0 0 0 2 9000";
    c2.hasParsedTrigger1 = parseMissionTrigger1(c2.trigger1, c2.parsedTrigger1);
    CHECK(c2.hasParsedTrigger1);
    catalog.push_back(c2);

    ContractCatalogEntry c3{};
    c3.selection.contractId = "c_no_trigger";
    c3.selection.title = "Empty Objective Contract";
    c3.selection.zoneFile = "z3.zon";
    c3.hasParsedTrigger1 = false;
    catalog.push_back(c3);

    CHECK(filterContractsBySpecies(catalog, "").empty());
    CHECK(filterContractsBySpecies(catalog, "Stegosaurus").empty());
    const auto raptors = filterContractsBySpecies(catalog, "utahraptor");
    CHECK(raptors.size() == 1);
    CHECK(raptors[0]->selection.contractId == "c_raptor");

    const auto trophies = filterTrophyHunts(catalog);
    CHECK(trophies.size() == 1);
    CHECK(trophies[0]->selection.contractId == "c_trex_trophy");

    // 3. BriefingCard edge cases: zero/negative time limit, empty other species, no trigger data.
    CHECK(formatBriefingTimeLimit(0) == "Unlimited");
    CHECK(formatBriefingTimeLimit(-30) == "Unlimited");
    CHECK(formatBriefingTimeLimit(125) == "2:05");

    const BriefingCard zeroLimitCard = buildBriefingCard(c1);
    CHECK(zeroLimitCard.valid());
    CHECK(zeroLimitCard.otherSpecies.empty());
    const std::string zeroLimitText = formatBriefingCardText(zeroLimitCard);
    CHECK(zeroLimitText.find("Limit: Unlimited") != std::string::npos);
    CHECK(zeroLimitText.find("Other Wildlife: None") != std::string::npos);

    const BriefingCard noTriggerCard = buildBriefingCard(c3);
    CHECK(noTriggerCard.valid());
    CHECK(!noTriggerCard.hasTriggerData);
    const std::string noTriggerText = formatBriefingCardText(noTriggerCard);
    CHECK(noTriggerText.find("Target:") == std::string::npos);
    CHECK(noTriggerText.find("Contract: Empty Objective Contract (c_no_trigger)") != std::string::npos);

    // 4. TrophyCard edge cases: empty objectives, unnamed mission, non-finite/negative elapsed time.
    CHECK(formatElapsedTime(0.0) == "0:00");
    CHECK(formatElapsedTime(-15.0) == "0:00");
    CHECK(formatElapsedTime(std::numeric_limits<double>::quiet_NaN()) == "0:00");
    CHECK(formatElapsedTime(std::numeric_limits<double>::infinity()) == "0:00");
    CHECK(formatElapsedTime(185.9) == "3:05");

    pp::HuntSummary emptySummary{};
    emptySummary.status = pp::MissionStatus::Succeeded;
    emptySummary.elapsedSeconds = std::numeric_limits<double>::quiet_NaN();
    emptySummary.hasTimeLimit = false;
    emptySummary.timeLimitSeconds = 0.0;
    const TrophyCard emptyCard = buildTrophyCard(emptySummary);
    CHECK(emptyCard.succeeded());
    CHECK(emptyCard.objectives.empty());
    CHECK(emptyCard.speciesLines.empty());
    const std::string emptyCardText = formatTrophyCardText(emptyCard);
    CHECK(emptyCardText.find("Mission: (Unnamed)") != std::string::npos);
    CHECK(emptyCardText.find("Time: 0:00") != std::string::npos);
    CHECK(emptyCardText.find("Objectives: 0/0 required, 0/0 optional") != std::string::npos);
    CHECK(emptyCardText.find("Heaviest Target:") == std::string::npos);
}

void testFrameLimiterHybridBoundariesAndDisplayNonFiniteSanitization() {
    using namespace pp::app;

    // 1. FrameLimiter hybrid sleep/spin boundaries across 60/120/144/240/360 Hz.
    const int rates[] = {60, 120, 144, 240, 360};
    constexpr double kSpinGuard = 0.0015;
    for (int hz : rates) {
        FrameLimiterConfig cfg{};
        cfg.targetFps = hz;
        cfg.vsyncEnabled = false;
        cfg.spinGuardSeconds = kSpinGuard;
        FrameLimiter limiter(cfg);
        CHECK(limiter.isActive());

        const double budget = 1.0 / static_cast<double>(hz);
        CHECK(approxEq(limiter.targetFrameSeconds(), budget, 1e-12));

        // Sleep + spin branch (remaining > spinGuard).
        const double fastElapsed = budget * 0.25;
        const auto dSleep = limiter.evaluate(fastElapsed);
        CHECK(dSleep.active);
        CHECK(!dSleep.overBudget);
        CHECK(approxEq(dSleep.remainingSeconds, budget - fastElapsed, 1e-12));
        CHECK(approxEq(dSleep.sleepSeconds, (budget - fastElapsed) - kSpinGuard, 1e-12));
        CHECK(approxEq(dSleep.spinSeconds, kSpinGuard, 1e-12));

        // Exact spinGuard boundary -> spin only, no sleep.
        const double exactBoundaryElapsed = budget - kSpinGuard;
        const auto dBoundary = limiter.evaluate(exactBoundaryElapsed);
        CHECK(dBoundary.active);
        CHECK(!dBoundary.overBudget);
        CHECK(approxEq(dBoundary.sleepSeconds, 0.0, 1e-12));
        CHECK(approxEq(dBoundary.spinSeconds, kSpinGuard, 1e-12));

        // Spin-only branch (0 < remaining < spinGuard).
        const double tightElapsed = budget - 0.0005;
        const auto dSpin = limiter.evaluate(tightElapsed);
        CHECK(dSpin.active);
        CHECK(!dSpin.overBudget);
        CHECK(approxEq(dSpin.sleepSeconds, 0.0, 1e-12));
        CHECK(approxEq(dSpin.spinSeconds, 0.0005, 1e-12));

        // Exact budget & over-budget.
        const auto dExact = limiter.evaluate(budget);
        CHECK(dExact.active);
        CHECK(dExact.overBudget);
        CHECK(approxEq(dExact.remainingSeconds, 0.0, 1e-12));

        const auto dOver = limiter.evaluate(budget + 0.002);
        CHECK(dOver.active);
        CHECK(dOver.overBudget);

        // Non-finite / negative elapsed treated as 0.
        const auto dNan = limiter.evaluate(std::numeric_limits<double>::quiet_NaN());
        CHECK(dNan.active);
        CHECK(!dNan.overBudget);
        CHECK(approxEq(dNan.elapsedSeconds, 0.0, 1e-12));
        CHECK(approxEq(dNan.remainingSeconds, budget, 1e-12));
    }

    // Config clamping and vsync-on deactivation.
    FrameLimiter clamped(FrameLimiterConfig{5000, false, 0.5});
    CHECK(clamped.config().targetFps == 1000);
    CHECK(approxEq(clamped.config().spinGuardSeconds, 0.02, 1e-12));
    clamped.setConfig(FrameLimiterConfig{-10, true, std::numeric_limits<double>::quiet_NaN()});
    CHECK(clamped.config().targetFps == 0);
    CHECK(approxEq(clamped.config().spinGuardSeconds, 0.0, 1e-12));
    CHECK(!clamped.isActive());
    CHECK(!clamped.evaluate(0.001).active);

    // 2. DisplayConfig sanitization under non-finite and extreme inputs.
    const float nanF = std::numeric_limits<float>::quiet_NaN();
    const float infF = std::numeric_limits<float>::infinity();

    DisplayConfig bad{};
    bad.width = 100;
    bad.height = 99999;
    bad.refreshHz = 10;
    bad.verticalFovDegrees = nanF;
    bad.nearClip = nanF;
    bad.farClip = infF;
    bad.aspectOverride = nanF;
    DisplayConfig sanitized = sanitizeDisplayConfig(bad);
    CHECK(sanitized.width == 320);
    CHECK(sanitized.height == 16384);
    CHECK(sanitized.refreshHz == 24);
    CHECK(approxEq(sanitized.verticalFovDegrees, 20.0f, 1e-4f));
    CHECK(approxEq(sanitized.nearClip, 0.01f, 1e-5f));
    CHECK(approxEq(sanitized.farClip, sanitized.nearClip + 100.0f, 1e-4f));
    CHECK(approxEq(sanitized.aspectOverride, 0.0f, 1e-5f));

    DisplayConfig infAspect{};
    infAspect.aspectOverride = infF;
    infAspect.nearClip = -5.0f;
    infAspect.farClip = 0.5f;
    sanitized = sanitizeDisplayConfig(infAspect);
    CHECK(approxEq(sanitized.aspectOverride, 0.0f, 1e-5f));
    CHECK(approxEq(sanitized.nearClip, 0.01f, 1e-5f));
    CHECK(approxEq(sanitized.farClip, sanitized.nearClip + 100.0f, 1e-4f));

    DisplayConfig negInfAspect{};
    negInfAspect.aspectOverride = -infF;
    CHECK(approxEq(sanitizeDisplayConfig(negInfAspect).aspectOverride, 0.0f, 1e-5f));

    DisplayConfig clampedAspectLow{};
    clampedAspectLow.aspectOverride = 0.1f;
    CHECK(approxEq(sanitizeDisplayConfig(clampedAspectLow).aspectOverride, 0.5f, 1e-5f));

    DisplayConfig clampedAspectHigh{};
    clampedAspectHigh.aspectOverride = 12.0f;
    CHECK(approxEq(sanitizeDisplayConfig(clampedAspectHigh).aspectOverride, 6.0f, 1e-5f));
}

void testWin32DisplayFallbackOrderAndMixedRefreshBppRejection() {
    using namespace pp::app;

    // 1. computeWindowRect fallback order:
    //    Windowed: monitorWorkArea -> monitorBounds -> {0, 0, w, h}
    //    Borderless/Exclusive: monitorBounds -> monitorWorkArea -> {0, 0, w, h}
    const RectPx invalidRect{100, 100, 100, 200};
    const RectPx validWork{40, 20, 1960, 1060};   // 1920x1040
    const RectPx validBounds{0, 0, 1920, 1080};   // 1920x1080

    DisplayConfig winCfg{};
    winCfg.mode = DisplayMode::Windowed;
    winCfg.width = 1280;
    winCfg.height = 720;

    const RectPx rWork = computeWindowRect(winCfg, validWork, validBounds);
    CHECK(rWork.left == 40 + (1920 - 1280) / 2);
    CHECK(rWork.top == 20 + (1040 - 720) / 2);
    CHECK(rWork.width() == 1280);
    CHECK(rWork.height() == 720);

    const RectPx rBoundsFallback = computeWindowRect(winCfg, invalidRect, validBounds);
    CHECK(rBoundsFallback.left == (1920 - 1280) / 2);
    CHECK(rBoundsFallback.top == (1080 - 720) / 2);
    CHECK(rBoundsFallback.width() == 1280);
    CHECK(rBoundsFallback.height() == 720);

    const RectPx rZeroFallback = computeWindowRect(winCfg, invalidRect, invalidRect);
    CHECK(rZeroFallback.left == 0);
    CHECK(rZeroFallback.top == 0);
    CHECK(rZeroFallback.right == 1280);
    CHECK(rZeroFallback.bottom == 720);

    for (DisplayMode fullMode : {DisplayMode::BorderlessFullscreen, DisplayMode::ExclusiveFullscreen}) {
        DisplayConfig fullCfg = winCfg;
        fullCfg.mode = fullMode;

        const RectPx fBounds = computeWindowRect(fullCfg, validWork, validBounds);
        CHECK(fBounds.left == validBounds.left && fBounds.top == validBounds.top);
        CHECK(fBounds.right == validBounds.right && fBounds.bottom == validBounds.bottom);

        const RectPx fWork = computeWindowRect(fullCfg, validWork, invalidRect);
        CHECK(fWork.left == validWork.left && fWork.top == validWork.top);
        CHECK(fWork.right == validWork.right && fWork.bottom == validWork.bottom);

        const RectPx fZero = computeWindowRect(fullCfg, invalidRect, invalidRect);
        CHECK(fZero.left == 0 && fZero.top == 0);
        CHECK(fZero.right == 1280 && fZero.bottom == 720);
    }

    // 2. dedupeDisplayModes & chooseClosestDisplayMode reject <16 bpp under mixed refresh descriptors.
    std::vector<DisplayModeDesc> rawModes = {
        {1920, 1080, 144, 8},   // rejected (<16 bpp)
        {1920, 1080, 144, 15},  // rejected (<16 bpp)
        {1920, 1080, 144, 16},  // valid, lower bpp
        {1920, 1080, 144, 32},  // valid, wins dedupe
        {1920, 1080, 60, 24},
        {1920, 1080, 240, 32},
        {1280, 720, 0, 32},     // rejected (0 Hz)
        {0, 720, 60, 32},       // rejected (0 width)
        {1280, 0, 60, 32},      // rejected (0 height)
        {1280, 720, 120, 32},
        {1280, 720, 120, 16},
    };
    const auto deduped = dedupeDisplayModes(rawModes);
    CHECK(deduped.size() == 4u);
    CHECK(deduped[0] == (DisplayModeDesc{1280, 720, 120, 32}));
    CHECK(deduped[1] == (DisplayModeDesc{1920, 1080, 60, 24}));
    CHECK(deduped[2] == (DisplayModeDesc{1920, 1080, 144, 32}));
    CHECK(deduped[3] == (DisplayModeDesc{1920, 1080, 240, 32}));

    // All <16 bpp returns false.
    DisplayModeDesc best{};
    const std::vector<DisplayModeDesc> lowBppOnly = {
        {1920, 1080, 60, 8},
        {1920, 1080, 144, 15},
    };
    CHECK(!chooseClosestDisplayMode(lowBppOnly, 1920, 1080, 144, best));

    // Exact resolution beats closer refresh on different resolution; higher Hz breaks equal refresh distance.
    CHECK(chooseClosestDisplayMode(rawModes, 1920, 1080, 192, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 240, 32}));
    CHECK(chooseClosestDisplayMode(deduped, 1920, 1080, 120, best));
    CHECK(best == (DisplayModeDesc{1920, 1080, 144, 32}));

    // 3. Win32WindowPump WM_SIZE minimize -> WM_DISPLAYCHANGE -> restore behavior.
    Win32WindowPump pump;
    auto packSize = [](std::uint16_t w, std::uint16_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>((static_cast<std::uint32_t>(h) << 16) | w);
    };
    const auto minRes = pump.dispatchMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);
    const auto dispRes = pump.dispatchMessage(
        win32_window_msg::kDisplayChange, 32, packSize(2560, 1440));
    CHECK(dispRes.handled && dispRes.displayChanged);
    CHECK(dispRes.width == 2560 && dispRes.height == 1440);
    const auto restoreRes = pump.dispatchMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1920, 1080));
    CHECK(restoreRes.handled && restoreRes.sizeChanged && !restoreRes.minimized);
    CHECK(restoreRes.width == 1920 && restoreRes.height == 1080);
}

void testMenuNavDisabledWrapBlurAndPauseCancelRebindSuppression() {
    using namespace pp::app;

    // 1. Disabled-item skipping on wrap-around in both directions.
    MenuNavigator nav({
        {"a", "A", false},
        {"b", "B", true},
        {"c", "C", false},
        {"d", "D", false},
        {"e", "E", true},
        {"f", "F", false},
    });
    CHECK(nav.selectedIndex() == 1);
    CHECK(nav.moveNext());
    CHECK(nav.selectedIndex() == 4);
    CHECK(nav.moveNext()); // wraps past f, a to b
    CHECK(nav.selectedIndex() == 1);
    CHECK(nav.movePrev()); // wraps past a, f to e
    CHECK(nav.selectedIndex() == 4);
    CHECK(nav.movePrev()); // skips d, c to b
    CHECK(nav.selectedIndex() == 1);

    // Disabling current item auto-advances to next enabled; disabling all clears selection.
    CHECK(nav.setItemEnabled(1, false));
    CHECK(nav.selectedIndex() == 4);
    CHECK(nav.setItemEnabled(4, false));
    CHECK(nav.selectedIndex() == -1);
    CHECK(!nav.moveNext());
    CHECK(!nav.movePrev());

    // 2. MenuNavEdgeTracker rising-edge confirm/cancel resets on blur.
    ActionBindingTable binds;
    MenuNavEdgeTracker tracker;
    RawFrameInput held{};
    held.focused = true;
    held.setKey(AppKey::Enter, true);
    held.setKey(AppKey::Escape, true);
    MenuNavInput first = tracker.sample(held, binds);
    CHECK(first.confirmPressed);
    CHECK(first.cancelPressed);

    // Held while focused -> no repeat edges.
    MenuNavInput second = tracker.sample(held, binds);
    CHECK(!second.confirmPressed);
    CHECK(!second.cancelPressed);

    // Blur clears edge state -> refocus emits fresh rising edges.
    RawFrameInput blurred = held;
    blurred.focused = false;
    MenuNavInput duringBlur = tracker.sample(blurred, binds);
    CHECK(!duringBlur.confirmPressed);
    CHECK(!duringBlur.cancelPressed);

    MenuNavInput refocused = tracker.sample(held, binds);
    CHECK(refocused.confirmPressed);
    CHECK(refocused.cancelPressed);

    // 3. ShellController pauseToggleSuppressed across rebound Pause/Cancel keys.
    ShellController ctrl;
    ContractCatalogEntry c{};
    c.selection.contractId = "rebind_suppress";
    c.selection.title = "Rebind Suppress";
    c.selection.zoneFile = "test.zon";
    ctrl.setCatalog({c});
    CHECK(ctrl.selectCatalogContractByIndex(0));
    CHECK(ctrl.activateMenuItemId("start_hunt"));
    CHECK(ctrl.shell().router().completeLoad() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();

    // Default bindings share Escape between Pause and Cancel.
    CHECK(ctrl.pauseAndCancelShareBinding());
    CHECK(ctrl.shell().router().requestPause() == TransitionResult::Ok);
    ctrl.syncAfterExternalTransition();
    CHECK(ctrl.activateMenuItemId("settings"));
    CHECK(ctrl.isSettingsOpen());
    CHECK(ctrl.shouldSuppressPauseToggle());

    // Rebind Pause to F (distinct from Cancel=Escape).
    ctrl.shell().controls().bindings().bindKey(AppAction::Pause, AppKey::F, false);
    ctrl.shell().controls().bindings().bindKey(AppAction::Pause, AppKey::None, true);
    ctrl.shell().controls().bindings().bindPad(AppAction::Pause, AppPadBtn::Start);
    ctrl.shell().controls().bindings().bindPad(AppAction::Cancel, AppPadBtn::East);
    CHECK(!ctrl.pauseAndCancelShareBinding());

    auto noop = [](double, const FrameInputSnapshot&) {};
    RawFrameInput pauseOnly{};
    pauseOnly.focused = true;
    pauseOnly.setKey(AppKey::F, true);
    const auto repPause = ctrl.advanceFrame(1.0 / 60.0, pauseOnly, noop);
    CHECK(repPause.pauseToggleSuppressed);
    CHECK(!repPause.cancelled);
    CHECK(ctrl.isSettingsOpen());
    CHECK(ctrl.shell().router().state() == AppState::PauseMenu);

    // Distinct Cancel key (Escape) closes settings overlay without unpausing.
    RawFrameInput cancelOnly{};
    cancelOnly.focused = true;
    cancelOnly.setKey(AppKey::Escape, true);
    const auto repCancel = ctrl.advanceFrame(1.0 / 60.0, cancelOnly, noop);
    CHECK(repCancel.pauseToggleSuppressed);
    CHECK(repCancel.cancelled);
    CHECK(!ctrl.isSettingsOpen());
    CHECK(ctrl.shell().router().state() == AppState::PauseMenu);
    CHECK(!ctrl.shouldSuppressPauseToggle());
}

void testSettingsPresetsDiffParityAndIniRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model;
    model.syncFromShell(shell);
    CHECK(collectSettingsDiff(model).empty());
    CHECK(formatSettingsDiff(model).empty());
    CHECK(formatSettingsDiffCompact(model).empty());

    // 1. Preset switch diff parity across Default -> HighRefreshCompetitive -> ControllerCouch -> Default.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    const auto compEntries = collectSettingsDiff(model);
    CHECK(!compEntries.empty());
    const std::string compFull = formatSettingsDiff(model);
    const std::string compCompact = formatSettingsDiffCompact(model, 3);
    const std::string compZero = formatSettingsDiffCompact(model, 0);
    CHECK(compFull.find("display.refresh_hz") != std::string::npos);
    CHECK(compFull.find("display.vsync") != std::string::npos);
    CHECK(compFull.find("display.cl_fov") != std::string::npos);
    CHECK(compFull.find("input.game_autoreload") != std::string::npos);
    CHECK(compCompact.find("display.refresh_hz:") != std::string::npos);
    if (compEntries.size() > 3u) {
        CHECK(compCompact.find("(+" + std::to_string(compEntries.size() - 3u) + " more)") != std::string::npos);
    }
    CHECK(compZero == std::to_string(compEntries.size()) + " changes");
    CHECK(model.diffSummaryLine(3) == compCompact);

    // Commit HighRefreshCompetitive, then switch to ControllerCouch so autoReload diff is also exercised.
    CHECK(model.apply(shell));
    CHECK(collectSettingsDiff(model).empty());
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    const auto couchEntries = collectSettingsDiff(model);
    CHECK(!couchEntries.empty());
    const std::string couchFull = formatSettingsDiff(model);
    CHECK(couchFull.find("input.move_deadzone") != std::string::npos);
    CHECK(couchFull.find("input.look_deadzone") != std::string::npos);
    CHECK(couchFull.find("input.toggle_crouch") != std::string::npos);
    CHECK(couchFull.find("input.toggle_sprint") != std::string::npos);
    CHECK(couchFull.find("input.game_autoreload") != std::string::npos);

    // Apply ControllerCouch, then switch back to Default and confirm diff is non-empty and reverts cleanly.
    CHECK(model.apply(shell));
    CHECK(collectSettingsDiff(model).empty());
    applySettingsPreset(model, ShellSettingsPreset::Default);
    CHECK(!collectSettingsDiff(model).empty());
    model.revert();
    CHECK(collectSettingsDiff(model).empty());

    // 2. Full INI round-trip of game_autoreload, deadzones, and setClipPlanes.
    model.setAutoReload(false);
    model.setDeadzones(0.22f, 0.19f);
    model.setClipPlanes(0.25f, 8500.0f);
    CHECK(model.apply(shell));

    const AppSettings captured = captureSettings(shell);
    const std::string ini = serializeAppSettings(captured);
    CHECK(ini.find("game_autoreload=false") != std::string::npos);
    CHECK(ini.find("moveDeadzone=") != std::string::npos);
    CHECK(ini.find("lookDeadzone=") != std::string::npos);
    CHECK(ini.find("nearClip=") != std::string::npos);
    CHECK(ini.find("farClip=") != std::string::npos);

    AppSettings parsed{};
    const AppSettingsParseResult pr = parseAppSettings(ini, parsed);
    CHECK(pr.ok);
    CHECK(pr.malformedLines == 0);
    CHECK(!parsed.sensitivity.autoReload);
    CHECK(approxEq(parsed.sensitivity.moveDeadzone, 0.22f, 1e-4f));
    CHECK(approxEq(parsed.sensitivity.lookDeadzone, 0.19f, 1e-4f));
    CHECK(approxEq(parsed.display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(parsed.display.farClip, 8500.0f, 1e-2f));
}

void testCliFlagFormParityAndStartupSummaryPresetDisplay() {
    using namespace pp::app;

    // 1. --flag=value vs --flag value parity for --width/--height/--refresh/--mode/--fov/--fps-cap/--preset.
    {
        const char* modes[3] = {"windowed", "borderless", "fullscreen"};
        const DisplayMode expectedModes[3] = {
            DisplayMode::Windowed,
            DisplayMode::BorderlessFullscreen,
            DisplayMode::ExclusiveFullscreen,
        };

        for (int i = 0; i < 3; ++i) {
            const char* eqArgv[] = {
                "app_shell",
                "--width=1920",
                "--height=1080",
                "--refresh=144",
                i == 0 ? "--mode=windowed" : (i == 1 ? "--mode=borderless" : "--mode=fullscreen"),
                "--fov=72.5",
                "--fps-cap=120",
                "--preset=high_refresh_competitive",
                "--no-vsync",
            };
            const char* spArgv[] = {
                "app_shell",
                "--width", "1920",
                "--height", "1080",
                "--refresh", "144",
                "--mode", modes[i],
                "--fov", "72.5",
                "--fps-cap", "120",
                "--preset", "high_refresh_competitive",
                "--no-vsync",
            };

            const ShellCliArgs eqArgs = parseShellCliArgs(9, eqArgv);
            const ShellCliArgs spArgs = parseShellCliArgs(16, spArgv);
            CHECK(eqArgs.ok && spArgs.ok);
            CHECK(eqArgs.width == spArgs.width && *eqArgs.width == 1920);
            CHECK(eqArgs.height == spArgs.height && *eqArgs.height == 1080);
            CHECK(eqArgs.refreshHz == spArgs.refreshHz && *eqArgs.refreshHz == 144);
            CHECK(eqArgs.displayMode == spArgs.displayMode && *eqArgs.displayMode == expectedModes[i]);
            CHECK(eqArgs.fovDegrees.has_value() && spArgs.fovDegrees.has_value());
            CHECK(approxEq(*eqArgs.fovDegrees, *spArgs.fovDegrees, 1e-5f));
            CHECK(approxEq(*eqArgs.fovDegrees, 72.5f, 1e-5f));
            CHECK(eqArgs.fpsCap == spArgs.fpsCap && *eqArgs.fpsCap == 120);
            CHECK(eqArgs.preset == spArgs.preset && *eqArgs.preset == ShellSettingsPreset::HighRefreshCompetitive);
            CHECK(eqArgs.vsync == spArgs.vsync && *eqArgs.vsync == false);

            ShellHostSession eqSession;
            ShellHostSession spSession;
            const auto eqRes = initializeShellHost(eqSession, 9, eqArgv);
            const auto spRes = initializeShellHost(spSession, 16, spArgv);
            CHECK(eqRes.ok && !eqRes.exitEarly);
            CHECK(spRes.ok && !spRes.exitEarly);
            CHECK(eqRes.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
            CHECK(eqRes.effectivePresetName == "high_refresh_competitive");
            CHECK(eqRes.effectiveFpsCap == 120);
            CHECK(eqRes.startupSummary == spRes.startupSummary);

            const std::string expectedDisp = formatDisplaySummaryLine(eqSession.controller.shell().display());
            CHECK(eqRes.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
            CHECK(eqRes.startupSummary.find(expectedDisp) != std::string::npos);
            CHECK(eqRes.startupSummary.find("fpsCap=120") != std::string::npos);
        }
    }

    // 2. Default preset (no --preset flag) still reports preset=default and canonical display summary.
    {
        const char* argv[] = {"app_shell", "--width=1600", "--height=900", "--refresh=60", "--fov=60", "--fps-cap=0"};
        ShellHostSession session;
        const auto res = initializeShellHost(session, 6, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::Default);
        CHECK(res.effectivePresetName == "default");
        const std::string expectedDisp = formatDisplaySummaryLine(session.controller.shell().display());
        CHECK(res.startupSummary.find("preset=default") != std::string::npos);
        CHECK(res.startupSummary.find(expectedDisp) != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=0") != std::string::npos);
    }
}

void testHudWeaponSlotBarAndStatusLineAcrossDevicesAndRebinds() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_rebind_hunt";
    entry.selection.title = "HUD Rebind Hunt";
    entry.selection.zoneFile = "hud.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    // Rebind weapon slot 1 (KB=Q, Pad=North) and slot 2 (KB=None, Pad=West) and distinct Pause/Cancel (F/Escape, Start/East).
    auto& bindings = driver.controller().shell().controls().bindings();
    bindings.bindKey(AppAction::Slot1, AppKey::Q, false);
    bindings.bindKey(AppAction::Slot1, AppKey::None, true);
    bindings.bindPad(AppAction::Slot1, AppPadBtn::North);

    bindings.bindKey(AppAction::Slot2, AppKey::None, false);
    bindings.bindKey(AppAction::Slot2, AppKey::None, true);
    bindings.bindMouse(AppAction::Slot2, AppMouseBtn::None);
    bindings.bindPad(AppAction::Slot2, AppPadBtn::West);

    bindings.bindKey(AppAction::Pause, AppKey::F, false);
    bindings.bindKey(AppAction::Pause, AppKey::None, true);
    bindings.bindPad(AppAction::Pause, AppPadBtn::Start);

    bindings.bindKey(AppAction::Cancel, AppKey::Escape, false);
    bindings.bindKey(AppAction::Cancel, AppKey::None, true);
    bindings.bindPad(AppAction::Cancel, AppPadBtn::East);

    // 1. LiveHunt weapon slot prompt hints & bar across KeyboardMouse, Gamepad, and Auto.
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    const auto kbLive = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto padLive = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    const auto autoSlots = buildWeaponSlotPromptHints(bindings, PromptDeviceFamily::Auto);
    CHECK(kbLive.weaponSlotHints.size() == 6);
    CHECK(padLive.weaponSlotHints.size() == 6);
    CHECK(kbLive.weaponSlotHints[0].preferredLabel == "Q");
    CHECK(kbLive.weaponSlotHints[1].preferredLabel == "Unbound");
    CHECK(padLive.weaponSlotHints[0].preferredLabel == "Y");
    CHECK(padLive.weaponSlotHints[1].preferredLabel == "X");
    CHECK(autoSlots[0].preferredLabel == "Q");
    CHECK(autoSlots[1].preferredLabel == "X");
    CHECK(kbLive.weaponSlotBarText.find("[Q] 1") != std::string::npos);
    CHECK(kbLive.weaponSlotBarText.find("[Unbound] 2") != std::string::npos);
    CHECK(padLive.weaponSlotBarText.find("[Y] 1") != std::string::npos);
    CHECK(padLive.weaponSlotBarText.find("[X] 2") != std::string::npos);

    const std::string liveStatus = formatShellHudStatusLine(kbLive);
    CHECK(liveStatus.find("state=LiveHunt") != std::string::npos);
    CHECK(liveStatus.find("settings=closed/clean") != std::string::npos);
    CHECK(liveStatus.find(formatDisplaySummaryLine(kbLive.display)) != std::string::npos);

    // 2. PauseMenu + settings overlay open with distinct Pause/Cancel bindings, clean then dirty.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().activateMenuItemId("settings"));
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.controller().shouldSuppressPauseToggle());
    CHECK(!driver.controller().pauseAndCancelShareBinding());

    const auto kbPauseClean = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto padPauseClean = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(kbPauseClean.pauseToggleSuppressed);
    CHECK(kbPauseClean.promptBarText.find("[Esc] Close") != std::string::npos);
    CHECK(kbPauseClean.promptBarText.find("[F] Pause (Suppressed)") != std::string::npos);
    CHECK(padPauseClean.promptBarText.find("[B] Close") != std::string::npos);
    CHECK(padPauseClean.promptBarText.find("[Start] Pause (Suppressed)") != std::string::npos);
    CHECK(kbPauseClean.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

    const std::string cleanStatus = formatShellHudStatusLine(kbPauseClean);
    CHECK(cleanStatus.find("settings=open/clean") != std::string::npos);
    CHECK(cleanStatus.find("pending=[") == std::string::npos);

    // Dirty the working settings model.
    driver.settingsModel().syncFromShell(driver.controller().shell());
    driver.settingsModel().setVerticalFovDegrees(78.0f);
    CHECK(driver.settingsModel().isDirty());

    const auto kbPauseDirty = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const auto padPauseDirty = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(kbPauseDirty.settingsDirty);
    CHECK(!kbPauseDirty.settingsDiffSummary.empty());
    CHECK(kbPauseDirty.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);
    CHECK(padPauseDirty.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
    CHECK(padPauseDirty.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);

    const std::string dirtyStatus = formatShellHudStatusLine(kbPauseDirty);
    CHECK(dirtyStatus.find("settings=open/dirty") != std::string::npos);
    CHECK(dirtyStatus.find("pending=[") != std::string::npos);
    CHECK(dirtyStatus.find(formatDisplaySummaryLine(kbPauseDirty.display)) != std::string::npos);
}

void testLoadingCoordinatorGuardsAndAudioCueHistoryShrink() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};

    ContractCatalogEntry c{};
    c.selection.contractId = "load_guard_cues";
    c.selection.title = "Load Guard Cues";
    c.selection.zoneFile = "guard.zon";

    ShellSessionDriver driver;
    driver.controller().setCatalog({c});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(8);
    tracker.reset(driver);

    // 1. Failure rollback from CatalogAssets.
    CHECK(driver.activateMenuItemId("start_hunt"));
    const auto sLoad1 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sLoad1);
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);
    CHECK(driver.loader().advanceStage(driver.controller()));
    CHECK(driver.loader().stage() == LoadStage::CatalogAssets);
    const auto sStage1 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sStage1);
    CHECK(driver.failLoad("missing dino catalog"));
    const auto sFail1 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto fail1Cues = tracker.collectAndRecord(driver, sFail1);
    CHECK(fail1Cues.size() >= 2);
    CHECK(fail1Cues[0].id == ShellAudioCueId::StateEnterBriefing);
    CHECK(fail1Cues[1].id == ShellAudioCueId::LoadFailed);
    CHECK(fail1Cues[1].detail == "missing dino catalog");

    // 2. Failure rollback from SessionEntities.
    CHECK(driver.activateMenuItemId("start_hunt"));
    const auto sLoad2 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sLoad2);
    CHECK(driver.loader().advanceStage(driver.controller())); // CatalogAssets
    CHECK(driver.loader().advanceStage(driver.controller())); // SessionEntities
    CHECK(driver.loader().stage() == LoadStage::SessionEntities);
    CHECK(driver.failLoad("entity spawn error"));
    const auto sFail2 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto fail2Cues = tracker.collectAndRecord(driver, sFail2);
    CHECK(fail2Cues.size() >= 2);
    CHECK(fail2Cues[0].id == ShellAudioCueId::StateEnterBriefing);
    CHECK(fail2Cues[1].id == ShellAudioCueId::LoadFailed);
    CHECK(fail2Cues[1].detail == "entity spawn error");

    // 3. Full advanceStage progression + repeated completion guards.
    CHECK(driver.activateMenuItemId("start_hunt"));
    const auto sLoad3 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sLoad3);
    CHECK(driver.loader().advanceStage(driver.controller())); // CatalogAssets
    CHECK(driver.loader().advanceStage(driver.controller())); // SessionEntities
    CHECK(driver.loader().advanceStage(driver.controller())); // Finalize
    CHECK(driver.loader().stage() == LoadStage::Finalize);
    CHECK(driver.loader().advanceStage(driver.controller())); // Completed -> LiveHunt
    CHECK(driver.loader().stage() == LoadStage::Completed);
    CHECK(driver.loader().isCompleted());
    CHECK(!driver.loader().isActive());
    CHECK(approxEq(driver.loader().progress(), 1.0f, 1e-6f));

    // Repeated advanceStage/complete/fail after completion must all return false without changing state.
    CHECK(!driver.loader().advanceStage(driver.controller()));
    CHECK(!driver.loader().complete(driver.controller()));
    CHECK(!driver.loader().fail(driver.controller(), "late error"));
    CHECK(driver.loader().stage() == LoadStage::Completed);
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    const auto sDone = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto doneCues = tracker.collectAndRecord(driver, sDone);
    CHECK(doneCues.size() >= 2);
    CHECK(doneCues[0].id == ShellAudioCueId::StateEnterLiveHunt);
    CHECK(doneCues[1].id == ShellAudioCueId::LoadCompleted);

    // 4. Shrinking maxHistory preserves newest cues in order and keeps formatting stable.
    CHECK(tracker.history().size() == 8);
    const std::string newestName = shellAudioCueName(tracker.history().back().id);
    const std::vector<ShellAudioCueEvent> expectedLast3(
        tracker.history().end() - 3, tracker.history().end());

    tracker.setMaxHistory(3);
    CHECK(tracker.history().size() == 3);
    CHECK(formatShellAudioCueHistory(tracker.history()) == formatShellAudioCueHistory(expectedLast3));

    tracker.setMaxHistory(1);
    CHECK(tracker.history().size() == 1);
    CHECK(formatShellAudioCueHistory(tracker.history(), false) == newestName);

    tracker.setMaxHistory(0);
    CHECK(tracker.history().empty());
    CHECK(formatShellAudioCueHistory(tracker.history()).empty());
}

void testWin32ShutdownSummaryAfterDisplayChangeAndSizeBeforeClose() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};

    // Helper to pack WIDTH (low word) and HEIGHT (high word) into Win32 LPARAM.
    auto packSize = [](std::int32_t w, std::int32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uintptr_t>(w) & 0xFFFFu) |
            ((static_cast<std::uintptr_t>(h) & 0xFFFFu) << 16));
    };

    // 1. With a non-empty settingsPath: saved/failed/skipped combinations after
    //    WM_DISPLAYCHANGE + WM_SIZE arriving right before WM_CLOSE.
    {
        AppShellWin32Host host;
        const char* argv[] = {"app_shell", "--preset", "high_refresh_competitive", "--fps-cap", "60", "--settings", "H:/nonexistent_dir_xyz/app_shell_test.ini"};
        const auto start = host.startup(7, argv);
        CHECK(start.ok);
        CHECK(!host.hostSession().startup.settingsPath.empty());

        // Advance one paced frame so budget stats are non-empty.
        host.stepFrame(1.0 / 60.0, 0.004, noop);
        CHECK(host.budgetStats().pacedFrames == 1);

        // WM_DISPLAYCHANGE (2560x1440) + WM_SIZE (1920x1080) right before WM_CLOSE.
        host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32u, packSize(2560, 1440));
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1920, 1080));
        host.dispatchWindowMessage(win32_window_msg::kClose, 0u, 0);
        CHECK(host.shouldQuit());

        const auto closeRep = host.stepFrame(1.0 / 60.0, 0.003, noop);
        CHECK(closeRep.displayChanged);
        CHECK(closeRep.displayChangeWidth == 2560);
        CHECK(closeRep.displayChangeHeight == 1440);
        CHECK(closeRep.displayResized);
        CHECK(closeRep.clientWidth == 1920);
        CHECK(closeRep.clientHeight == 1080);
        CHECK(closeRep.shouldQuit);

        const std::string expectedDisp =
            formatDisplaySummaryLine(host.driver().controller().shell().display());
        CHECK(expectedDisp.find("res=1920x1080") != std::string::npos);

        const std::string savedLine = host.formatShutdownSummary(true, true);
        CHECK(savedLine.find("shutdown settings=saved ") == 0);
        CHECK(savedLine.find("budget=") != std::string::npos);
        CHECK(savedLine.find(expectedDisp) != std::string::npos);

        const std::string failedLine = host.formatShutdownSummary(false, true);
        CHECK(failedLine.find("shutdown settings=failed ") == 0);
        CHECK(failedLine.find(expectedDisp) != std::string::npos);

        const std::string skippedLine = host.formatShutdownSummary(true, false);
        CHECK(skippedLine.find("shutdown settings=skipped ") == 0);
        CHECK(skippedLine.find(expectedDisp) != std::string::npos);

        const std::string skippedFalseLine = host.formatShutdownSummary(false, false);
        CHECK(skippedFalseLine.find("shutdown settings=skipped ") == 0);
        CHECK(skippedFalseLine.find(expectedDisp) != std::string::npos);

        // Actual shutdown with persistSettings=false returns true and records skipped summary.
        CHECK(host.shutdown(false));
        CHECK(host.lastShutdownSummary().find("shutdown settings=skipped ") == 0);
        CHECK(host.lastShutdownSummary().find(expectedDisp) != std::string::npos);
    }

    // 2. With empty settingsPath: even savedSettings=true & persistRequested=true reports skipped.
    {
        AppShellWin32Host host;
        host.hostSession().startup.settingsPath.clear();
        host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32u, packSize(1600, 900));
        host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMaximized, packSize(1280, 720));
        host.dispatchWindowMessage(win32_window_msg::kClose, 0u, 0);
        CHECK(host.shouldQuit());

        const std::string line = host.formatShutdownSummary(true, true);
        CHECK(line.find("shutdown settings=skipped ") == 0);
        CHECK(line.find("budget=off ") != std::string::npos);
        CHECK(line.find(formatDisplaySummaryLine(host.driver().controller().shell().display())) != std::string::npos);
    }
}

void testZoneWalkBridgeMultiStepEdgesAndRefreshSwitchAlpha() {
    using namespace pp::app;

    auto makeZoneWalk = []() -> pp::ZoneWalkSession {
        std::vector<char> bytes;
        auto pushU8 = [&](std::uint8_t v) { bytes.push_back(static_cast<char>(v)); };
        auto pushU16 = [&](std::uint16_t v) {
            pushU8(static_cast<std::uint8_t>(v & 0xFFu));
            pushU8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        };
        auto pushU32 = [&](std::uint32_t v) {
            pushU16(static_cast<std::uint16_t>(v & 0xFFFFu));
            pushU16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
        };
        auto pushF32 = [&](float v) {
            std::uint32_t bits = 0u;
            std::memcpy(&bits, &v, sizeof(bits));
            pushU32(bits);
        };
        auto pushRaw = [&](const char* p, std::size_t n) { bytes.insert(bytes.end(), p, p + n); };
        auto pushZeros = [&](std::size_t n) { bytes.insert(bytes.end(), n, '\0'); };

        pushRaw("SMAP", 4u);
        pushU16(0x0202u);
        pushU32(1u); pushU32(1u);
        pushF32(16.0f); pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(14u); pushU32(0u);
        const char psName[] = "PlayerStart";
        pushU16(5u); pushU32(66u); pushU32(1u);
        pushU16(11u); pushRaw(psName, 11u);
        pushF32(50.0f); pushF32(50.0f); pushF32(5.0f);
        pushF32(0.0f); pushF32(0.0f); pushF32(0.0f);
        pushZeros(29u);
        pushU16(7u); pushU32(4u); pushU32(0u);
        pushU16(10u); pushU32(4u); pushU32(0u);
        pushU16(12u); pushU32(8u); pushU32(0u); pushU32(0u);
        pushU16(13u); pushU32(4u); pushU32(0u);
        pushU16(15u); pushU32(4u); pushU16(0u);
        pushU16(16u); pushU32(4u); pushU32(0u);
        pushU16(18u); pushU32(6u); pushU32(1u); pushU16(0u);
        pushU16(20u); pushU32(1u); pushU8(0u);
        pushU16(21u); pushU32(1u); pushU8(0u);
        pushU16(22u); pushU32(0u); pushU32(0u);
        pushU16(23u); pushU32(4u); pushU32(0u);
        pushU8(2u);

        pp::Reader reader(bytes);
        pp::ZoneMap map(reader);
        map.vertices = {
            {pp::Point{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{100.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
            {pp::Point{0.0f, 5.0f, 100.0f}, {0.0f, 0.0f, 0.0f}},
        };
        pp::ZoneMap::Triangle t0{};
        t0.code = 0x07u;
        t0.vertices = {0u, 2u, 1u};
        pp::ZoneMap::Triangle t1{};
        t1.code = 0x07u;
        t1.vertices = {0u, 3u, 2u};
        map.triangles = {t0, t1};

        pp::ZoneWalkSamplerOptions sOpts{};
        sOpts.boundaryMode = pp::ZoneWalkBoundaryMode::None;
        pp::ZoneWalkSampler sampler = pp::ZoneWalkSampler::build(map, sOpts);
        pp::ZonePlayerStartInfo start{};
        start.found = true;
        start.x = 50.0f;
        start.z = 50.0f;
        start.yawRadians = 0.0f;
        pp::ZoneWalkOptions wOpts{};
        wOpts.sampler = sOpts;
        wOpts.syncBoundsFromSampler = false;
        return pp::ZoneWalkSession(std::move(sampler), start, wOpts);
    };

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "bridge_60_240";
    sCfg.mission.missionName = "Bridge Refresh Switch";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_1";
    obj.targetCount = 1u;
    obj.reward = 100;
    sCfg.mission.objectives.push_back(obj);

    pp::ZoneWalkSession zoneWalk = makeZoneWalk();
    pp::FieldSession session(sCfg);
    CHECK(session.isValid());

    AppShell shell;
    DisplayConfig disp = shell.display();
    disp.refreshHz = 60;
    disp.vsync = false;
    shell.setDisplay(disp);
    shell.clock().reset();
    CHECK(shell.router().selectContract(ContractSelection{"bridge_60_240", "Bridge Refresh Switch", "flat.zon"}) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    // Step once in Loading to consume the startLoad() release edge.
    advanceAppShellWithZoneWalkSession(shell, zoneWalk, session, 1.0 / 60.0, RawFrameInput{});
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().state() == AppState::LiveHunt);

    // 1. Multi-step frame at 60Hz (dt = 0.05s => 3 fixed steps):
    //    lookYaw, reload, and zoomDelta must each be consumed only ONCE (not 3x).
    RawFrameInput input{};
    input.focused = true;
    input.mouseDeltaX = 100.0f;
    input.setKey(AppKey::R, true);
    const float yawBefore = zoneWalk.controller().state().yaw;
    const float zoomBefore = session.weaponState().effectiveZoom;

    const auto multi = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 0.05, input, false, false, 1.0f);
    CHECK(multi.walkedThisFrame);
    CHECK(multi.steppedSessionThisFrame);
    CHECK(multi.frame.stepsExecuted == 3);
    CHECK(multi.frame.interpolationAlpha >= 0.0 && multi.frame.interpolationAlpha < 1.0);

    // Compare yaw delta against a single-step reference with identical mouseDeltaX.
    const float multiYawDelta = zoneWalk.controller().state().yaw - yawBefore;
    CHECK(std::fabs(multiYawDelta) > 1e-5f);

    pp::ZoneWalkSession refWalk = makeZoneWalk();
    pp::FieldSession refSession(sCfg);
    AppShell refShell;
    refShell.setDisplay(disp);
    refShell.clock().reset();
    CHECK(refShell.router().selectContract(ContractSelection{"bridge_60_240", "Bridge Refresh Switch", "flat.zon"}) == TransitionResult::Ok);
    CHECK(refShell.router().startLoad() == TransitionResult::Ok);
    advanceAppShellWithZoneWalkSession(refShell, refWalk, refSession, 1.0 / 60.0, RawFrameInput{});
    CHECK(refShell.router().completeLoad() == TransitionResult::Ok);
    const float refYawBefore = refWalk.controller().state().yaw;
    const auto single = advanceAppShellWithZoneWalkSession(
        refShell, refWalk, refSession, 1.0 / 60.0, input, false, false, 1.0f);
    CHECK(single.frame.stepsExecuted == 1);
    const float singleYawDelta = refWalk.controller().state().yaw - refYawBefore;
    CHECK(approxEq(multiYawDelta, singleYawDelta, 1e-4f));

    // Zoom step should advance by exactly one step (not 3x).
    CHECK(approxEq(session.weaponState().effectiveZoom, refSession.weaponState().effectiveZoom, 1e-4f));
    CHECK(session.weaponState().effectiveZoom >= zoomBefore);

    // 2. Switch display from 60Hz -> 240Hz and inject extreme dt spike (10.0s).
    disp.refreshHz = 240;
    shell.setDisplay(disp);
    const auto spike = advanceAppShellWithZoneWalkSession(
        shell, zoneWalk, session, 10.0, RawFrameInput{}, false, false, 0.0f);
    CHECK(spike.frame.droppedTime);
    CHECK(spike.frame.stepsExecuted <= shell.clock().config().maxStepsPerFrame);
    CHECK(spike.frame.interpolationAlpha >= 0.0 && spike.frame.interpolationAlpha < 1.0);

    // Run 8 steady 240Hz frames and verify alpha remains strictly bounded in [0, 1).
    for (int i = 0; i < 8; ++i) {
        const auto f = advanceAppShellWithZoneWalkSession(
            shell, zoneWalk, session, 1.0 / 240.0, RawFrameInput{}, false, false, 0.0f);
        CHECK(f.frame.interpolationAlpha >= 0.0 && f.frame.interpolationAlpha < 1.0);
    }
}

void testCatalogFiltersAndCardFormattingWithEmptyOptionalFields() {
    using namespace pp::app;

    // 1. Combined filterContractsBySpecies + filterTrophyHunts edge cases.
    ContractCatalogEntry trophyRaptor{};
    trophyRaptor.selection.contractId = "t_raptor";
    trophyRaptor.selection.title = "Apex Raptor";
    trophyRaptor.selection.zoneFile = "jungle.zon";
    trophyRaptor.isTrophyHunt = true;
    trophyRaptor.hasParsedTrigger1 = true;
    trophyRaptor.parsedTrigger1.species = "Utahraptor";
    trophyRaptor.parsedTrigger1.pay = 0;
    trophyRaptor.parsedTrigger1.timeSeconds = 0;
    trophyRaptor.parsedTrigger1.otherDinosMask = 0;

    ContractCatalogEntry stdRaptor{};
    stdRaptor.selection.contractId = "s_raptor";
    stdRaptor.selection.title = "Pack Control";
    stdRaptor.selection.zoneFile = "plains.zon";
    stdRaptor.isTrophyHunt = false;
    stdRaptor.hasParsedTrigger1 = true;
    stdRaptor.parsedTrigger1.species = "utahraptor";

    ContractCatalogEntry trophyNoTrigger{};
    trophyNoTrigger.selection.contractId = "t_notrig";
    trophyNoTrigger.selection.title = "";
    trophyNoTrigger.selection.zoneFile = "swamp.zon";
    trophyNoTrigger.isTrophyHunt = true;
    trophyNoTrigger.hasParsedTrigger1 = false;

    const std::vector<ContractCatalogEntry> catalog = {trophyRaptor, stdRaptor, trophyNoTrigger};

    // Case-insensitive species filter skips entries without parsedTrigger1.
    const auto raptors = filterContractsBySpecies(catalog, "UTAHRAPTOR");
    CHECK(raptors.size() == 2);
    CHECK(filterContractsBySpecies(catalog, "").empty());
    CHECK(filterContractsBySpecies(catalog, "TRex").empty());

    // Trophy filter keeps both trophy entries regardless of trigger1 presence.
    const auto trophies = filterTrophyHunts(catalog);
    CHECK(trophies.size() == 2);
    CHECK(trophies[0]->selection.contractId == "t_raptor");
    CHECK(trophies[1]->selection.contractId == "t_notrig");

    // Empty catalog yields empty results.
    const std::vector<ContractCatalogEntry> emptyCatalog;
    CHECK(filterContractsBySpecies(emptyCatalog, "Utahraptor").empty());
    CHECK(filterTrophyHunts(emptyCatalog).empty());

    // 2. BriefingCard formatting when optional fields (time limit, rewards, other species) are zero/empty.
    const BriefingCard zeroCard = buildBriefingCard(trophyRaptor);
    CHECK(zeroCard.valid());
    CHECK(zeroCard.payDollars == 0);
    CHECK(zeroCard.timeLimitSeconds == 0);
    CHECK(zeroCard.otherSpecies.empty());
    const std::string zeroBriefText = formatBriefingCardText(zeroCard);
    CHECK(zeroBriefText.find("Pay: $0") != std::string::npos);
    CHECK(zeroBriefText.find("Limit: Unlimited") != std::string::npos);
    CHECK(zeroBriefText.find("Other Wildlife: None") != std::string::npos);
    CHECK(zeroBriefText.find("Min Weight:") == std::string::npos);
    CHECK(zeroBriefText.find("Type: Trophy Hunt") != std::string::npos);

    const BriefingCard noTrigCard = buildBriefingCard(trophyNoTrigger);
    CHECK(noTrigCard.valid());
    CHECK(noTrigCard.title == "t_notrig");
    const std::string noTrigText = formatBriefingCardText(noTrigCard);
    CHECK(noTrigText.find("Target:") == std::string::npos);
    CHECK(noTrigText.find("Pay:") == std::string::npos);
    CHECK(noTrigText.find("Type: Trophy Hunt") != std::string::npos);

    // 3. TrophyCard formatting when optional fields (missionName, mapName, reward, time limit, species) are empty/zero.
    pp::HuntSummary minimal{};
    minimal.status = pp::MissionStatus::Succeeded;
    minimal.earnedReward = 0;
    minimal.maxPossibleReward = 0;
    minimal.elapsedSeconds = 0.0;
    minimal.hasTimeLimit = false;
    minimal.timeLimitSeconds = 0.0;
    minimal.heaviestTargetWeight = 0.0f;

    const TrophyCard minCard = buildTrophyCard(minimal);
    CHECK(minCard.succeeded());
    const std::string minText = formatTrophyCardText(minCard);
    CHECK(minText.find("Mission: (Unnamed)") != std::string::npos);
    CHECK(minText.find("Map:") == std::string::npos);
    CHECK(minText.find("Status: Succeeded") != std::string::npos);
    CHECK(minText.find("Payout: $0") != std::string::npos);
    CHECK(minText.find(" / $") == std::string::npos);
    CHECK(minText.find("Time: 0:00") != std::string::npos);
    CHECK(minText.find("Objectives: 0/0 required, 0/0 optional") != std::string::npos);
}

void testWin32DpiMinimizeRestoreDisplayChangeDiagnostics() {
    using namespace pp::app;

    auto packU16Pair = [](std::uint16_t lo, std::uint16_t hi) -> std::uintptr_t {
        return static_cast<std::uintptr_t>((static_cast<std::uint32_t>(hi) << 16) | lo);
    };

    AppShellWin32Host host;
    const char* argv[] = {
        "app_shell_dpi_min_restore",
        "--width", "1280",
        "--height", "720",
        "--refresh", "120",
        "--no-vsync",
    };
    const auto start = host.startup(7, argv);
    CHECK(start.ok);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5f));
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    // Interleave WM_DPICHANGED -> WM_SIZE(MINIMIZED) -> WM_SIZE(RESTORED) -> WM_DISPLAYCHANGE
    // within one frame before stepFrame().
    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged,
        packU16Pair(144, 144),
        0);
    CHECK(dpiRes.dpiChanged);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    const auto minRes = host.dispatchWindowMessage(
        win32_window_msg::kSize,
        win32_window_msg::kSizeMinimized,
        static_cast<std::intptr_t>(packU16Pair(0, 0)));
    CHECK(minRes.sizeChanged);
    CHECK(minRes.minimized);
    CHECK(host.isMinimized());
    // Minimize must not clobber the active display dimensions.
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    const auto restRes = host.dispatchWindowMessage(
        win32_window_msg::kSize,
        win32_window_msg::kSizeRestored,
        static_cast<std::intptr_t>(packU16Pair(1920, 1080)));
    CHECK(restRes.sizeChanged);
    CHECK(!restRes.minimized);
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);

    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange,
        32,
        static_cast<std::intptr_t>(packU16Pair(2560, 1440)));
    CHECK(dispRes.displayChanged);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    auto noop = [](double, const FrameInputSnapshot&) {};
    const auto rep = host.stepFrame(1.0 / 120.0, 0.004, noop);
    CHECK(rep.dpiChanged);
    CHECK(rep.prevDpi == 96);
    CHECK(rep.dpiX == 144);
    CHECK(rep.dpiY == 144);
    CHECK(rep.displayResized);
    CHECK(rep.prevClientWidth == 1280);
    CHECK(rep.prevClientHeight == 720);
    CHECK(rep.clientWidth == 1920);
    CHECK(rep.clientHeight == 1080);
    CHECK(rep.displayChanged);
    CHECK(rep.displayChangeWidth == 2560);
    CHECK(rep.displayChangeHeight == 1440);

    const std::string diag = host.formatFrameDiagnostics(rep);
    CHECK(diag.find("resized=1920x1080(from 1280x720)") != std::string::npos);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);

    // Next frame clears single-frame flags while preserving coherent DPI & dimensions.
    const auto next = host.stepFrame(1.0 / 120.0, 0.004, noop);
    CHECK(!next.dpiChanged);
    CHECK(!next.displayResized);
    CHECK(!next.displayChanged);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);
}

void testSettingsResetApplyRevertAspectClipWithPresetsIniRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);

    // Set custom aspect override and clip planes, apply, and verify INI round-trip.
    model.setAspectOverride(2.3889f);
    model.setClipPlanes(0.25f, 4500.0f);
    CHECK(model.isDirty());
    const std::string customDiff = formatSettingsDiff(model);
    CHECK(customDiff.find("display.aspect_override") != std::string::npos);
    CHECK(customDiff.find("display.near_clip") != std::string::npos);
    CHECK(customDiff.find("display.far_clip") != std::string::npos);
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    // Switch to HighRefreshCompetitive preset and verify aspect/clip remain intact unless overwritten.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    CHECK(model.isDirty());
    CHECK(approxEq(model.working().display.aspectOverride, 2.3889f, 1e-4f));
    CHECK(approxEq(model.working().display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(model.working().display.farClip, 4500.0f, 1e-2f));

    // Revert restores committed custom aspect/clip without preset changes.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(approxEq(model.working().display.aspectOverride, 2.3889f, 1e-4f));
    CHECK(approxEq(model.working().display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(model.working().display.farClip, 4500.0f, 1e-2f));

    // Apply ControllerCouch preset, then revert keeps custom values; re-apply and verify INI round-trip.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    model.revert();
    CHECK(!model.isDirty());

    const std::string iniCustom = serializeAppSettings(captureSettings(shell));
    AppSettings parsedCustom{};
    CHECK(parseAppSettings(iniCustom, parsedCustom).ok);
    CHECK(approxEq(parsedCustom.display.aspectOverride, 2.3889f, 1e-4f));
    CHECK(approxEq(parsedCustom.display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(parsedCustom.display.farClip, 4500.0f, 1e-2f));

    // resetWorkingToDefaults stages factory defaults (including aspectOverride=0.0 and default clips)
    // without mutating committed shell until apply().
    model.resetWorkingToDefaults();
    CHECK(model.isDirty());
    const AppSettings defaults{};
    CHECK(approxEq(model.working().display.aspectOverride, defaults.display.aspectOverride, 1e-5f));
    CHECK(approxEq(model.working().display.nearClip, defaults.display.nearClip, 1e-5f));
    CHECK(approxEq(model.working().display.farClip, defaults.display.farClip, 1e-3f));
    CHECK(approxEq(shell.display().aspectOverride, 2.3889f, 1e-4f));

    // Applying defaults clears custom aspect/clip and round-trips cleanly through INI.
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    const std::string iniDefault = serializeAppSettings(captureSettings(shell));
    AppSettings parsedDefault{};
    CHECK(parseAppSettings(iniDefault, parsedDefault).ok);
    CHECK(approxEq(parsedDefault.display.aspectOverride, defaults.display.aspectOverride, 1e-5f));
    CHECK(approxEq(parsedDefault.display.nearClip, defaults.display.nearClip, 1e-5f));
    CHECK(approxEq(parsedDefault.display.farClip, defaults.display.farClip, 1e-3f));
}

void testShellMainAndPauseSettingsOverlayPauseCancelAfterReset() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "overlay_reset_contract";
    entry.selection.title = "Overlay Reset Hunt";
    entry.selection.zoneFile = "overlay.zon";
    driver.controller().setCatalog({entry});
    auto noop = [](double, const FrameInputSnapshot&) {};

    // 1. Shared Pause/Cancel (default Escape) in MainMenu & PauseMenu.
    CHECK(driver.controller().pauseAndCancelShareBinding());
    CHECK(driver.openSettings());
    CHECK(driver.controller().isSettingsOpen());
    CHECK(!driver.shouldSuppressPauseToggle());

    // Cancel closes MainMenu settings overlay.
    RawFrameInput escDown{};
    escDown.focused = true;
    escDown.setKey(AppKey::Escape, true);
    const auto mmClose = driver.advanceFrame(1.0 / 60.0, escDown, noop);
    CHECK(mmClose.controller.cancelled);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);

    // Enter LiveHunt -> PauseMenu -> open settings -> verify shared Escape closes overlay without unpausing.
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    CHECK(driver.shouldSuppressPauseToggle());

    RawFrameInput idle{};
    idle.focused = true;
    (void)driver.advanceFrame(1.0 / 60.0, idle, noop);
    const auto pmCloseShared = driver.advanceFrame(1.0 / 60.0, escDown, noop);
    CHECK(pmCloseShared.controller.pauseToggleSuppressed);
    CHECK(pmCloseShared.controller.cancelled);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    // Reopen dirty settings overlay and resetToMainMenu() to verify teardown clears overlay & dirty state.
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(85.0f);
    CHECK(driver.settingsModel().isDirty());
    CHECK(driver.resetToMainMenu());
    CHECK(driver.controller().shell().router().state() == AppState::MainMenu);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());

    // 2. Distinct Pause/Cancel bindings (gamepad Start vs East, clearing shared Escape on Pause).
    ActionBindingTable binds = driver.controller().shell().controls().bindings();
    binds.bindKey(AppAction::Pause, AppKey::Tab, false);
    binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
    binds.bindPad(AppAction::Pause, AppPadBtn::Start);
    binds.bindPad(AppAction::Cancel, AppPadBtn::East);
    driver.controller().shell().controls().bindings().setAll(binds.all());
    driver.syncSettingsFromShell();
    CHECK(!driver.controller().pauseAndCancelShareBinding());

    // Re-enter PauseMenu and open settings overlay after resetToMainMenu().
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    CHECK(driver.shouldSuppressPauseToggle());
    (void)driver.advanceFrame(1.0 / 60.0, idle, noop);

    // Pressing Start (Pause) must be suppressed AND must not cancel the overlay.
    RawFrameInput startDown{};
    startDown.focused = true;
    startDown.padConnected = true;
    startDown.setPad(AppPadBtn::Start, true);
    const auto suppressedPause = driver.advanceFrame(1.0 / 60.0, startDown, noop);
    CHECK(suppressedPause.controller.pauseToggleSuppressed);
    CHECK(!suppressedPause.controller.cancelled);
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    // Pressing East (Cancel) closes the overlay cleanly while remaining in PauseMenu.
    RawFrameInput eastDown{};
    eastDown.focused = true;
    eastDown.padConnected = true;
    eastDown.setPad(AppPadBtn::East, true);
    const auto cancelClose = driver.advanceFrame(1.0 / 60.0, eastDown, noop);
    CHECK(cancelClose.controller.cancelled);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);
}

void testWin32RawInputFlagsWheelFlipsCaptureKillFocusAndScaleClamp() {
    using namespace pp::app;

    // 1. Raw mouse registration flags: disable ignores all opt-in flags.
    RawMouseRegistrationOptions allOpts{};
    allOpts.disableLegacyMouseMessages = true;
    allOpts.captureMouse = true;
    allOpts.inputSink = true;
    CHECK(computeRawMouseFlags(false, allOpts) == win32_raw_input::kFlagRemove);
    const std::uint32_t expectedAll = win32_raw_input::kFlagNoLegacy |
                                      win32_raw_input::kFlagCaptureMouse |
                                      win32_raw_input::kFlagInputSink;
    CHECK(computeRawMouseFlags(true, allOpts) == expectedAll);
    CHECK(computeRawMouseFlags(true, RawMouseRegistrationOptions{}) == 0u);

    // 2. Raw mouse scale clamping & non-finite rejection.
    Win32InputAccumulator acc;
    CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));
    acc.setRawMouseScale(2.5f);
    CHECK(approxEq(acc.rawMouseScale(), 2.5, 1e-6));
    acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
    CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));
    acc.setRawMouseScale(std::numeric_limits<float>::infinity());
    CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));
    acc.setRawMouseScale(-std::numeric_limits<float>::infinity());
    CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));
    acc.setRawMouseScale(0.001f);
    CHECK(approxEq(acc.rawMouseScale(), 0.05, 1e-6));
    acc.setRawMouseScale(50.0f);
    CHECK(approxEq(acc.rawMouseScale(), 10.0, 1e-6));

    // Set valid scale, verify non-finite delta rejection and Y-flip for Win32 raw counts.
    acc.setRawMouseScale(2.0f);
    acc.addRawMouseDelta(std::numeric_limits<float>::quiet_NaN(),
                         std::numeric_limits<float>::infinity());
    acc.addWin32RawMouseCounts(3, -4); // +3 right, -4 down -> (+6, +8) after scale 2.0
    const RawFrameInput rawSnap = acc.consumeFrameInput();
    CHECK(approxEq(rawSnap.mouseDeltaX, 6.0, 1e-5));
    CHECK(approxEq(rawSnap.mouseDeltaY, 8.0, 1e-5));

    auto makeWheelWParam = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(static_cast<std::uint16_t>(delta)) << 16;
    };

    // 3. WM_MOUSEWHEEL remainder flips combined with WM_CAPTURECHANGED.
    CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
    CHECK(acc.isFocused());
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
    CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0, 0));
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, makeWheelWParam(50), 0));
    CHECK(acc.wheelDeltaRemainder() == 50);
    // Direction reversal resets positive remainder before adding negative delta.
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, makeWheelWParam(-80), 0));
    CHECK(acc.wheelDeltaRemainder() == -80);
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, makeWheelWParam(-60), 0));
    CHECK(acc.wheelDeltaRemainder() == -20);
    acc.addWin32RawMouseCounts(5, 5);

    // WM_CAPTURECHANGED clears pointer state, raw delta, and wheel remainder, keeping focus & keys.
    CHECK(acc.handleMessage(win32_msg::kCaptureChanged, 0, 0));
    CHECK(acc.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput afterCapture = acc.consumeFrameInput();
    CHECK(afterCapture.focused);
    CHECK(afterCapture.hasKey(AppKey::W));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::Left));
    CHECK(!afterCapture.hasMouse(AppMouseBtn::WheelDown));
    CHECK(approxEq(afterCapture.mouseDeltaX, 0.0, 1e-5));
    CHECK(approxEq(afterCapture.mouseDeltaY, 0.0, 1e-5));

    // 4. Accumulate fractional wheel + key + raw delta, then WM_KILLFOCUS clears everything.
    CHECK(acc.handleMessage(win32_msg::kKeyDown, 'S', 0));
    CHECK(acc.handleMessage(win32_msg::kMouseWheel, makeWheelWParam(70), 0));
    CHECK(acc.wheelDeltaRemainder() == 70);
    acc.addWin32RawMouseCounts(4, -2);
    CHECK(acc.handleMessage(win32_msg::kKillFocus, 0, 0));
    CHECK(!acc.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput afterKill = acc.consumeFrameInput();
    CHECK(!afterKill.focused);
    CHECK(!afterKill.hasKey(AppKey::W));
    CHECK(!afterKill.hasKey(AppKey::S));
    CHECK(!afterKill.hasMouse(AppMouseBtn::WheelUp));
    CHECK(approxEq(afterKill.mouseDeltaX, 0.0, 1e-5));
    CHECK(approxEq(afterKill.mouseDeltaY, 0.0, 1e-5));
}

void testLoadingMultiStageFailureRecoveryAudioCueHistoryShrink() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "load_shrink_contract";
    entry.selection.title = "Load Shrink Hunt";
    entry.selection.zoneFile = "shrink.zon";
    driver.controller().setCatalog({entry});
    driver.setAutoBeginLoadOnEnter(true);
    auto noop = [](double, const FrameInputSnapshot&) {};

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(6);
    tracker.reset(driver);

    RawFrameInput idle{};
    idle.focused = true;

    // Enter briefing -> Loading (auto-begins ZoneGeometry).
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.activateMenuItemId("start_hunt"));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);

    // Advance to CatalogAssets and fail load.
    CHECK(driver.advanceLoadStage());
    CHECK(driver.loader().stage() == LoadStage::CatalogAssets);
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.failLoad("catalog corrupt"));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    CHECK(tracker.history().size() >= 2);
    CHECK(tracker.history().back().id == ShellAudioCueId::LoadFailed);
    CHECK(tracker.history().back().detail == "catalog corrupt");

    // Shrink history mid-flow to 2 entries: must keep only the newest 2 (StateEnterBriefing, LoadFailed).
    tracker.setMaxHistory(2);
    CHECK(tracker.history().size() == 2);
    CHECK(tracker.history()[0].id == ShellAudioCueId::StateEnterBriefing);
    CHECK(tracker.history()[1].id == ShellAudioCueId::LoadFailed);
    CHECK(tracker.history()[1].detail == "catalog corrupt");

    // Retry hunt, advance through Finalize, and fail again.
    CHECK(driver.activateMenuItemId("start_hunt"));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.advanceLoadStage()); // CatalogAssets
    CHECK(driver.advanceLoadStage()); // SessionEntities
    CHECK(driver.advanceLoadStage()); // Finalize
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.failLoad("finalize timeout"));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(tracker.history().size() == 2);
    CHECK(tracker.history()[0].id == ShellAudioCueId::StateEnterBriefing);
    CHECK(tracker.history()[1].id == ShellAudioCueId::LoadFailed);
    CHECK(tracker.history()[1].detail == "finalize timeout");

    // Allow 3 entries, retry and complete load -> verify newest failure/retry/completion ordering.
    tracker.setMaxHistory(3);
    CHECK(driver.activateMenuItemId("start_hunt"));
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.completeLoad());
    (void)tracker.collectAndRecord(driver, driver.advanceFrame(1.0 / 60.0, idle, noop));
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    CHECK(tracker.history().size() == 3);
    CHECK(tracker.history()[0].id == ShellAudioCueId::LoadStageAdvanced ||
          tracker.history()[0].id == ShellAudioCueId::StateEnterLoading);
    CHECK(tracker.history()[1].id == ShellAudioCueId::StateEnterLiveHunt);
    CHECK(tracker.history()[2].id == ShellAudioCueId::LoadCompleted);

    // Shrinking to 0 clears the ring immediately.
    tracker.setMaxHistory(0);
    CHECK(tracker.history().empty());
}

void testHudPauseSettingsFooterAndWeaponBarReboundAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_rebind_contract";
    entry.selection.title = "HUD Rebind Hunt";
    entry.selection.zoneFile = "hud_rebind.zon";
    driver.controller().setCatalog({entry});

    // Rebind weapon slots and distinct Pause/Cancel keys & pad buttons.
    ActionBindingTable binds = driver.controller().shell().controls().bindings();
    binds.bindKey(AppAction::Slot1, AppKey::Q, false);
    binds.bindPad(AppAction::Slot1, AppPadBtn::LB);
    binds.bindKey(AppAction::Slot2, AppKey::E, false);
    binds.bindPad(AppAction::Slot2, AppPadBtn::RB);
    binds.bindKey(AppAction::Slot3, AppKey::None, false);
    binds.bindPad(AppAction::Slot3, AppPadBtn::None);
    binds.bindKey(AppAction::Slot4, AppKey::Digit4, false);
    binds.bindPad(AppAction::Slot4, AppPadBtn::None);
    binds.bindKey(AppAction::Pause, AppKey::Tab, false);
    binds.bindKey(AppAction::Cancel, AppKey::Escape, false);
    binds.bindPad(AppAction::Pause, AppPadBtn::Start);
    binds.bindPad(AppAction::Cancel, AppPadBtn::East);
    driver.controller().shell().controls().bindings().setAll(binds.all());
    driver.syncSettingsFromShell();

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    // LiveHunt weapon slot bar across KeyboardMouse, Gamepad, and Auto.
    const ShellHudViewState liveKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveKm.weaponSlotBarText.find("[Q] 1") != std::string::npos);
    CHECK(liveKm.weaponSlotBarText.find("[E] 2") != std::string::npos);
    CHECK(liveKm.weaponSlotBarText.find("[Unbound] 3") != std::string::npos);
    CHECK(liveKm.weaponSlotBarText.find("[4] 4") != std::string::npos);

    const std::string lb = padLabelForPrompt(AppPadBtn::LB);
    const std::string rb = padLabelForPrompt(AppPadBtn::RB);
    const ShellHudViewState livePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(livePad.weaponSlotBarText.find("[" + lb + "] 1") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[" + rb + "] 2") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[Unbound] 3") != std::string::npos);
    // Slot4 has no gamepad binding, so Gamepad falls back to keyboard label [4].
    CHECK(livePad.weaponSlotBarText.find("[4] 4") != std::string::npos);

    const ShellHudViewState liveAuto = buildShellHudViewState(driver, PromptDeviceFamily::Auto);
    CHECK(liveAuto.weaponSlotBarText.find("[Q] 1") != std::string::npos);
    CHECK(liveAuto.weaponSlotBarText.find("[Unbound] 3") != std::string::npos);

    // PauseMenu settings overlay footer with distinct Pause/Cancel bindings.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());

    const ShellHudViewState pauseKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const std::string footerKm = formatPauseSettingsFooter(pauseKm);
    CHECK(footerKm.find("[Esc] Close") != std::string::npos);
    CHECK(footerKm.find("[Tab] Pause (Suppressed)") != std::string::npos);
    CHECK(footerKm.find("Apply / Revert") == std::string::npos);

    const std::string padCancel = padLabelForPrompt(AppPadBtn::East);
    const std::string padPause = padLabelForPrompt(AppPadBtn::Start);
    const ShellHudViewState pausePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    const std::string footerPad = formatPauseSettingsFooter(pausePad);
    CHECK(footerPad.find("[" + padCancel + "] Close") != std::string::npos);
    CHECK(footerPad.find("[" + padPause + "] Pause (Suppressed)") != std::string::npos);

    // Dirty settings append "Apply / Revert" and compact diff summary.
    driver.settingsModel().setVerticalFovDegrees(88.0f);
    const ShellHudViewState dirtyKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const std::string dirtyFooter = formatPauseSettingsFooter(dirtyKm);
    CHECK(dirtyFooter.find("Apply / Revert") != std::string::npos);
    CHECK(dirtyFooter.find("display.cl_fov") != std::string::npos ||
          dirtyFooter.find("fov") != std::string::npos);

    // Rebinding Pause and Cancel to share Escape/East (via setAll to keep shared bindings)
    // removes "Pause (Suppressed)".
    auto sharedAll = binds.all();
    sharedAll[static_cast<std::size_t>(AppAction::Pause)].primaryKey = AppKey::Escape;
    sharedAll[static_cast<std::size_t>(AppAction::Cancel)].primaryKey = AppKey::Escape;
    sharedAll[static_cast<std::size_t>(AppAction::Pause)].pad = AppPadBtn::East;
    sharedAll[static_cast<std::size_t>(AppAction::Cancel)].pad = AppPadBtn::East;
    driver.controller().shell().controls().bindings().setAll(sharedAll);
    const ShellHudViewState sharedKm = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    const std::string sharedFooter = formatPauseSettingsFooter(sharedKm);
    CHECK(sharedKm.pauseAndCancelShareBinding);
    CHECK(sharedFooter.find("[Esc] Close") != std::string::npos);
    CHECK(sharedFooter.find("Pause (Suppressed)") == std::string::npos);
}

void testWin32DisplayChangeDpiChangedClosePreservesSummaryAndScale() {
    using namespace pp::app;

    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width=1600", "--height=900", "--refresh=144", "--mode=windowed", "--no-vsync"};
    const ShellHostStartupResult init = host.startup(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    CHECK(init.ok);
    CHECK(!init.exitEarly);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-5f));

    // Dispatch WM_DISPLAYCHANGE (1920x1080) and WM_DPICHANGED (144 DPI = 1.50x).
    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange,
        32,
        static_cast<std::intptr_t>((1080u << 16) | 1920u));
    CHECK(dispRes.handled);
    CHECK(dispRes.displayChanged);

    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged,
        static_cast<std::uintptr_t>((144u << 16) | 144u),
        0);
    CHECK(dpiRes.handled);
    CHECK(dpiRes.dpiChanged);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    // Invalid zero DPI must not clobber existing DPI or scale.
    const auto badDpi = host.dispatchWindowMessage(win32_window_msg::kDpiChanged, 0, 0);
    CHECK(badDpi.handled);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    // Step one frame before WM_CLOSE to record pacing and capture display/DPI diagnostics.
    auto noop = [](double, const FrameInputSnapshot&) {};
    const Win32HostFrameReport rep = host.stepFrame(1.0 / 144.0, 1.0 / 288.0, noop);
    CHECK(rep.displayChanged);
    CHECK(rep.displayChangeWidth == 1920);
    CHECK(rep.displayChangeHeight == 1080);
    CHECK(rep.dpiChanged);
    CHECK(rep.prevDpi == kWin32DefaultDpi);
    CHECK(rep.dpiX == 144);
    CHECK(!rep.shouldQuit);

    const std::string expectedDisplay = formatDisplaySummaryLine(host.driver().controller().shell().display());
    const std::string diag = host.formatFrameDiagnostics(rep);
    CHECK(diag.find("displayChanged=1(1920x1080)") != std::string::npos);
    CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
    CHECK(diag.find(expectedDisplay) != std::string::npos);

    // WM_CLOSE transitions to Exiting while preserving display summary and DPI scale.
    const auto closeRes = host.dispatchWindowMessage(win32_window_msg::kClose, 0, 0);
    CHECK(closeRes.handled);
    CHECK(closeRes.closeRequested);
    CHECK(host.shouldQuit());
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));

    const Win32HostFrameReport quitRep = host.stepFrame(1.0 / 144.0, 1.0 / 288.0, noop);
    CHECK(quitRep.shouldQuit);
    CHECK(formatWin32HostFrameReport(quitRep).find("quit=1") != std::string::npos);

    // shutdown(false) records canonical display summary and keeps windowDpiScale intact.
    CHECK(host.shutdown(false));
    const std::string shutdownLine = host.lastShutdownSummary();
    CHECK(shutdownLine.find("shutdown settings=skipped") != std::string::npos);
    CHECK(shutdownLine.find(expectedDisplay) != std::string::npos);
    CHECK(shutdownLine == host.formatShutdownSummary(true, false));
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-5f));
}

void testCliPresetOverridesAndInvalidContractStartupSummary() {
    using namespace pp::app;

    // 1. --preset combined with explicit --fov, --refresh, --mode, and --fps-cap overrides.
    {
        ShellHostSession session;
        const char* argv[] = {
            "app_shell",
            "--preset", "high_refresh_competitive",
            "--fov=78",
            "--refresh", "144",
            "--mode", "windowed",
            "--fps-cap=165",
        };
        const ShellHostStartupResult res = initializeShellHost(
            session, static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
        CHECK(res.ok);
        CHECK(!res.exitEarly);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(res.effectivePresetName == "high_refresh_competitive");
        CHECK(res.effectiveFpsCap == 165);

        const DisplayConfig disp = session.controller.shell().display();
        CHECK(disp.refreshHz == 144);
        CHECK(disp.mode == DisplayMode::Windowed);
        CHECK(approxEq(disp.verticalFovDegrees, 78.0f, 1e-4f));
        CHECK(approxEq(session.frameLimiter.config().targetFps, 165.0, 1e-4));

        const std::string expectedDisplay = formatDisplaySummaryLine(disp);
        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find(expectedDisplay) != std::string::npos);
        CHECK(res.startupSummary.find("fpsCap=165") != std::string::npos);
        CHECK(res.startupSummary.find("catalog=none") != std::string::npos);
    }

    // 2. --contract without --sss fails early and populates startupSummary.
    {
        AppShellWin32Host host;
        const char* argv[] = {
            "app_shell",
            "--preset=controller_couch",
            "--contract", "missing_contract",
        };
        const ShellHostStartupResult res = host.startup(
            static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(res.message.find("--sss") != std::string::npos);
        CHECK(host.startupSummary().find("preset=controller_couch") != std::string::npos);
        CHECK(host.startupSummary().find("catalog=none") != std::string::npos);
    }

    // 3. Invalid --contract with a valid temporary Missions.sss fails cleanly and preserves summary.
    {
        const std::filesystem::path tmpSss =
            std::filesystem::temp_directory_path() / "pp_app_shell_invalid_contract_test.sss";
        {
            std::ofstream out(tmpSss, std::ios::binary);
            out << "object Mission\n"
                   "{\n"
                   "    set name \"Base Template\"\n"
                   "}\n"
                   "object MissionHunt1:Mission\n"
                   "{\n"
                   "    set name \"Valid Hunt\"\n"
                   "    set mapname \"hunt1.z\"\n"
                   "    set trigger1 \"Utahraptor 1000 M 0 2 0 600 0 0 0 1 0\"\n"
                   "}\n";
        }
        const std::string sssStr = tmpSss.string();
        AppShellWin32Host host;
        const char* argv[] = {
            "app_shell",
            "--preset=high_refresh_competitive",
            "--refresh=120",
            "--sss", sssStr.c_str(),
            "--contract", "does_not_exist",
        };
        const ShellHostStartupResult res = host.startup(
            static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
        std::error_code ec;
        std::filesystem::remove(tmpSss, ec);

        CHECK(!res.ok);
        CHECK(res.exitEarly);
        CHECK(res.loadedCatalog);
        CHECK(!res.selectedInitialContract);
        CHECK(res.message.find("does_not_exist") != std::string::npos);
        CHECK(host.startupSummary().find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(host.startupSummary().find("120Hz") != std::string::npos);
        CHECK(host.startupSummary().find("catalog=loaded") != std::string::npos);
    }
}

void testFieldSessionBridgeAlphaMonotonicityAndFocusLossRefreshSwitch() {
    using namespace pp::app;

    AppShell shell;
    ContractSelection contract{};
    contract.contractId = "alpha_focus_refresh";
    contract.zoneFile = "alpha.zon";
    CHECK(shell.router().selectContract(contract) == TransitionResult::Ok);
    CHECK(shell.router().startLoad() == TransitionResult::Ok);
    CHECK(shell.router().completeLoad() == TransitionResult::Ok);
    CHECK(shell.router().state() == AppState::LiveHunt);

    // Fixed 60 Hz simulation step (16.666 ms).
    ClockConfig clockCfg{};
    clockCfg.fixedStepSeconds = 1.0 / 60.0;
    clockCfg.maxFrameDtSeconds = 0.1;
    clockCfg.maxStepsPerFrame = 8;
    shell.clock().setConfig(clockCfg);

    pp::FieldSessionConfig sCfg{};
    sCfg.mission.missionId = "alpha_focus_refresh";
    pp::FieldObjectiveSpec obj{};
    obj.id = "obj_alpha";
    obj.targetCount = 1u;
    obj.reward = 250;
    sCfg.mission.objectives.push_back(obj);

    pp::GroundWalkState walkState{};
    pp::FieldSession session(sCfg);
    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    auto checkMonotonicSubSteps = [&](int refreshHz, int subStepFrames) {
        DisplayConfig disp = shell.display();
        disp.refreshHz = refreshHz;
        disp.vsync = false;
        shell.setDisplay(sanitizeDisplayConfig(disp));
        CHECK(shell.display().refreshHz == refreshHz);

        const double dt = 1.0 / static_cast<double>(refreshHz);
        double prevAlpha = -1.0;
        RawFrameInput focused{};
        focused.focused = true;
        for (int i = 0; i < subStepFrames; ++i) {
            const auto r = advanceAppShellWithFieldSession(
                shell, walkState, session, dt, focused, flatSampler);
            CHECK(r.frame.state == AppState::LiveHunt);
            CHECK(r.frame.interpolationAlpha >= 0.0);
            CHECK(r.frame.interpolationAlpha < 1.0);
            CHECK(r.frame.interpolationAlpha > prevAlpha);
            prevAlpha = r.frame.interpolationAlpha;
        }
    };

    // At 120 Hz, 1 sub-step frame (8.33 ms) accumulates alpha ~= 0.5 without running a tick.
    // Focus loss immediately clears the residual accumulator and drops injected look/fire/zoom.
    {
        DisplayConfig disp = shell.display();
        disp.refreshHz = 120;
        disp.vsync = false;
        shell.setDisplay(sanitizeDisplayConfig(disp));

        RawFrameInput focused{};
        focused.focused = true;
        const auto sub = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 120.0, focused, flatSampler);
        CHECK(sub.frame.stepsExecuted == 0);
        CHECK(sub.frame.interpolationAlpha > 0.45 && sub.frame.interpolationAlpha < 0.55);

        const float yawBeforeBlur = walkState.yaw;
        RawFrameInput blurred{};
        blurred.focused = false;
        blurred.mouseDeltaX = 64.0f;
        blurred.mouseDeltaY = -32.0f;
        blurred.setMouse(AppMouseBtn::Left, true);
        const auto blurRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 120.0, blurred, flatSampler,
            pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(blurRes.frame.inputReleased);
        CHECK(blurRes.frame.stepsExecuted == 0);
        CHECK(blurRes.frame.interpolationAlpha == 0.0);
        CHECK(!blurRes.steppedSessionThisFrame);
        CHECK(approxEq(walkState.yaw, yawBeforeBlur, 1e-6));
    }

    // Resume and verify monotonic alpha progression across 240 Hz (3 sub-steps < 1/60s),
    // then clear on focus loss and run a clean 60 Hz full tick.
    checkMonotonicSubSteps(240, 3);

    {
        RawFrameInput blurred{};
        blurred.focused = false;
        const auto clearRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 240.0, blurred, flatSampler);
        CHECK(clearRes.frame.interpolationAlpha == 0.0);
        CHECK(clearRes.frame.stepsExecuted == 0);

        DisplayConfig disp = shell.display();
        disp.refreshHz = 60;
        disp.vsync = false;
        shell.setDisplay(sanitizeDisplayConfig(disp));

        RawFrameInput tick{};
        tick.focused = true;
        tick.mouseDeltaX = 10.0f;
        const auto fullRes = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, tick, flatSampler);
        CHECK(fullRes.frame.stepsExecuted == 1);
        CHECK(fullRes.steppedSessionThisFrame);
        CHECK(fullRes.frame.interpolationAlpha >= 0.0 && fullRes.frame.interpolationAlpha < 1.0);
    }

    // Multi-step frame (2/60s) consumes look delta exactly once.
    {
        const float yawStart = walkState.yaw;
        RawFrameInput singleStep{};
        singleStep.focused = true;
        singleStep.mouseDeltaX = 16.0f;
        const auto rSingle = advanceAppShellWithFieldSession(
            shell, walkState, session, 1.0 / 60.0, singleStep, flatSampler);
        CHECK(rSingle.frame.stepsExecuted == 1);
        const float singleYawDelta = walkState.yaw - yawStart;

        const float yawMid = walkState.yaw;
        const auto rDouble = advanceAppShellWithFieldSession(
            shell, walkState, session, 2.0 / 60.0, singleStep, flatSampler);
        CHECK(rDouble.frame.stepsExecuted == 2);
        const float doubleYawDelta = walkState.yaw - yawMid;
        CHECK(approxEq(doubleYawDelta, singleYawDelta, 1e-4f));
    }
}

void testWin32SizeMaxMinRestoreInterleavedDisplayAndDpi() {
    using namespace pp::app;

    auto packSize = [](std::uint32_t w, std::uint32_t h) -> std::intptr_t {
        return static_cast<std::intptr_t>((h << 16) | (w & 0xFFFFu));
    };
    auto packDpi = [](std::uint32_t dpiX, std::uint32_t dpiY) -> std::uintptr_t {
        return static_cast<std::uintptr_t>((dpiY << 16) | (dpiX & 0xFFFFu));
    };
    auto noop = [](double, const FrameInputSnapshot&) {};

    AppShellWin32Host host;
    const char* argv[] = {
        "app_shell", "--width", "1280", "--height", "720", "--refresh", "120"
    };
    const auto startRes = host.startup(7, argv);
    CHECK(startRes.ok);
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(!host.isMinimized());

    // Maximize -> Minimize -> DisplayChange -> DPI change -> Restore before a single stepFrame.
    const auto maxRes = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMaximized, packSize(1920, 1080));
    CHECK(maxRes.handled && maxRes.sizeChanged && !maxRes.minimized);
    CHECK(!host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1920);
    CHECK(host.driver().controller().shell().display().height == 1080);

    const auto minRes = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    CHECK(minRes.handled && minRes.sizeChanged && minRes.minimized);
    CHECK(host.isMinimized());

    const auto dispRes = host.dispatchWindowMessage(
        win32_window_msg::kDisplayChange, 32u, packSize(2560, 1440));
    CHECK(dispRes.handled && dispRes.displayChanged);

    const auto dpiRes = host.dispatchWindowMessage(
        win32_window_msg::kDpiChanged, packDpi(144, 144), 0);
    CHECK(dpiRes.handled && dpiRes.dpiChanged);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-4f));

    const auto restoreRes = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeRestored, packSize(1600, 900));
    CHECK(restoreRes.handled && restoreRes.sizeChanged && !restoreRes.minimized);
    CHECK(!host.isMinimized());

    const Win32HostFrameReport rep = host.stepFrame(1.0 / 120.0, 0.002, noop);
    CHECK(rep.displayResized);
    // prevClientWidth/Height must reflect the initial 1280x720 before maximize, not clobbered by minimize 0x0.
    CHECK(rep.prevClientWidth == 1280);
    CHECK(rep.prevClientHeight == 720);
    CHECK(rep.clientWidth == 1600);
    CHECK(rep.clientHeight == 900);
    CHECK(rep.displayChanged);
    CHECK(rep.displayChangeWidth == 2560);
    CHECK(rep.displayChangeHeight == 1440);
    CHECK(rep.dpiChanged);
    CHECK(rep.prevDpi == kWin32DefaultDpi);
    CHECK(rep.dpiX == 144);
    CHECK(rep.dpiY == 144);

    const std::string diag = host.formatFrameDiagnostics(rep);
    CHECK(diag.find("resized=1600x900(from 1280x720)") != std::string::npos);
    CHECK(diag.find("displayChanged=1(2560x1440)") != std::string::npos);
    CHECK(diag.find("dpi=144(from 96,scale=1.50)") != std::string::npos);
    CHECK(diag.find(formatDisplaySummaryLine(host.driver().controller().shell().display())) != std::string::npos);

    // Subsequent minimize alone must preserve lastClientWidth/Height and keep prevClientWidth/Height clean.
    const auto minOnly = host.dispatchWindowMessage(
        win32_window_msg::kSize, win32_window_msg::kSizeMinimized, packSize(0, 0));
    CHECK(minOnly.minimized);
    CHECK(host.isMinimized());
    const Win32HostFrameReport minRep = host.stepFrame(1.0 / 120.0, 0.002, noop);
    CHECK(!minRep.displayResized);
    CHECK(minRep.clientWidth == 1600);
    CHECK(minRep.clientHeight == 900);
    CHECK(host.driver().controller().shell().display().width == 1600);
    CHECK(host.driver().controller().shell().display().height == 900);
}

void testSettingsPresetAspectClipResetRevertApplyIniRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());
    CHECK(formatSettingsDiffCompact(model).empty());

    // Apply HighRefreshCompetitive preset, then tweak aspect override and clip planes.
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    model.setAspectOverride(2.39f);
    model.setClipPlanes(0.25f, 3500.0f);
    CHECK(model.isDirty());

    const std::string presetCompact = formatSettingsDiffCompact(model, 4);
    CHECK(!presetCompact.empty());
    CHECK(presetCompact.find("more)") != std::string::npos);
    const std::string presetCountOnly = formatSettingsDiffCompact(model, 0);
    CHECK(presetCountOnly.find("changes") != std::string::npos);

    const std::string fullDiff = formatSettingsDiff(model);
    CHECK(fullDiff.find("display.aspect_override:") != std::string::npos);
    CHECK(fullDiff.find("display.near_clip:") != std::string::npos);
    CHECK(fullDiff.find("display.far_clip:") != std::string::npos);

    // resetWorkingToDefaults() moves working copy to defaults (still dirty vs? Wait: committed is default -> clean).
    model.resetWorkingToDefaults();
    CHECK(!model.isDirty());
    CHECK(formatSettingsDiffCompact(model).empty());

    // Re-apply preset + aspect + clip planes, commit them via apply(), then test resetWorkingToDefaults() -> revert().
    applySettingsPreset(model, ShellSettingsPreset::HighRefreshCompetitive);
    model.setAspectOverride(2.39f);
    model.setClipPlanes(0.25f, 3500.0f);
    CHECK(model.apply(shell));
    CHECK(!model.isDirty());
    CHECK(approxEq(shell.display().aspectOverride, 2.39f, 1e-4f));
    CHECK(approxEq(shell.display().nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(shell.display().farClip, 3500.0f, 1e-3f));

    model.resetWorkingToDefaults();
    CHECK(model.isDirty());
    const std::string resetDiff = formatSettingsDiff(model);
    CHECK(resetDiff.find("display.aspect_override:") != std::string::npos);
    CHECK(resetDiff.find("display.near_clip:") != std::string::npos);
    CHECK(resetDiff.find("display.far_clip:") != std::string::npos);

    // revert() restores committed preset + aspect + clip planes cleanly.
    model.revert();
    CHECK(!model.isDirty());
    CHECK(approxEq(model.working().display.aspectOverride, 2.39f, 1e-4f));
    CHECK(approxEq(model.working().display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(model.working().display.farClip, 3500.0f, 1e-3f));

    // Round-trip through INI serialization & parsing.
    const std::string ini = serializeAppSettings(captureSettings(shell));
    AppSettings parsed{};
    CHECK(parseAppSettings(ini, parsed).ok);
    CHECK(approxEq(parsed.display.aspectOverride, 2.39f, 1e-4f));
    CHECK(approxEq(parsed.display.nearClip, 0.25f, 1e-4f));
    CHECK(approxEq(parsed.display.farClip, 3500.0f, 1e-3f));
    CHECK(parsed.display.refreshHz == 240);
    CHECK(!parsed.display.vsync);
    CHECK(approxEq(parsed.display.verticalFovDegrees, 90.0f, 1e-4f));
    CHECK(!parsed.sensitivity.autoReload);

    AppShell reloaded;
    applySettings(reloaded, parsed);
    SettingsMenuModel reloadedModel(reloaded);
    CHECK(!reloadedModel.isDirty());
    CHECK(appSettingsEquals(reloadedModel.committed(), model.committed()));
}

void testAudioCueHuntRestartedFromDirtyPauseSettingsAndRingEviction() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_restart_dirty";
    entry.selection.title = "Dirty Pause Restart";
    entry.selection.zoneFile = "dirty_restart.zon";
    driver.controller().setCatalog({entry});

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.controller().shell().router().state() == AppState::PauseMenu);

    // Open settings overlay on PauseMenu and dirty working copy.
    CHECK(driver.openSettings());
    driver.settingsModel().setVerticalFovDegrees(88.0f);
    driver.settingsModel().setInvertMouseY(true);
    CHECK(driver.controller().isSettingsOpen());
    CHECK(driver.settingsModel().isDirty());

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);
    auto noop = [](double, const FrameInputSnapshot&) {};

    // Restart hunt directly from PauseMenu while settings overlay is open and dirty.
    CHECK(driver.restartHunt("Restart from dirty pause"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(driver.loader().isActive());
    CHECK(driver.loader().stage() == LoadStage::ZoneGeometry);

    ShellSessionStepReport step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto restartCues = tracker.collectAndRecord(driver, step);

    int closedIdx = -1;
    int enterLoadIdx = -1;
    int huntRestartedIdx = -1;
    int stageAdvIdx = -1;
    for (std::size_t i = 0; i < restartCues.size(); ++i) {
        if (restartCues[i].id == ShellAudioCueId::SettingsClosed && closedIdx < 0) {
            closedIdx = static_cast<int>(i);
        } else if (restartCues[i].id == ShellAudioCueId::StateEnterLoading && enterLoadIdx < 0) {
            enterLoadIdx = static_cast<int>(i);
        } else if (restartCues[i].id == ShellAudioCueId::HuntRestarted && huntRestartedIdx < 0) {
            huntRestartedIdx = static_cast<int>(i);
            CHECK(restartCues[i].detail == "cue_restart_dirty");
        } else if (restartCues[i].id == ShellAudioCueId::LoadStageAdvanced && stageAdvIdx < 0) {
            stageAdvIdx = static_cast<int>(i);
        }
    }
    CHECK(closedIdx >= 0);
    CHECK(enterLoadIdx > closedIdx);
    CHECK(huntRestartedIdx > enterLoadIdx);
    CHECK(stageAdvIdx > huntRestartedIdx);

    // Ring must be strictly bounded to 4 entries.
    CHECK(tracker.history().size() <= 4);

    // Complete load -> LiveHunt -> Pause -> open dirty settings -> restart again to trigger ring eviction.
    CHECK(driver.completeLoad());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, step);
    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history().back().id == ShellAudioCueId::LoadCompleted);

    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    driver.settingsModel().setRefreshHz(144);
    CHECK(driver.settingsModel().isDirty());
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto openCues = tracker.collectAndRecord(driver, step);
    CHECK(openCues.size() >= 2);
    CHECK(openCues[0].id == ShellAudioCueId::SettingsOpened);
    CHECK(openCues[1].id == ShellAudioCueId::StateEnterPauseMenu);
    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history().back().id == ShellAudioCueId::StateEnterPauseMenu);

    CHECK(driver.restartHunt("Second dirty restart"));
    step = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, step);

    CHECK(tracker.history().size() == 4);
    CHECK(tracker.history()[0].id == ShellAudioCueId::SettingsClosed);
    CHECK(tracker.history()[1].id == ShellAudioCueId::StateEnterLoading);
    CHECK(tracker.history()[2].id == ShellAudioCueId::HuntRestarted);
    CHECK(tracker.history()[3].id == ShellAudioCueId::LoadStageAdvanced);

    const std::string formatted = formatShellAudioCueHistory(tracker.history());
    CHECK(formatted.find("SettingsClosed -> StateEnterLoading(Loading) -> HuntRestarted(cue_restart_dirty)") != std::string::npos);
}

void testRawMouseFlagsScaleClampWheelCaptureAndSysKeyKillFocus() {
    using namespace pp::app;

    // 1. computeRawMouseFlags combinations.
    {
        RawMouseRegistrationOptions none{};
        CHECK(computeRawMouseFlags(false, none) == win32_raw_input::kFlagRemove);
        CHECK(computeRawMouseFlags(true, none) == 0u);

        RawMouseRegistrationOptions all{};
        all.disableLegacyMouseMessages = true;
        all.captureMouse = true;
        all.inputSink = true;
        // enable == false always returns RIDEV_REMOVE regardless of option flags.
        CHECK(computeRawMouseFlags(false, all) == win32_raw_input::kFlagRemove);
        CHECK(computeRawMouseFlags(true, all) ==
              (win32_raw_input::kFlagNoLegacy |
               win32_raw_input::kFlagCaptureMouse |
               win32_raw_input::kFlagInputSink));

        RawMouseRegistrationOptions noLegacyOnly{};
        noLegacyOnly.disableLegacyMouseMessages = true;
        CHECK(computeRawMouseFlags(true, noLegacyOnly) == win32_raw_input::kFlagNoLegacy);

        RawMouseRegistrationOptions sinkOnly{};
        sinkOnly.inputSink = true;
        CHECK(computeRawMouseFlags(true, sinkOnly) == win32_raw_input::kFlagInputSink);
    }

    // 2. Raw mouse scale clamping, non-finite rejection, and Win32 count sign flip.
    {
        Win32InputAccumulator acc;
        CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));

        acc.setRawMouseScale(0.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05, 1e-6));
        acc.setRawMouseScale(-3.0f);
        CHECK(approxEq(acc.rawMouseScale(), 0.05, 1e-6));
        acc.setRawMouseScale(50.0f);
        CHECK(approxEq(acc.rawMouseScale(), 10.0, 1e-6));
        acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
        CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));
        acc.setRawMouseScale(std::numeric_limits<float>::infinity());
        CHECK(approxEq(acc.rawMouseScale(), 1.0, 1e-6));

        acc.setRawMouseScale(2.5f);
        acc.addRawMouseDelta(std::numeric_limits<float>::quiet_NaN(),
                             std::numeric_limits<float>::infinity());
        acc.addWin32RawMouseCounts(4, -6); // +X right, +Y up => (4, +6) * 2.5 = (10, 15)
        const RawFrameInput out = acc.consumeFrameInput();
        CHECK(approxEq(out.mouseDeltaX, 10.0, 1e-5));
        CHECK(approxEq(out.mouseDeltaY, 15.0, 1e-5));
    }

    // 3. High-DPI WM_MOUSEWHEEL accumulation across WM_CAPTURECHANGED & WM_SYSKEY* on WM_KILLFOCUS.
    {
        auto packWheel = [](std::int16_t delta) -> std::uintptr_t {
            return static_cast<std::uintptr_t>(
                static_cast<std::uint32_t>(static_cast<std::uint16_t>(delta)) << 16);
        };

        Win32InputAccumulator acc;
        CHECK(acc.handleMessage(win32_msg::kSetFocus, 0, 0));
        CHECK(acc.isFocused());

        // Hold Shift/Ctrl via WM_SYSKEYDOWN and W via WM_KEYDOWN, plus LButton.
        CHECK(acc.handleMessage(win32_msg::kSysKeyDown, 0x10u, 0)); // VK_SHIFT
        CHECK(acc.handleMessage(win32_msg::kSysKeyDown, 0x11u, 0)); // VK_CONTROL
        CHECK(acc.handleMessage(win32_msg::kKeyDown, 'W', 0));
        CHECK(acc.handleMessage(win32_msg::kLButtonDown, 0, 0));
        acc.addWin32RawMouseCounts(10, -5);

        // Two sub-notch ticks (50 + 50 = 100 < 120) accumulate without firing yet.
        CHECK(acc.handleMessage(win32_msg::kMouseWheel, packWheel(50), 0));
        CHECK(acc.handleMessage(win32_msg::kMouseWheel, packWheel(50), 0));
        CHECK(acc.wheelDeltaRemainder() == 100);

        // WM_CAPTURECHANGED clears pointer state (button, raw deltas, wheel remainder)
        // while keeping focus and held keyboard/syskey modifiers intact.
        CHECK(acc.handleMessage(win32_msg::kCaptureChanged, 0, 0));
        CHECK(acc.isFocused());
        CHECK(acc.wheelDeltaRemainder() == 0);
        const RawFrameInput afterCap = acc.consumeFrameInput();
        CHECK(afterCap.focused);
        CHECK(afterCap.hasKey(AppKey::LeftShift));
        CHECK(afterCap.hasKey(AppKey::LeftCtrl));
        CHECK(afterCap.hasKey(AppKey::W));
        CHECK(!afterCap.hasMouse(AppMouseBtn::Left));
        CHECK(!afterCap.hasMouse(AppMouseBtn::WheelUp));
        CHECK(approxEq(afterCap.mouseDeltaX, 0.0, 1e-5));
        CHECK(approxEq(afterCap.mouseDeltaY, 0.0, 1e-5));

        // Release Shift via WM_SYSKEYUP, verify Ctrl remains held, then clear all on WM_KILLFOCUS.
        CHECK(acc.handleMessage(win32_msg::kSysKeyUp, 0x10u, 0));
        const RawFrameInput mid = acc.consumeFrameInput();
        CHECK(!mid.hasKey(AppKey::LeftShift));
        CHECK(mid.hasKey(AppKey::LeftCtrl));
        CHECK(mid.hasKey(AppKey::W));

        CHECK(acc.handleMessage(win32_msg::kMouseWheel, packWheel(-45), 0));
        CHECK(acc.wheelDeltaRemainder() == -45);
        CHECK(acc.handleMessage(win32_msg::kKillFocus, 0, 0));
        CHECK(!acc.isFocused());
        CHECK(acc.wheelDeltaRemainder() == 0);
        const RawFrameInput afterKill = acc.consumeFrameInput();
        CHECK(!afterKill.focused);
        CHECK(!afterKill.hasKey(AppKey::LeftCtrl));
        CHECK(!afterKill.hasKey(AppKey::W));
    }
}

void testHudPauseSettingsFooterAndWeaponSlotBarAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_footer_devices";
    entry.selection.title = "Footer Devices Hunt";
    entry.selection.zoneFile = "footer.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);

    // 1. LiveHunt weaponSlotBarText across KeyboardMouse, Gamepad, and Auto.
    {
        auto& bindings = driver.controller().shell().controls().bindings();
        auto all = bindings.all();
        auto& slot1 = all[static_cast<std::size_t>(AppAction::Slot1)];
        slot1.primaryKey = AppKey::Q;
        slot1.secondaryKey = AppKey::None;
        slot1.mouse = AppMouseBtn::None;
        slot1.pad = AppPadBtn::DPadLeft;

        auto& slot2 = all[static_cast<std::size_t>(AppAction::Slot2)];
        slot2.primaryKey = AppKey::None;
        slot2.secondaryKey = AppKey::None;
        slot2.mouse = AppMouseBtn::None;
        slot2.pad = AppPadBtn::DPadRight;
        bindings.setAll(all);

        const auto vKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(!vKb.weaponSlotBarText.empty());
        CHECK(vKb.weaponSlotBarText.find("[Q] 1") != std::string::npos);
        CHECK(vKb.weaponSlotBarText.find("[Unbound] 2") != std::string::npos);

        const auto vPad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(vPad.weaponSlotBarText.find("[DPadLeft] 1") != std::string::npos);
        CHECK(vPad.weaponSlotBarText.find("[DPadRight] 2") != std::string::npos);

        const auto vAuto = buildShellHudViewState(driver, PromptDeviceFamily::Auto);
        CHECK(vAuto.weaponSlotBarText.find("[Q] 1") != std::string::npos);
        CHECK(vAuto.weaponSlotBarText.find("[DPadRight] 2") != std::string::npos);
    }

    // 2. PauseMenu settings overlay footer across shared vs distinct Pause/Cancel and dirty state.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());

    // Outside LiveHunt, weaponSlotBarText must be empty.
    const auto vClosedPause = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(vClosedPause.weaponSlotBarText.empty());
    CHECK(vClosedPause.hasActivePause);
    CHECK(vClosedPause.settingsOpen);

    // Distinct Pause/Cancel bindings (Esc / Start vs E / East).
    {
        auto& bindings = driver.controller().shell().controls().bindings();
        auto all = bindings.all();
        auto& pauseB = all[static_cast<std::size_t>(AppAction::Pause)];
        pauseB.primaryKey = AppKey::Escape;
        pauseB.pad = AppPadBtn::Start;

        auto& cancelB = all[static_cast<std::size_t>(AppAction::Cancel)];
        cancelB.primaryKey = AppKey::E;
        cancelB.pad = AppPadBtn::East;
        bindings.setAll(all);

        CHECK(driver.controller().shouldSuppressPauseToggle());
        CHECK(!driver.controller().pauseAndCancelShareBinding());

        const auto vKbClean = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(vKbClean.pauseSettingsFooterText.find("[E] Close") != std::string::npos);
        CHECK(vKbClean.pauseSettingsFooterText.find("[Esc] Pause (Suppressed)") != std::string::npos);
        CHECK(vKbClean.pauseSettingsFooterText.find("Apply / Revert") == std::string::npos);

        const auto vPadClean = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(vPadClean.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
        CHECK(vPadClean.pauseSettingsFooterText.find("[Start] Pause (Suppressed)") != std::string::npos);

        // Dirty working copy appends Apply / Revert + compact diff summary.
        driver.settingsModel().setVerticalFovDegrees(85.0f);
        CHECK(driver.settingsModel().isDirty());
        const auto vAutoDirty = buildShellHudViewState(driver, PromptDeviceFamily::Auto);
        CHECK(vAutoDirty.settingsDirty);
        CHECK(vAutoDirty.pauseSettingsFooterText.find("[E] Close") != std::string::npos);
        CHECK(vAutoDirty.pauseSettingsFooterText.find("Apply / Revert (") != std::string::npos);
        CHECK(vAutoDirty.pauseSettingsFooterText.find("cl_fov") != std::string::npos);
    }

    // Shared Pause/Cancel binding (Escape / B) omits Pause (Suppressed).
    {
        auto& bindings = driver.controller().shell().controls().bindings();
        auto all = bindings.all();
        auto& pauseB = all[static_cast<std::size_t>(AppAction::Pause)];
        pauseB.primaryKey = AppKey::Escape;
        pauseB.pad = AppPadBtn::East;

        auto& cancelB = all[static_cast<std::size_t>(AppAction::Cancel)];
        cancelB.primaryKey = AppKey::Escape;
        cancelB.pad = AppPadBtn::East;
        bindings.setAll(all);

        CHECK(driver.controller().shouldSuppressPauseToggle());
        CHECK(driver.controller().pauseAndCancelShareBinding());

        const auto vKbShared = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
        CHECK(vKbShared.pauseSettingsFooterText.find("[Esc] Close") != std::string::npos);
        CHECK(vKbShared.pauseSettingsFooterText.find("Suppressed") == std::string::npos);
        CHECK(vKbShared.pauseSettingsFooterText.find("Apply / Revert") != std::string::npos);

        const auto vPadShared = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
        CHECK(vPadShared.pauseSettingsFooterText.find("[B] Close") != std::string::npos);
        CHECK(vPadShared.pauseSettingsFooterText.find("Suppressed") == std::string::npos);
    }
}

void testFrameLimiterBudgetStatsRollingWindowAndStateBreakdown() {
    using namespace pp::app;

    // 1. Mixed Loading / LiveHunt / PauseMenu spikes at 144 Hz and 240 Hz with rolling 64-frame wrap.
    const int rates[] = {144, 240};
    for (int hz : rates) {
        FrameLimiter limiter(FrameLimiterConfig{hz, false, 0.0015});
        const double target = limiter.targetFrameSeconds();
        Win32FrameBudgetStats stats;

        // Early spike in Loading that will be evicted once >64 newer frames arrive.
        const double earlySpike = target * 4.0;
        stats.record(limiter.evaluate(earlySpike), AppState::Loading);
        stats.record(limiter.evaluate(target * 0.5), AppState::Loading);
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), earlySpike, 1e-9));

        // Push 64 frames across LiveHunt (with one moderate spike) and PauseMenu (all fast).
        const double liveSpike = target * 1.5;
        for (int i = 0; i < 64; ++i) {
            if (i == 10) {
                stats.record(limiter.evaluate(liveSpike), AppState::LiveHunt);
            } else if (i < 32) {
                stats.record(limiter.evaluate(target * 0.6), AppState::LiveHunt);
            } else {
                stats.record(limiter.evaluate(target * 0.2), AppState::PauseMenu);
            }
        }

        // Lifetime counters retain early Loading spike.
        CHECK(stats.totalFrames == 66);
        CHECK(stats.pacedFrames == 66);
        CHECK(stats.overBudgetFrames == 2);
        CHECK(approxEq(stats.maxElapsedSeconds, earlySpike, 1e-9));
        CHECK(approxEq(stats.maxOverBudgetSeconds, earlySpike - target, 1e-9));

        // Rolling 64-frame window evicted early Loading spike.
        CHECK(stats.recentCount == Win32FrameBudgetStats::kRecentWindowSize);
        CHECK(approxEq(stats.worstRecentElapsedSeconds(), liveSpike, 1e-9));
        // 95th percentile of 31 frames at 0.6*t, 32 at 0.2*t, 1 at 1.5*t is 0.6*t.
        CHECK(approxEq(stats.recentPercentileElapsedSeconds(0.95), target * 0.6, 1e-9));

        // Per-state breakdown separates Loading, LiveHunt, and PauseMenu.
        const auto loadingBucket = stats.stateStats(AppState::Loading);
        const auto liveBucket = stats.stateStats(AppState::LiveHunt);
        const auto pauseBucket = stats.stateStats(AppState::PauseMenu);
        CHECK(loadingBucket.pacedFrames == 2 && loadingBucket.overBudgetFrames == 1);
        CHECK(liveBucket.pacedFrames == 32 && liveBucket.overBudgetFrames == 1);
        CHECK(pauseBucket.pacedFrames == 32 && pauseBucket.overBudgetFrames == 0);

        const std::string breakdown = formatWin32StateBudgetBreakdown(stats);
        CHECK(breakdown.find("Loading=1/2(") != std::string::npos);
        CHECK(breakdown.find("LiveHunt=1/32(") != std::string::npos);
        CHECK(breakdown.find("PauseMenu=0/32(") != std::string::npos);

        const std::string summary = formatWin32FrameBudgetStats(stats);
        CHECK(summary.find("budget=2/66(") != std::string::npos);
        CHECK(summary.find("p95=") != std::string::npos);

        stats.reset();
        CHECK(stats.totalFrames == 0 && stats.recentCount == 0);
        CHECK(stats.worstRecentElapsedSeconds() == 0.0);
        CHECK(stats.recentPercentileElapsedSeconds(0.95) == 0.0);
        CHECK(formatWin32StateBudgetBreakdown(stats) == "none");
        CHECK(formatWin32FrameBudgetStats(stats) == "budget=off");
    }

    // 2. AppShellWin32Host::resetBudgetStats() clears live host stats.
    {
        AppShellWin32Host host;
        DisplayConfig disp = host.driver().controller().shell().display();
        disp.refreshHz = 240;
        disp.vsync = false;
        host.driver().controller().shell().setDisplay(disp);
        host.frameLimiter().configureFromDisplay(disp, 240);
        auto noop = [](double, const FrameInputSnapshot&) {};

        host.stepFrame(1.0 / 240.0, 0.01, noop);
        CHECK(host.budgetStats().pacedFrames == 1);
        CHECK(host.budgetStats().overBudgetFrames == 1);
        host.resetBudgetStats();
        CHECK(host.budgetStats().pacedFrames == 0);
        CHECK(host.formatBudgetSummary() == "budget=off");
    }
}

void testWin32CoalescedDisplayDpiAndMinimizeRestoreDiagnostics() {
    using namespace pp::app;

    AppShellWin32Host host;
    const char* argv[] = {"app_shell", "--width", "1280", "--height", "720", "--refresh", "144", "--no-vsync"};
    const auto start = host.startup(8, argv);
    CHECK(start.ok && !start.exitEarly);
    CHECK(host.windowDpi() == kWin32DefaultDpi);
    CHECK(approxEq(host.windowDpiScale(), 1.0f, 1e-4f));
    CHECK(!host.isMinimized());

    auto makeSizeLParam = [](int w, int h) -> std::intptr_t {
        return static_cast<std::intptr_t>(
            (static_cast<std::uint32_t>(h) << 16) | (static_cast<std::uint32_t>(w) & 0xFFFFu));
    };
    auto makeDpiWParam = [](int dpiX, int dpiY) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(
            (static_cast<std::uint32_t>(dpiY) << 16) | (static_cast<std::uint32_t>(dpiX) & 0xFFFFu));
    };

    // Coalesce WM_DISPLAYCHANGE, multiple WM_DPICHANGED, and WM_SIZE (minimize + double restore)
    // within a single frame before stepFrame().
    const auto dispRes = host.dispatchWindowMessage(win32_window_msg::kDisplayChange, 32, makeSizeLParam(1920, 1080));
    CHECK(dispRes.displayChanged);

    const auto dpi1 = host.dispatchWindowMessage(win32_window_msg::kDpiChanged, makeDpiWParam(144, 144), 0);
    CHECK(dpi1.dpiChanged && dpi1.dpiX == 144);
    CHECK(host.windowDpi() == 144);
    CHECK(approxEq(host.windowDpiScale(), 1.5f, 1e-4f));

    const auto dpi2 = host.dispatchWindowMessage(win32_window_msg::kDpiChanged, makeDpiWParam(192, 192), 0);
    CHECK(dpi2.dpiChanged && dpi2.dpiX == 192);
    CHECK(host.windowDpi() == 192);
    CHECK(approxEq(host.windowDpiScale(), 2.0f, 1e-4f));

    // Minimize must not clobber the active client size (1280x720).
    const auto minRes = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeMinimized, makeSizeLParam(0, 0));
    CHECK(minRes.sizeChanged && minRes.minimized);
    CHECK(host.isMinimized());
    CHECK(host.driver().controller().shell().display().width == 1280);
    CHECK(host.driver().controller().shell().display().height == 720);

    // First restore (1600x900) records prevClient=1280x720; second restore (2560x1440) must preserve it.
    const auto res1 = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, makeSizeLParam(1600, 900));
    CHECK(res1.sizeChanged && !res1.minimized);
    CHECK(!host.isMinimized());

    const auto res2 = host.dispatchWindowMessage(win32_window_msg::kSize, win32_window_msg::kSizeRestored, makeSizeLParam(2560, 1440));
    CHECK(res2.sizeChanged && !res2.minimized);

    auto noop = [](double, const FrameInputSnapshot&) {};
    const auto report = host.stepFrame(1.0 / 144.0, 0.004, noop);
    CHECK(report.displayResized);
    CHECK(report.prevClientWidth == 1280 && report.prevClientHeight == 720);
    CHECK(report.clientWidth == 2560 && report.clientHeight == 1440);
    CHECK(report.displayChanged);
    CHECK(report.displayChangeWidth == 1920 && report.displayChangeHeight == 1080);
    CHECK(report.dpiChanged);
    CHECK(report.prevDpi == 96 && report.dpiX == 192 && report.dpiY == 192);

    const std::string diag = host.formatFrameDiagnostics(report);
    CHECK(diag.find("resized=2560x1440(from 1280x720)") != std::string::npos);
    CHECK(diag.find("displayChanged=1(1920x1080)") != std::string::npos);
    CHECK(diag.find("dpi=192(from 96,scale=2.00)") != std::string::npos);
    CHECK(diag.find("res=2560x1440@144Hz") != std::string::npos);

    // Next frame clears all coalesced single-frame flags.
    const auto next = host.stepFrame(1.0 / 144.0, 0.004, noop);
    CHECK(!next.displayResized);
    CHECK(!next.displayChanged);
    CHECK(!next.dpiChanged);
}

void testCliPresetOverridesOverPartialMalformedIniAndFailedParsePreserves() {
    using namespace pp::app;

    const std::filesystem::path iniPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_cli_preset_partial.ini";
    {
        std::ofstream out(iniPath);
        out << "[display]\n";
        out << "width = 1600\n";
        out << "height = not_a_number\n";
        out << "refresh_hz = 60\n";
        out << "mode = ExclusiveFullscreen\n";
        out << "cl_fov = 55.0\n";
        out << "this_line_has_no_equals\n";
        out << "[controls]\n";
        out << "mouse_yaw_deg_per_count = 0.25\n";
    }
    const std::string iniStr = iniPath.string();

    // 1. Valid --preset + CLI overrides take precedence over partial/malformed INI.
    {
        ShellHostSession session;
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "high_refresh_competitive",
            "--mode", "windowed",
            "--refresh", "240",
            "--fov", "82",
            "--fps-cap", "240"
        };
        const auto res = initializeShellHost(session, 13, argv);
        CHECK(res.ok && !res.exitEarly);
        CHECK(res.loadedSettings);
        CHECK(res.effectivePreset == ShellSettingsPreset::HighRefreshCompetitive);
        CHECK(res.effectiveFpsCap == 240);

        const DisplayConfig& disp = session.controller.shell().display();
        CHECK(disp.mode == DisplayMode::Windowed);
        CHECK(disp.refreshHz == 240);
        CHECK(approxEq(disp.verticalFovDegrees, 82.0f, 1e-3f));

        CHECK(res.startupSummary.find("preset=high_refresh_competitive") != std::string::npos);
        CHECK(res.startupSummary.find("mode=Windowed") != std::string::npos);
        CHECK(res.startupSummary.find("@240Hz") != std::string::npos);
        CHECK(res.startupSummary.find("fov=82.0") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
    }

    // 2. Failed parse never mutates pre-existing display config or fpsCap.
    {
        DisplayConfig disp{};
        disp.width = 1920;
        disp.height = 1080;
        disp.refreshHz = 144;
        disp.mode = DisplayMode::BorderlessFullscreen;
        disp.verticalFovDegrees = 74.0f;
        int fpsCap = 120;

        const char* badArgv[] = {"app_shell", "--width", "2560", "--fov", "999"};
        const ShellCliArgs badArgs = parseShellCliArgs(5, badArgv);
        CHECK(!badArgs.ok);
        applyCliOverrides(badArgs, disp, fpsCap);
        CHECK(disp.width == 1920 && disp.height == 1080);
        CHECK(disp.refreshHz == 144);
        CHECK(approxEq(disp.verticalFovDegrees, 74.0f, 1e-3f));
        CHECK(fpsCap == 120);

        ShellHostSession session;
        const char* badPresetArgv[] = {"app_shell", "--settings", iniStr.c_str(), "--preset", "invalid_preset"};
        const auto badRes = initializeShellHost(session, 5, badPresetArgv);
        CHECK(!badRes.ok && badRes.exitEarly && !badRes.message.empty());
    }

    // 3. Invalid --contract without --sss fails early while still populating startupSummary.
    {
        ShellHostSession session;
        const char* argv[] = {
            "app_shell",
            "--settings", iniStr.c_str(),
            "--preset", "controller_couch",
            "--contract", "missing_contract"
        };
        const auto res = initializeShellHost(session, 7, argv);
        CHECK(!res.ok && res.exitEarly);
        CHECK(res.message.find("without a loaded --sss catalog") != std::string::npos);
        CHECK(res.startupSummary.find("preset=controller_couch") != std::string::npos);
        CHECK(res.startupSummary.find("settings=loaded") != std::string::npos);
    }

    std::error_code ec;
    std::filesystem::remove(iniPath, ec);
}

void testFieldSessionBridgeEdgesAndWeaponGatingAcrossDynamicRefreshWithFocusLoss() {
    using namespace pp::app;

    auto flatSampler = [](float, float) noexcept -> pp::GroundSample {
        pp::GroundSample s{};
        s.valid = true;
        s.groundY = 0.0f;
        s.hasNormal = true;
        s.normal = pp::Point{0.0f, 1.0f, 0.0f};
        return s;
    };

    auto makeSessionConfig = []() -> pp::FieldSessionConfig {
        pp::FieldSessionConfig sCfg{};
        sCfg.mission.missionId = "edge_refresh_01";
        pp::FieldObjectiveSpec obj{};
        obj.id = "obj_edge";
        obj.targetCount = 1u;
        obj.reward = 100;
        sCfg.mission.objectives.push_back(obj);
        return sCfg;
    };

    auto setupLiveShell = [](AppShell& shell) {
        ContractSelection sel{};
        sel.contractId = "edge_refresh_01";
        sel.title = "Edge Refresh Test";
        sel.zoneFile = "flat.zon";
        CHECK(shell.router().selectContract(sel) == TransitionResult::Ok);
        CHECK(shell.router().startLoad() == TransitionResult::Ok);
        CHECK(shell.router().completeLoad() == TransitionResult::Ok);
        CHECK(shell.router().state() == AppState::LiveHunt);
    };

    // 1. Direct toFieldWeaponInput gating when snap.released or !focused.
    {
        FrameInputSnapshot snap{};
        snap.primaryFire = true;
        snap.secondaryAim = true;
        snap.reloadPressed = true;
        snap.released = false;

        const auto active = toFieldWeaponInput(snap, true, 1.5f);
        CHECK(active.fireHeld && active.aimHeld && active.reloadHeld && active.focused);
        CHECK(approxEq(active.zoomDelta, 1.5f, 1e-5f));

        const auto unfocused = toFieldWeaponInput(snap, false, 1.5f);
        CHECK(!unfocused.fireHeld && !unfocused.aimHeld && !unfocused.reloadHeld && !unfocused.focused);
        CHECK(unfocused.zoomDelta == 0.0f);

        snap.released = true;
        const auto released = toFieldWeaponInput(snap, true, 1.5f);
        CHECK(!released.fireHeld && !released.aimHeld && !released.reloadHeld && !released.focused);
        CHECK(released.zoomDelta == 0.0f);
    }

    // 2. Single-consumption look delta across 3 fixed steps at 60 Hz, compared against 1-step baseline.
    AppShell shell3;
    AppShell shell1;
    setupLiveShell(shell3);
    setupLiveShell(shell1);
    pp::GroundWalkState walk3{};
    pp::GroundWalkState walk1{};
    pp::FieldSession session3(makeSessionConfig());
    pp::FieldSession session1(makeSessionConfig());
    {
        RawFrameInput raw{};
        raw.focused = true;
        raw.mouseDeltaX = 12.0f;
        raw.setMouse(AppMouseBtn::Left, true);
        raw.setKey(AppKey::R, true);

        const auto r3 = advanceAppShellWithFieldSession(
            shell3, walk3, session3, 3.0 / 60.0, raw, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        const auto r1 = advanceAppShellWithFieldSession(
            shell1, walk1, session1, 1.0 / 60.0, raw, flatSampler, pp::GroundWalkConfig{}, false, false, 1.0f);
        CHECK(r3.frame.stepsExecuted == 3);
        CHECK(r1.frame.stepsExecuted == 1);
        CHECK(r3.walkedThisFrame && r3.steppedSessionThisFrame);
        CHECK(approxEq(walk3.yaw, walk1.yaw, 1e-4f));
    }

    // 3. Dynamic refresh switch to 144 Hz + focus loss drops look/weapon deltas.
    {
        DisplayConfig disp = shell3.display();
        disp.refreshHz = 144;
        shell3.setDisplay(disp);
        const float yawBefore = walk3.yaw;
        const float pitchBefore = walk3.pitch;

        RawFrameInput lost{};
        lost.focused = false;
        lost.mouseDeltaX = 40.0f;
        lost.mouseDeltaY = -20.0f;
        lost.setMouse(AppMouseBtn::Left, true);
        lost.setMouse(AppMouseBtn::Right, true);
        lost.setKey(AppKey::R, true);

        const auto rLost = advanceAppShellWithFieldSession(
            shell3, walk3, session3, 1.0 / 144.0, lost, flatSampler, pp::GroundWalkConfig{}, false, false, 2.0f);
        CHECK(rLost.frame.inputReleased);
        CHECK(approxEq(walk3.yaw, yawBefore, 1e-6f));
        CHECK(approxEq(walk3.pitch, pitchBefore, 1e-6f));
        CHECK(!rLost.walkedThisFrame);
    }

    // 4. Dynamic refresh switch to 240 Hz + focus restore re-enables clean stepping & alpha bounds.
    {
        DisplayConfig disp = shell3.display();
        disp.refreshHz = 240;
        shell3.setDisplay(disp);
        const float yawBefore = walk3.yaw;

        RawFrameInput regained{};
        regained.focused = true;
        regained.mouseDeltaX = 10.0f;
        regained.setMouse(AppMouseBtn::Left, true);

        // First 240 Hz tick (~4.16ms) accumulates alpha without stepping yet (fixed step = 1/60s).
        const auto rAccum = advanceAppShellWithFieldSession(
            shell3, walk3, session3, 1.0 / 240.0, regained, flatSampler);
        CHECK(!rAccum.frame.inputReleased);
        CHECK(rAccum.frame.interpolationAlpha >= 0.0 && rAccum.frame.interpolationAlpha < 1.0);

        // Next 4 ticks at 240 Hz guarantee at least one fixed step executes with live look delta.
        bool stepped = rAccum.walkedThisFrame;
        for (int i = 0; i < 4; ++i) {
            RawFrameInput move{};
            move.focused = true;
            move.mouseDeltaX = 5.0f;
            const auto r = advanceAppShellWithFieldSession(
                shell3, walk3, session3, 1.0 / 240.0, move, flatSampler);
            stepped = stepped || r.walkedThisFrame;
        }
        CHECK(stepped);
        CHECK(std::fabs(walk3.yaw - yawBefore) > 1e-4f);
    }
}

void testAudioCueBoundedRingLoadFailureRetryAndDirtyPauseRestart() {
    using namespace pp::app;

    auto noop = [](double, const FrameInputSnapshot&) {};

    ShellSessionDriver driver;
    driver.setAutoBeginLoadOnEnter(false);

    ContractCatalogEntry entry{};
    entry.selection.contractId = "cue_retry_01";
    entry.selection.title = "Cue Retry Hunt";
    entry.selection.zoneFile = "retry.zon";
    driver.controller().setCatalog({entry});
    CHECK(driver.controller().selectCatalogContractByIndex(0));

    ShellAudioCueTracker tracker;
    tracker.setMaxHistory(4);
    tracker.reset(driver);
    CHECK(tracker.maxHistory() == 4);
    CHECK(tracker.history().empty());

    // Enter Loading from ContractBriefing without auto-begin.
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    const auto enterLoadStep = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    const auto enterLoadCues = tracker.collectAndRecord(driver, enterLoadStep);
    CHECK(!enterLoadCues.empty());
    CHECK(enterLoadCues.back().id == ShellAudioCueId::StateEnterLoading);

    // Multi-stage load: ZoneGeometry -> CatalogAssets -> fail back to ContractBriefing.
    CHECK(driver.beginLoad("Loading zone"));
    auto s1 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto c1 = tracker.collectAndRecord(driver, s1);
    CHECK(!c1.empty() && c1.back().id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(c1.back().loadStage == LoadStage::ZoneGeometry);

    CHECK(driver.loader().advanceStage(driver.controller()));
    auto s2 = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto c2 = tracker.collectAndRecord(driver, s2);
    CHECK(!c2.empty() && c2.back().id == ShellAudioCueId::LoadStageAdvanced);
    CHECK(c2.back().loadStage == LoadStage::CatalogAssets);

    CHECK(driver.failLoad("missing catalog asset"));
    CHECK(driver.controller().shell().router().state() == AppState::ContractBriefing);
    auto sFail = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto cFail = tracker.collectAndRecord(driver, sFail);
    bool sawBriefing = false;
    bool sawLoadFailed = false;
    for (const auto& ev : cFail) {
        if (ev.id == ShellAudioCueId::StateEnterBriefing) sawBriefing = true;
        if (ev.id == ShellAudioCueId::LoadFailed) {
            sawLoadFailed = true;
            CHECK(ev.detail == "missing catalog asset");
        }
    }
    CHECK(sawBriefing && sawLoadFailed);
    CHECK(tracker.history().size() <= 4);

    // Retry load to completion -> LiveHunt.
    CHECK(driver.controller().activateMenuItemId("start_hunt"));
    CHECK(driver.beginLoad("Retrying zone"));
    auto sRetry = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sRetry);
    CHECK(driver.loader().advanceStage(driver.controller())); // CatalogAssets
    CHECK(driver.loader().advanceStage(driver.controller())); // SessionEntities
    CHECK(driver.loader().advanceStage(driver.controller())); // Finalize
    CHECK(driver.completeLoad());
    CHECK(driver.controller().shell().router().state() == AppState::LiveHunt);
    auto sLive = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto cLive = tracker.collectAndRecord(driver, sLive);
    bool sawLive = false;
    bool sawCompleted = false;
    for (const auto& ev : cLive) {
        if (ev.id == ShellAudioCueId::StateEnterLiveHunt) sawLive = true;
        if (ev.id == ShellAudioCueId::LoadCompleted) sawCompleted = true;
    }
    CHECK(sawLive && sawCompleted);
    CHECK(tracker.history().size() == 4);

    // Pause -> open settings -> dirty edit -> restartHunt() clears dirty overlay and emits HuntRestarted.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    auto sPause = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sPause);
    CHECK(driver.openSettings());
    auto sOpen = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    tracker.collectAndRecord(driver, sOpen);
    driver.settingsModel().setVerticalFovDegrees(84.0f);
    CHECK(driver.settingsModel().isDirty());

    CHECK(driver.restartHunt());
    CHECK(driver.controller().shell().router().state() == AppState::Loading);
    CHECK(!driver.controller().isSettingsOpen());
    CHECK(!driver.settingsModel().isDirty());
    CHECK(approxEq(driver.controller().shell().display().verticalFovDegrees, 60.0f, 1e-3f));

    auto sRestart = driver.advanceFrame(1.0 / 60.0, RawFrameInput{}, noop);
    auto cRestart = tracker.collectAndRecord(driver, sRestart);
    bool sawRestarted = false;
    bool sawClosed = false;
    for (const auto& ev : cRestart) {
        if (ev.id == ShellAudioCueId::SettingsClosed) sawClosed = true;
        if (ev.id == ShellAudioCueId::HuntRestarted) {
            sawRestarted = true;
            CHECK(ev.detail == "cue_retry_01");
        }
    }
    CHECK(sawClosed && sawRestarted);

    // Ring must stay strictly bounded to maxHistory = 4 and keep the most recent HuntRestarted cue.
    CHECK(tracker.history().size() == 4);
    bool ringHasRestart = false;
    for (const auto& ev : tracker.history()) {
        if (ev.id == ShellAudioCueId::HuntRestarted) ringHasRestart = true;
    }
    CHECK(ringHasRestart);
    const std::string formatted = formatShellAudioCueHistory(tracker.history(), true);
    CHECK(formatted.find("HuntRestarted(cue_retry_01)") != std::string::npos);
}

void testSettingsRebindConflictClearingAcrossWeaponSlotsAndSharedBindingsIniRoundTrip() {
    using namespace pp::app;

    AppShell shell;
    // Configure intentional shared Pause/Cancel binding on Escape via setAll.
    auto sharedBindings = shell.controls().bindings().all();
    auto& pauseBind = sharedBindings[static_cast<std::size_t>(AppAction::Pause)];
    auto& cancelBind = sharedBindings[static_cast<std::size_t>(AppAction::Cancel)];
    pauseBind.primaryKey = AppKey::Escape;
    pauseBind.secondaryKey = AppKey::None;
    cancelBind.primaryKey = AppKey::Escape;
    cancelBind.secondaryKey = AppKey::None;
    shell.controls().bindings().setAll(sharedBindings);

    SettingsMenuModel model(shell);
    CHECK(!model.isDirty());

    // Rebind Slot1 to Digit2 (conflicts with Slot2 primary key).
    const auto kRep = model.rebindKeyWithReport(AppAction::Slot1, AppKey::Digit2, false);
    CHECK(kRep.ok && kRep.hadConflict());
    bool sawSlot2Conflict = false;
    for (const auto& c : kRep.conflicts) {
        if (c.action == AppAction::Slot2 && c.slot == SettingsRebindSlot::PrimaryKey) {
            sawSlot2Conflict = true;
        }
    }
    CHECK(sawSlot2Conflict);
    CHECK(model.isDirty());

    // Conflict clearing must have removed Digit2 from Slot2.
    const auto& slot1 = model.working().bindings[static_cast<std::size_t>(AppAction::Slot1)];
    const auto& slot2 = model.working().bindings[static_cast<std::size_t>(AppAction::Slot2)];
    CHECK(slot1.primaryKey == AppKey::Digit2);
    CHECK(slot2.primaryKey == AppKey::None);

    // Apply preset on top of dirty edits, then revert back to committed shared Pause/Cancel state.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.isDirty());
    CHECK(model.working().display.vsync);
    CHECK(approxEq(model.working().display.verticalFovDegrees, 68.0f, 1e-3f));

    model.revert();
    CHECK(!model.isDirty());
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::Escape);
    CHECK(model.working().bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey == AppKey::Escape);

    // Re-apply preset + explicit weapon slot rebinds, commit, and INI round-trip.
    applySettingsPreset(model, ShellSettingsPreset::ControllerCouch);
    CHECK(model.rebindKeyWithReport(AppAction::Slot1, AppKey::Digit2, false).hadConflict());
    const auto kClean = model.rebindKeyWithReport(AppAction::Slot6, AppKey::Digit1, false);
    CHECK(kClean.ok && !kClean.hadConflict());
    const auto mRep = model.rebindMouseWithReport(AppAction::Slot3, AppMouseBtn::Middle);
    CHECK(mRep.ok && mRep.hadConflict());
    const auto pRep = model.rebindPadWithReport(AppAction::Slot4, AppPadBtn::DPadUp);
    CHECK(pRep.ok && pRep.hadConflict());

    CHECK(model.apply(shell));
    CHECK(!model.isDirty());

    const AppSettings captured = captureSettings(shell);
    CHECK(captured.bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::Escape);
    CHECK(captured.bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey == AppKey::Escape);
    CHECK(captured.bindings[static_cast<std::size_t>(AppAction::Slot6)].primaryKey == AppKey::Digit1);
    CHECK(captured.bindings[static_cast<std::size_t>(AppAction::Slot3)].mouse == AppMouseBtn::Middle);
    CHECK(captured.bindings[static_cast<std::size_t>(AppAction::Slot4)].pad == AppPadBtn::DPadUp);

    const std::filesystem::path iniPath =
        std::filesystem::temp_directory_path() / "pp_app_shell_shared_bindings_rt.ini";
    CHECK(saveAppSettingsFile(iniPath.string(), captured));

    AppSettings loaded{};
    const auto loadRes = loadAppSettingsFile(iniPath.string(), loaded);
    CHECK(loadRes.ok && loadRes.malformedLines == 0);
    CHECK(loaded.display.vsync);
    CHECK(approxEq(loaded.display.verticalFovDegrees, 68.0f, 1e-3f));
    CHECK(loaded.bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey == AppKey::Escape);
    CHECK(loaded.bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey == AppKey::Escape);
    CHECK(loaded.bindings[static_cast<std::size_t>(AppAction::Slot6)].primaryKey == AppKey::Digit1);
    CHECK(loaded.bindings[static_cast<std::size_t>(AppAction::Slot3)].mouse == AppMouseBtn::Middle);
    CHECK(loaded.bindings[static_cast<std::size_t>(AppAction::Slot4)].pad == AppPadBtn::DPadUp);

    // Apply loaded settings to a fresh shell and verify shared bindings survive via setAll().
    AppShell fresh;
    applySettings(fresh, loaded);
    CHECK(fresh.controls().bindings().get(AppAction::Pause).primaryKey == AppKey::Escape);
    CHECK(fresh.controls().bindings().get(AppAction::Cancel).primaryKey == AppKey::Escape);
    CHECK(fresh.controls().bindings().get(AppAction::Slot6).primaryKey == AppKey::Digit1);
    CHECK(fresh.controls().bindings().get(AppAction::Slot3).mouse == AppMouseBtn::Middle);
    CHECK(fresh.controls().bindings().get(AppAction::Slot4).pad == AppPadBtn::DPadUp);

    std::error_code ec;
    std::filesystem::remove(iniPath, ec);
}

void testWin32DisplayTieBreaksNegativeMonitorFallbackAndShutdownStates() {
    using namespace pp::app;

    // 1. chooseClosestDisplayMode exact-res vs refresh delta, refresh tie-break, bpp tie-break, <16bpp rejection.
    {
        DisplayModeDesc best{};
        const std::vector<DisplayModeDesc> modes{
            {1920, 1080, 144, 8},  // rejected (<16 bpp)
            {1920, 1080, 60, 32},  // exact res
            {1920, 1072, 144, 32}, // 8px off res, exact refresh
        };
        CHECK(chooseClosestDisplayMode(modes, 1920, 1080, 144, best));
        CHECK(best.width == 1920 && best.height == 1080 && best.refreshHz == 60 && best.bitsPerPixel == 32);

        const std::vector<DisplayModeDesc> refreshTie{
            {2560, 1440, 120, 32},
            {2560, 1440, 168, 32},
        };
        CHECK(chooseClosestDisplayMode(refreshTie, 2560, 1440, 144, best));
        CHECK(best.refreshHz == 168);

        const std::vector<DisplayModeDesc> bppTie{
            {1280, 720, 120, 16},
            {1280, 720, 120, 32},
        };
        CHECK(chooseClosestDisplayMode(bppTie, 1280, 720, 120, best));
        CHECK(best.bitsPerPixel == 32);

        const std::vector<DisplayModeDesc> onlyLowBpp{
            {1920, 1080, 60, 8},
            {1920, 1080, 120, 15},
        };
        CHECK(!chooseClosestDisplayMode(onlyLowBpp, 1920, 1080, 60, best));
    }

    // 2. Negative-origin multi-monitor computeWindowRect fallback order.
    {
        DisplayConfig windowed{};
        windowed.mode = DisplayMode::Windowed;
        windowed.width = 1280;
        windowed.height = 720;

        DisplayConfig borderless = windowed;
        borderless.mode = DisplayMode::BorderlessFullscreen;

        const RectPx leftBounds{-1920, 0, 0, 1080};
        const RectPx leftWork{-1920, 40, 0, 1040};
        const RectPx invalid{0, 0, 0, 0};

        // Windowed uses valid workArea centered on negative-origin monitor.
        const RectPx w1 = computeWindowRect(windowed, leftWork, leftBounds);
        CHECK(w1.left == -1600 && w1.top == 180 && w1.width() == 1280 && w1.height() == 720);

        // Windowed falls back to monitorBounds when workArea is invalid.
        const RectPx w2 = computeWindowRect(windowed, invalid, leftBounds);
        CHECK(w2.left == -1600 && w2.top == 180 && w2.width() == 1280 && w2.height() == 720);

        // Windowed falls back to {0, 0, width, height} when both rects are invalid.
        const RectPx w3 = computeWindowRect(windowed, invalid, invalid);
        CHECK(w3.left == 0 && w3.top == 0 && w3.width() == 1280 && w3.height() == 720);

        // Borderless prefers monitorBounds, then workArea, then {0, 0, width, height}.
        const RectPx b1 = computeWindowRect(borderless, leftWork, leftBounds);
        CHECK(b1.left == -1920 && b1.top == 0 && b1.width() == 1920 && b1.height() == 1080);
        const RectPx b2 = computeWindowRect(borderless, leftWork, invalid);
        CHECK(b2.left == -1920 && b2.top == 40 && b2.width() == 1920 && b2.height() == 1000);
        const RectPx b3 = computeWindowRect(borderless, invalid, invalid);
        CHECK(b3.left == 0 && b3.top == 0 && b3.width() == 1280 && b3.height() == 720);
    }

    // 3. AppShellWin32Host::formatShutdownSummary across saved / failed / skipped states.
    {
        AppShellWin32Host host;
        DisplayConfig disp = host.driver().controller().shell().display();
        disp.width = 1920;
        disp.height = 1080;
        disp.refreshHz = 144;
        host.driver().controller().shell().setDisplay(disp);

        // Empty settingsPath -> always "skipped".
        host.hostSession().startup.settingsPath.clear();
        CHECK(host.formatShutdownSummary(true, true).find("settings=skipped") != std::string::npos);
        CHECK(host.formatShutdownSummary(false, true).find("settings=skipped") != std::string::npos);

        // Non-empty settingsPath: saved / failed / skipped based on persistRequested & savedSettings.
        host.hostSession().startup.settingsPath = "dummy_settings.ini";
        const std::string savedLine = host.formatShutdownSummary(true, true);
        const std::string failedLine = host.formatShutdownSummary(false, true);
        const std::string skippedLine = host.formatShutdownSummary(true, false);
        CHECK(savedLine.find("shutdown settings=saved ") != std::string::npos);
        CHECK(savedLine.find("res=1920x1080@144Hz") != std::string::npos);
        CHECK(failedLine.find("shutdown settings=failed ") != std::string::npos);
        CHECK(skippedLine.find("shutdown settings=skipped ") != std::string::npos);
    }
}

void testHudStatusPauseFooterAndWeaponBarReboundAspectClipAcrossDevices() {
    using namespace pp::app;

    ShellSessionDriver driver;
    ContractCatalogEntry entry{};
    entry.selection.contractId = "hud_rebound_01";
    entry.selection.title = "Rebound Aspect Hunt";
    entry.selection.zoneFile = "cretaceous13.zon";
    driver.controller().setCatalog({entry});

    // Rebind Pause/Cancel to distinct keyboard & gamepad bindings and customize weapon slots.
    auto bindings = driver.controller().shell().controls().bindings().all();
    bindings[static_cast<std::size_t>(AppAction::Pause)].primaryKey = AppKey::M;
    bindings[static_cast<std::size_t>(AppAction::Pause)].secondaryKey = AppKey::None;
    bindings[static_cast<std::size_t>(AppAction::Pause)].pad = AppPadBtn::Back;
    bindings[static_cast<std::size_t>(AppAction::Cancel)].primaryKey = AppKey::Q;
    bindings[static_cast<std::size_t>(AppAction::Cancel)].secondaryKey = AppKey::None;
    bindings[static_cast<std::size_t>(AppAction::Cancel)].pad = AppPadBtn::East;
    bindings[static_cast<std::size_t>(AppAction::Slot1)].primaryKey = AppKey::Digit2;
    bindings[static_cast<std::size_t>(AppAction::Slot1)].pad = AppPadBtn::DPadLeft;
    bindings[static_cast<std::size_t>(AppAction::Slot2)].primaryKey = AppKey::Digit1;
    bindings[static_cast<std::size_t>(AppAction::Slot2)].pad = AppPadBtn::DPadRight;
    bindings[static_cast<std::size_t>(AppAction::Slot5)].primaryKey = AppKey::None;
    bindings[static_cast<std::size_t>(AppAction::Slot5)].secondaryKey = AppKey::None;
    bindings[static_cast<std::size_t>(AppAction::Slot5)].mouse = AppMouseBtn::None;
    bindings[static_cast<std::size_t>(AppAction::Slot5)].pad = AppPadBtn::None;
    driver.controller().shell().controls().bindings().setAll(bindings);

    CHECK(driver.controller().selectCatalogContractByIndex(0));
    CHECK(driver.activateMenuItemId("start_hunt"));
    CHECK(driver.completeLoad());

    // LiveHunt weapon bar reflects rebound keys/pad buttons and Unbound slot 5.
    const auto liveKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(liveKb.weaponSlotHints.size() == 6);
    CHECK(liveKb.weaponSlotBarText.find("[2] 1") != std::string::npos);
    CHECK(liveKb.weaponSlotBarText.find("[1] 2") != std::string::npos);
    CHECK(liveKb.weaponSlotBarText.find("[Unbound] 5") != std::string::npos);
    CHECK(formatShellHudStatusLine(liveKb).find("state=LiveHunt") != std::string::npos);

    const auto livePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    CHECK(livePad.weaponSlotBarText.find("[DPadLeft] 1") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[DPadRight] 2") != std::string::npos);
    CHECK(livePad.weaponSlotBarText.find("[Unbound] 5") != std::string::npos);

    // Enter PauseMenu, open settings, and edit aspect override + clip planes.
    CHECK(driver.controller().shell().router().requestPause() == TransitionResult::Ok);
    driver.controller().syncAfterExternalTransition();
    CHECK(driver.openSettings());
    driver.settingsModel().setAspectOverride(2.39f);
    driver.settingsModel().setClipPlanes(0.5f, 4500.0f);

    const auto pauseKb = buildShellHudViewState(driver, PromptDeviceFamily::KeyboardMouse);
    CHECK(pauseKb.hasActivePause && pauseKb.settingsOpen && pauseKb.settingsDirty);
    CHECK(pauseKb.pauseToggleSuppressed);
    CHECK(!pauseKb.pauseAndCancelShareBinding);
    CHECK(pauseKb.settingsDiffSummary.find("display.aspect_override:") != std::string::npos);
    CHECK(pauseKb.settingsDiffSummary.find("display.near_clip:") != std::string::npos);
    CHECK(pauseKb.settingsDiffSummary.find("display.far_clip:") != std::string::npos);

    const std::string footerKb = formatPauseSettingsFooter(pauseKb);
    CHECK(footerKb.find("[Q] Close") != std::string::npos);
    CHECK(footerKb.find("[M] Pause (Suppressed)") != std::string::npos);
    CHECK(footerKb.find("Apply / Revert") != std::string::npos);
    CHECK(footerKb.find("display.aspect_override:") != std::string::npos);
    CHECK(footerKb.find("display.near_clip:") != std::string::npos);
    CHECK(footerKb.find("display.far_clip:") != std::string::npos);

    const std::string statusKb = formatShellHudStatusLine(pauseKb);
    CHECK(statusKb.find("settings=open/dirty") != std::string::npos);
    CHECK(statusKb.find("pending=[") != std::string::npos);
    CHECK(statusKb.find("display.aspect_override:") != std::string::npos);
    CHECK(statusKb.find("display.near_clip:") != std::string::npos);
    CHECK(statusKb.find("display.far_clip:") != std::string::npos);

    const auto pausePad = buildShellHudViewState(driver, PromptDeviceFamily::Gamepad);
    const std::string footerPad = formatPauseSettingsFooter(pausePad);
    CHECK(footerPad.find("[B] Close") != std::string::npos);
    CHECK(footerPad.find("[Back] Pause (Suppressed)") != std::string::npos);
    CHECK(footerPad.find("Apply / Revert") != std::string::npos);
}

void testWin32WheelFlipCaptureChangedSysKeyKillFocusAndRawScaleClamp() {
    using namespace pp::app;

    Win32WindowPump pump;
    auto& acc = pump.accumulator();

    // Focus window.
    CHECK(pump.dispatchMessage(win32_msg::kSetFocus, 0, 0).handled);
    CHECK(pump.isFocused());

    // Raw mouse scale clamping & non-finite rejection.
    acc.setRawMouseScale(0.01f);
    CHECK(approxEq(acc.rawMouseScale(), 0.05f, 1e-5f));
    acc.setRawMouseScale(25.0f);
    CHECK(approxEq(acc.rawMouseScale(), 10.0f, 1e-5f));
    acc.setRawMouseScale(std::numeric_limits<float>::quiet_NaN());
    CHECK(approxEq(acc.rawMouseScale(), 1.0f, 1e-5f));
    acc.setRawMouseScale(std::numeric_limits<float>::infinity());
    CHECK(approxEq(acc.rawMouseScale(), 1.0f, 1e-5f));
    acc.setRawMouseScale(2.0f);
    acc.addWin32RawMouseCounts(5, -4); // +5 right, +4 up -> scaled by 2.0
    const RawFrameInput rawSnap = pump.consumeFrameInput();
    CHECK(approxEq(rawSnap.mouseDeltaX, 10.0f, 1e-4f));
    CHECK(approxEq(rawSnap.mouseDeltaY, 8.0f, 1e-4f));

    // Wheel remainder accumulates on same direction and resets on direction flip.
    auto wheelWParam = [](std::int16_t delta) -> std::uintptr_t {
        return static_cast<std::uintptr_t>(static_cast<std::uint16_t>(delta)) << 16;
    };
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, wheelWParam(60), 0).handled);
    CHECK(acc.wheelDeltaRemainder() == 60);
    // Reversing direction clears +60 before accumulating -60.
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, wheelWParam(-60), 0).handled);
    CHECK(acc.wheelDeltaRemainder() == -60);
    // Another -60 crosses -WHEEL_DELTA (-120) and pulses WheelDown with 0 remainder.
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, wheelWParam(-60), 0).handled);
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput wheelSnap = pump.consumeFrameInput();
    CHECK(wheelSnap.hasMouse(AppMouseBtn::WheelDown));
    CHECK(!wheelSnap.hasMouse(AppMouseBtn::WheelUp));

    // WM_CAPTURECHANGED clears mouse buttons, deltas, and wheel remainder without dropping focus/keys.
    CHECK(pump.dispatchMessage(win32_msg::kKeyDown, static_cast<std::uintptr_t>('W'), 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kLButtonDown, 0, 0).handled);
    CHECK(pump.dispatchMessage(win32_msg::kMouseWheel, wheelWParam(45), 0).handled);
    acc.addWin32RawMouseCounts(3, 3);
    CHECK(pump.dispatchMessage(win32_msg::kCaptureChanged, 0, 0).handled);
    CHECK(pump.isFocused());
    CHECK(acc.wheelDeltaRemainder() == 0);
    const RawFrameInput afterCap = pump.consumeFrameInput();
    CHECK(afterCap.hasKey(AppKey::W));
    CHECK(!afterCap.hasMouse(AppMouseBtn::Left));
    CHECK(approxEq(afterCap.mouseDeltaX, 0.0f, 1e-5f));
    CHECK(approxEq(afterCap.mouseDeltaY, 0.0f, 1e-5f));

    // WM_SYSKEYDOWN (e.g. Shift / Ctrl / W) sets key state, and WM_KILLFOCUS clears everything.
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 0x10u, 0).handled); // VK_SHIFT
    CHECK(pump.dispatchMessage(win32_msg::kSysKeyDown, 0x11u, 0).handled); // VK_CONTROL
    CHECK(pump.dispatchMessage(win32_msg::kKillFocus, 0, 0).handled);
    CHECK(!pump.isFocused());
    const RawFrameInput afterKill = pump.consumeFrameInput();
    CHECK(!afterKill.hasKey(AppKey::W));
    CHECK(!afterKill.hasKey(AppKey::LeftShift));
    CHECK(!afterKill.hasKey(AppKey::LeftCtrl));
}

void testCatalogMultiBitMaskFiltersBriefingLimitAndTrophyCardFormatting() {
    using namespace pp::app;

    // 1. Multi-bit dino_species_mask decoding and unknown bit handling.
    const std::int32_t mask =
        dino_species_mask::kUtahraptor |
        dino_species_mask::kTriceratops |
        dino_species_mask::kTRex;
    const auto decoded = decodeOtherDinosMask(mask);
    CHECK(decoded.size() == 3);
    CHECK(decoded[0] == "Utahraptor");
    CHECK(decoded[1] == "Triceratops");
    CHECK(decoded[2] == "TRex");
    CHECK(joinSpeciesList(decoded) == "Utahraptor, Triceratops, TRex");
    CHECK(joinSpeciesList({}) == "None");
    CHECK(std::strcmp(speciesNameFromMask(0), "") == 0);
    CHECK(std::strcmp(speciesNameFromMask(dino_species_mask::kLambeosaurus), "Lambeosaurus") == 0);

    // 2. Contract filtering by species and trophy hunt flag.
    const std::string sss =
        "object Mission1:Mission\n"
        "{\n"
        "    set name \"Rex Trophy\"\n"
        "    set mapname \"cretaceous13.zon\"\n"
        "    set trophyhunt \"yes\"\n"
        "    set trigger1 \"TRex 5000 Male 0 1 34 300 0 0 0 101 12000\"\n"
        "}\n"
        "object Mission2:Mission\n"
        "{\n"
        "    set name \"Raptor Capture\"\n"
        "    set mapname \"cretaceous04.zon\"\n"
        "    set trophyhunt \"no\"\n"
        "    set trigger1 \"Utahraptor 1200 Any 1 2 256 0 0 0 1 102 0\"\n"
        "}\n";
    const auto doc = pp::sss::parse(sss);
    const auto catalog = buildContractCatalog(doc);
    CHECK(catalog.size() == 2);

    const auto rexOnly = filterContractsBySpecies(catalog, "trex"); // case-insensitive
    CHECK(rexOnly.size() == 1 && rexOnly[0]->selection.contractId == "Mission1");
    CHECK(filterContractsBySpecies(catalog, "").empty());

    const auto trophies = filterTrophyHunts(catalog);
    CHECK(trophies.size() == 1 && trophies[0]->selection.contractId == "Mission1");

    // 3. Briefing card time limit formatting & multi-species summary lines.
    CHECK(formatBriefingTimeLimit(0) == "Unlimited");
    CHECK(formatBriefingTimeLimit(-15) == "Unlimited");
    CHECK(formatBriefingTimeLimit(305) == "5:05");

    const BriefingCard card1 = buildBriefingCard(catalog[0]);
    CHECK(card1.valid() && card1.isTrophyHunt);
    CHECK(card1.timeLimitSeconds == 300);
    CHECK(card1.otherSpecies.size() == 2);
    CHECK(card1.otherSpecies[0] == "Utahraptor");
    CHECK(card1.otherSpecies[1] == "Triceratops");
    const std::string card1Text = formatBriefingCardText(card1);
    CHECK(card1Text.find("Limit: 5:00") != std::string::npos);
    CHECK(card1Text.find("Other Wildlife: Utahraptor, Triceratops") != std::string::npos);
    CHECK(card1Text.find("Type: Trophy Hunt") != std::string::npos);

    const BriefingCard card2 = buildBriefingCard(catalog[1]);
    CHECK(card2.isEggMission && card2.aliveRequired);
    CHECK(formatBriefingCardText(card2).find("Limit: Unlimited") != std::string::npos);

    // 4. TrophyCard outcome, failure reason, objective, and species line formatting.
    pp::HuntSummary summary{};
    summary.missionId = "Mission1";
    summary.missionName = "Rex Trophy";
    summary.mapName = "cretaceous13.zon";
    summary.status = pp::MissionStatus::Failed;
    summary.failureReason = pp::MissionFailureReason::TimeExpired;
    summary.earnedReward = 1500;
    summary.maxPossibleReward = 5000;
    summary.elapsedSeconds = 305.0;
    summary.timeLimitSeconds = 300.0;
    summary.hasTimeLimit = true;
    summary.requiredObjectives = 2;
    summary.completedRequiredObjectives = 1;
    summary.optionalObjectives = 1;
    summary.completedOptionalObjectives = 1;
    summary.heaviestTargetWeight = 13450.5f;

    pp::ObjectiveProgressSnapshot obj{};
    obj.id = "obj_rex";
    obj.label = "Harvest TRex";
    obj.role = pp::ObjectiveRole::Required;
    obj.status = pp::ObjectiveStatus::Failed;
    obj.currentCount = 0;
    obj.targetCount = 1;
    summary.objectives.push_back(obj);

    pp::SpeciesTally tally{};
    tally.speciesTag = "TRex";
    tally.totalTaken = 1;
    tally.defeatedCount = 1;
    tally.sedatedCount = 0;
    tally.heaviestWeight = 13450.5f;
    summary.speciesTallies.push_back(tally);

    const TrophyCard trophy = buildTrophyCard(summary);
    CHECK(!trophy.succeeded());
    CHECK(trophy.statusText == "Failed");
    CHECK(trophy.failureReasonText == "Time Expired");
    CHECK(trophy.objectives.size() == 1);
    CHECK(trophy.objectives[0].roleText == "Required");
    CHECK(trophy.objectives[0].statusText == "Failed");
    CHECK(trophy.speciesLines.size() == 1);
    CHECK(trophy.speciesLines[0].speciesTag == "TRex");

    const std::string trophyText = formatTrophyCardText(trophy);
    CHECK(trophyText.find("Status: Failed (Time Expired)") != std::string::npos);
    CHECK(trophyText.find("Payout: $1500 / $5000") != std::string::npos);
    CHECK(trophyText.find("Time: 5:05 / 5:00") != std::string::npos);
    CHECK(trophyText.find("Objectives: 1/2 required, 1/1 optional") != std::string::npos);
    CHECK(trophyText.find("Heaviest Target: 13450.5 lb") != std::string::npos);
    CHECK(trophyText.find("Species: TRex (total=1, defeated=1, sedated=0, max=13450.5 lb)") != std::string::npos);
}

int main(int argc, char** argv) {
    try {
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
            testWin32InputTranslation();
            testZoneWalkFieldSessionBridge();
            testHighRefreshDeterminism();
            testPauseFocusLossDeterminism();
            testWin32WindowPumpAndSpeciesMask();
            testBriefingCardFrameLimiterAndHeadlessRunner();
            testMenuNavTrophyCardAndCliArgs();
            testPauseSnapshotControllerAndHostEntry();
            testSettingsMenuModelAndLoadingCoordinator();
            testShellSessionDriverAndWin32HostSmoke();
            testRebindConflictReportAndHudBridge();
            testHighRefreshBudgetTelemetryAndHostRecovery();
            testAudioCueBridgeAndSettingsDiff();
            testInputPromptHintsAndLoadFailureRecovery();
            testSettingsPresetsAndHudPromptHints();
            testCliPresetHudWeaponSlotsAndResetToMainMenu();
            testStartupPresetDiagnosticsSlotBarAndRestartHunt();
            testMenuRestartHuntAndOverlaySummary();
            testHostSnapshotPauseQuickSettingsAndCueHistory();
            testFrameDiagnosticsAndSanitizationBoundaries();
            testBudgetStatsCompactDiffAndCombinedWin32Messages();
            testRollingBudgetBreakdownAndHudPendingDiff();
            testHostBudgetSummaryAndPauseEscapeRevert();
            testPauseCancelDistinctBindingsAndShutdownSummary();
            testPauseSettingsFooterAndResetToMainMenuDirty();
            testHostPauseSettingsOverlayAndRestartDirty();
            testPauseSettingsApplyRevertAndDisplayBoundaries();
            testHostDisplaySummaryPauseCancelAndDisplayCaps();
            testResizeTransitionsCliOverridesAndBridgeEdgeConsumption();
            testZoneWalkZoomEdgeCliPresetsAndUltrawideDisplay();
            testCliInlineHelpAndHighRefresh360Pacing();
            testWin32CaptureHighDpiWheelSettingsCliAndCueOrdering();
            testMultiMonitorDpiBridgeReleaseAndRefreshSoak();
            testDpiChangedAndDisplayChangePump();
            testWin32RawMouseScaleAndFirstFrameAfterLoad();
            testWin32WindowMinimizeAndRestore();
            testAudioCueReplayToQuitToMenuHistory();
            testCliInvalidOverridePreservesIniAndDisplaySummary();
            testWin32InterleavedDisplayDpiMinimizeDiagnostics();
            testAudioCuePauseSettingsAndMaxHistoryBoundaries();
            testSettingsResetDefaultsAndPresetDiffFromIni();
            testHostShutdownSummarySavedSkippedFailed();
            testHost240HzLoadingSpikeIsolation();
            testPromptHintsReboundPauseCancelSuppressed();
            testHudStatusAndOverlayPendingDiffAlignment();
            testWin32HighDpiWheelFlipAndCaptureChanged();
            testHighRefreshClockAlphaMonotonicityAndPauseZeroDrift();
            testAudioCueLifecycleOrderingAndMaxHistoryOne();
            testWin32DirtyPauseOverlayDpiDisplayMinimizeConsistency();
            testSettingsPresetsResetDefaultsAndIniRoundTrip();
            testPauseSettingsFooterDeviceSwitchDistinctBindings();
            testWin32FocusLossCaptureChangedDuringLiveHunt();
            testShellHostPresetCliOverridesAndFrameLimiter();
            testShellControllerMouseHoverOverrideWithEdges();
            testFieldSessionBridgeReleasedGatesWeaponDuring240HzPause();
            testWin32CloseAndDestroyMidLoadingWithAudioCuesAndPersist();
            testPauseAndTrophyHoverOverrideWithEdgesAndDisabledSkip();
            testZoneWalkBridgeDropsDeltasOnFocusLossAndReleased144Hz();
            testShellHostMalformedIniFallbackWithPresetAndCli();
            testShellControllerPauseSettingsDistinctBindingsPreservesDirtyEdits();
            testWin32RawMouseCountsScaleAndMouseMoveIndependence();
            testWin32DisplayMultiMonitorFallbackAndBppRejection();
            testShellSessionDriverPauseSettingsCancelAutoRevertsAndResyncs();
            testWin32ResetCursorAnchorAndSysKeyModifiersWithKillFocus();
            testLoadingCoordinatorFailRetryAndAudioCueOrder();
            testShellHostPresetFpsCapFovShutdownPersistAndSummary();
            testSettingsMenuRebindWithReportConflictsAndCompactDiff();
            testHighRefreshClockExtremeDtClampAndAlphaBounds();
            testWin32DisplayChangeThenInvalidZeroDpiPreservesScaling();
            testHudWeaponSlotBarReflectsReboundSlotsAcrossDevices();
            testHeadlessShellRunnerFullLifecycleAndSettingsRoundTrip();
            testWin32RawMouseResetsOnKillFocusAndCaptureChanged();
            testAudioCuePauseSettingsApplyVsRevertNoIdleDuplicates();
            testWin32DisplayChooseClosestModeDuplicatesExactResAndBpp();
            testWin32DpiChangedNegativeMonitorAndSizeMaximized();
            testFieldSessionBridgeCrouchSprintOverrideAndZoomDelta3Step();
            testContractCatalogMultiBitSpeciesMaskAndBriefingTrigger1();
            testWin32DisplayChangeDpiClosePersistsResolution();
            testMenuNavWrapAroundConsecutiveDisabledAndIdleSelection();
            testFrameLimiterBudgetBoundaryAndUncappedModes();
            testAudioCueLiveHuntSteadyDedupingAndClearHistoryTruncation();
            testSettingsMenuWeaponSlotRebindRoundTrip();
            testShellHostContractSelectionWithSssAndUnknownReject();
            testWin32PumpSysKeyAltModifiedKeysClearOnKillFocus();
            testGameStateRouterFullCycleHistoryAndInputRelease();
            testShellHudAndPauseSnapshotSettingsDiffClearsOnApplyAndRevert();
            testAudioCueRepeatedRestartHuntOrderingAndRingIntegrity();
            testWin32WheelRemainderResetsOnKillFocusAndCaptureChanged();
            testSettingsPresetSwitchWhileDirtyAndResetFromCompetitive();
            testShellHostCliDisplayOverridesPersistAcrossReload();
            testLoadingCoordinatorMultiStageFailureRecoveryAudioCues();
            testMainMenuSettingsOverlayEscapePreservesContractAndBlurResetsNav();
            testShellSessionDriverMainMenuSettingsCancelAndResetToMainMenu();
            testWin32DisplayChangeThenDpiChangedInPauseMenuPreservesStateAndFocus();
            testFieldSessionBridgeExtremeDtClampAndZoomSensitivityAcrossPause();
            testShellHostMalformedAndOutOfRangeIniSanitizedBeforePresetAndCli();
            testWin32PumpHighDpiWheelWithSysKeyAltAcrossKillFocus();
            testZoneWalkFieldBridgeResumeDropsEdgesAndPreservesAlpha144Hz();
            testShellHostShutdownPersistRefusesWhenDisabledOrEmptyPath();
            testAudioCueFullLifecycleOrderingWithIdleHolds();
            testSettingsRebindConflictClearingHudAndRevertLifecycle();
            testShellHostInvalidContractAndSssPopulateStartupSummary();
            testWin32DpiChangedExtremeClampingAcrossMinimizeRestore();
            testFieldSessionBridgeWeaponGatingPauseFocusLoss240Hz();
            testSettingsMenuNonFiniteAndOutOfRangeSanitization();
            testShellSessionDriverCaptureChangedDuringPauseSettings();
            testFrameLimiterAndBudgetStatsWindowWrapAroundMixedHz();
            testSettingsMenuAspectOverrideRoundTripAndShellHostIni();
            testWin32DisplayChangeThenMinimizeRestoreInLiveHunt();
            testAudioCuePauseSettingsDistinctPauseCancelSuppressionOrdering();
            testSettingsMenuClipPlanesSanitizationAndIniRoundTrip();
            testShellHostPresetFpsCapFovContractSwitchPersist();
            testFieldSessionBridgeInvertYAndScopeZoomAcrossRefreshTransition();
            testWin32DisplayChangeDpiMaximizedNegativeOriginMonitor();
            testPauseSettingsFooterUpdatesOnCancelConfirmPauseRebind();
            testLoadingCoordinatorFinalizeFailureRollbackAndRetryAudioCues();
            testWin32RawInputAttachPauseResumeFlow();
            testHeadlessScenarioHighRefreshCompetitiveUltrawide();
            testMultiSpeciesMissionTriggerBriefingAndTrophyConsistency();
            testShellHudPauseSnapshotControllerCouchPresetAndRevert();
            testWin32DisplayModeTransitionsAndShutdownSummary();
            testMenuNavWrapAroundAndHoverOverrideWithSettingsFocusLoss();
            testAudioCuePauseSettingsRevertRestartAndReplayRollover();
            testFieldSessionBridgeCrouchSprintZoomAndEdgesAt120And240Hz();
            testWin32DisplayChangeDpiMinimizeRestoreSecondaryMonitor();
            testHudWeaponSlotBarAndPauseSettingsFooterAcrossFamilies();
            testContractCatalogFilteringAndShellHostPresetFpsCapInit();
            testSettingsResetDefaultsBindingIntegrityAndCliDisplayPrecedence();
            testRawMouseFlagsAndWindowSizeCaptureInterleaving();
            testTrophyCardOutcomesAndResetToMainMenuClearsSnapshots();
            testDynamicRefreshSwitchInterpolationAlphaAndFrameLimiter();
            testWin32VirtualKeyCoverageAndSettingsParserEdgeCases();
            testExternalTransitionSnapshotClearingAcrossHuntCycles();
            testAudioCueHistoryFormattingLoadRetriesAndTeardown();
            testWin32FocusMinimizeInterleavingAndDiagnosticsStability();
            testHudStatusAndPauseFooterWithAspectAndClipChanges();
            testContractCatalogFilteringAndBriefingCardMultiObjective();
            testWin32DisplayUltrawidePortraitAndShutdownStates();
            testWeaponSlotPromptHintsWithUnboundSlotsAcrossDevices();
            testZoneWalkFieldBridgeCompletionClearsPauseSnapshot();
            testSettingsPresetSwitchDiffsAndRevertsRebinds();
            testWin32RawMouseFlagsAndScaleSanitization();
            testLoadingCoordinatorStagesAndAudioCueRollover();
            testCliPresetFpsCapFovPrecedenceAndFailedParseNonMutation();
            testRouterExitingTerminalRejectionAndMenuNavFocusLoss();
            testFrameLimiterModesAndBudgetStatsPercentileReset();
            testWin32DpiDisplayMinimizeDuringPauseSettingsOverlay();
            testHudViewStateAndStatusLineAcrossAllStatesAndDevices();
            testSettingsMalformedPartialIniAndAllBindingsRoundTrip();
            testWin32CloseDestroyDuringPauseSettingsOverlayShutdown();
            testLoadingFailRetryCompleteCueOrderingAndRollover();
            testFieldSessionBridgeCrouchSprintInvertYAndScopeZoomAcrossPause120And240Hz();
            testWin32RawMouseInputCaptureChangedAndKillFocusState();
            testShellCliPresetRefreshFovOverControllerCouchIni();
            testBriefingAndTrophyCardMultiObjectiveTimeLimitMixedSpecies();
            testAudioCueHuntRestartedOrderingAndBoundedRingTruncation();
            testWin32DisplayDpiMinimizeRestoreNegativeOriginMonitor();
            testSettingsClipPlanesAndAspectOverrideRoundTripAndSanitization();
            testPauseFooterAndPendingDiffAspectClipDistinctBindings();
            testShellHostHeadlessAndContractPrecedenceStartupSummary();
            testFieldSessionBridgeReleasedGatingAndZoomDeltaPause144And240Hz();
            testAudioCueLoadFailedCatalogVsFinalizeBoundedRing3();
            testWin32DisplayExactResTieBreakMixedBppAndExtremeDpiClamp();
            testShellSessionDriverHoverWrapAndRestartClearsDirtySettings();
            testHudWeaponSlotsAllUnboundAndConflictingAcrossDevices();
            testSettingsRebindConflictClearingPauseCancelConfirmAndIniRoundTrip();
            testFieldSessionBridgeAlphaMonotonicityAndRefreshTransitions();
            testWin32WheelDirectionFlipsCaptureChangedAndKillFocusState();
            testCliErrorCasesPreserveIniDisplayAndFpsCapVsValidOverrides();
            testAudioCueSettingsAppliedVsRevertedMainMenuAndPauseBoundedRing();
            testWin32RawMouseFlagsDisplayDpiLiveHuntAndCloseShutdown();
            testContractCatalogFiltersAndCardFormattingEdgeCases();
            testFrameLimiterHybridBoundariesAndDisplayNonFiniteSanitization();
            testWin32DisplayFallbackOrderAndMixedRefreshBppRejection();
            testMenuNavDisabledWrapBlurAndPauseCancelRebindSuppression();
            testSettingsPresetsDiffParityAndIniRoundTrip();
            testCliFlagFormParityAndStartupSummaryPresetDisplay();
            testHudWeaponSlotBarAndStatusLineAcrossDevicesAndRebinds();
            testLoadingCoordinatorGuardsAndAudioCueHistoryShrink();
            testWin32ShutdownSummaryAfterDisplayChangeAndSizeBeforeClose();
            testZoneWalkBridgeMultiStepEdgesAndRefreshSwitchAlpha();
            testCatalogFiltersAndCardFormattingWithEmptyOptionalFields();
            testWin32DpiMinimizeRestoreDisplayChangeDiagnostics();
            testSettingsResetApplyRevertAspectClipWithPresetsIniRoundTrip();
            testShellMainAndPauseSettingsOverlayPauseCancelAfterReset();
            testWin32RawInputFlagsWheelFlipsCaptureKillFocusAndScaleClamp();
            testLoadingMultiStageFailureRecoveryAudioCueHistoryShrink();
            testHudPauseSettingsFooterAndWeaponBarReboundAcrossDevices();
            testWin32DisplayChangeDpiChangedClosePreservesSummaryAndScale();
            testCliPresetOverridesAndInvalidContractStartupSummary();
            testFieldSessionBridgeAlphaMonotonicityAndFocusLossRefreshSwitch();
            testWin32SizeMaxMinRestoreInterleavedDisplayAndDpi();
            testSettingsPresetAspectClipResetRevertApplyIniRoundTrip();
            testAudioCueHuntRestartedFromDirtyPauseSettingsAndRingEviction();
            testRawMouseFlagsScaleClampWheelCaptureAndSysKeyKillFocus();
            testHudPauseSettingsFooterAndWeaponSlotBarAcrossDevices();
            testFrameLimiterBudgetStatsRollingWindowAndStateBreakdown();
            testWin32CoalescedDisplayDpiAndMinimizeRestoreDiagnostics();
            testCliPresetOverridesOverPartialMalformedIniAndFailedParsePreserves();
            testFieldSessionBridgeEdgesAndWeaponGatingAcrossDynamicRefreshWithFocusLoss();
            testAudioCueBoundedRingLoadFailureRetryAndDirtyPauseRestart();
            testSettingsRebindConflictClearingAcrossWeaponSlotsAndSharedBindingsIniRoundTrip();
            testWin32DisplayTieBreaksNegativeMonitorFallbackAndShutdownStates();
            testHudStatusPauseFooterAndWeaponBarReboundAspectClipAcrossDevices();
            testWin32WheelFlipCaptureChangedSysKeyKillFocusAndRawScaleClamp();
            testCatalogMultiBitMaskFiltersBriefingLimitAndTrophyCardFormatting();
        }
    } catch (const std::exception& e) {
        std::cerr << "EXCEPTION: " << e.what() << std::endl;
        return 2;
    }

    if (gFailures != 0) {
        std::cerr << "app_shell_tests: " << gFailures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "app_shell_tests: OK" << std::endl;
    return 0;
}
