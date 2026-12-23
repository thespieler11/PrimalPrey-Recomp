#pragma once

#include "app/app_shell.hpp"
#include "core/field_session.hpp"
#include "core/zone_walk.hpp"

#include <cmath>

namespace pp::app {

// Headless M5 bridge wiring AppShell (GameStateRouter + ControlsState + DisplayConfig
// + SimulationClock) to pp::GroundWalkState and pp::FieldSession without modifying
// Native/core/*.
//
// Each frame:
//   1. Queries effective zoom and look sensitivity scale from FieldSession.
//   2. Calls AppShell::advanceFrame(...) which handles focus loss, pause toggle,
//      input release, fixed-timestep accumulation, and frame-pacing diagnostics.
//   3. For each fixed sim step while in LiveHunt:
//        - Translates FrameInputSnapshot -> GroundWalkInput
//        - Steps GroundWalkState via pp::stepGroundWalk(...)
//        - Builds FieldPlayerPose via pp::makeFieldPlayerPose(...)
//        - Translates FrameInputSnapshot -> FieldSessionInput
//        - Steps FieldSession via session.step(...)
//   4. If missionStatus transitions out of Active, routes AppShell to TrophySummary
//      with session.summary().

struct FieldSessionBridgeResult {
    AppFrameReport frame{};
    GroundStepResult lastWalkStep{};
    FieldSessionStepResult lastSessionStep{};
    bool walkedThisFrame = false;
    bool steppedSessionThisFrame = false;
    bool missionCompletedThisFrame = false;
};

inline GroundWalkInput toGroundWalkInput(const FrameInputSnapshot& snap,
                                         float walkMouseSensitivity = 1.0f) noexcept {
    GroundWalkInput out{};
    out.forward = std::isfinite(snap.moveForward) ? snap.moveForward : 0.0f;
    out.right = std::isfinite(snap.moveRight) ? snap.moveRight : 0.0f;
    out.crouch = snap.crouch;
    out.sprint = snap.sprint;

    // FrameInputSnapshot look deltas are already scaled in radians (+yaw right, +pitch up).
    // GroundWalkInput expects mouseX (+yaw right) and mouseY (-pitch down) multiplied by
    // walkConfig.mouseSensitivity inside stepGroundWalk().
    const float safeSens = (std::isfinite(walkMouseSensitivity) && walkMouseSensitivity > 1e-6f)
        ? walkMouseSensitivity
        : 1.0f;
    const float rawMouseX = std::isfinite(snap.lookYawDeltaRad)
        ? (snap.lookYawDeltaRad / safeSens)
        : 0.0f;
    const float rawMouseY = std::isfinite(snap.lookPitchDeltaRad)
        ? (-snap.lookPitchDeltaRad / safeSens)
        : 0.0f;
    out.mouseX = std::isfinite(rawMouseX) ? rawMouseX : 0.0f;
    out.mouseY = std::isfinite(rawMouseY) ? rawMouseY : 0.0f;
    return out;
}

inline FieldWeaponInput toFieldWeaponInput(const FrameInputSnapshot& snap,
                                           bool focused,
                                           float zoomDelta = 0.0f) noexcept {
    FieldWeaponInput out{};
    const bool active = focused && !snap.released;
    out.fireHeld = snap.primaryFire && active;
    out.aimHeld = snap.secondaryAim && active;
    out.reloadHeld = snap.reloadPressed && active;
    out.zoomDelta = (active && std::isfinite(zoomDelta)) ? zoomDelta : 0.0f;
    out.focused = active;
    return out;
}

template <typename Sampler>
inline FieldSessionBridgeResult advanceAppShellWithFieldSession(
    AppShell& shell,
    GroundWalkState& walkState,
    FieldSession& session,
    double rawFrameDtSeconds,
    const RawFrameInput& rawInput,
    const Sampler& groundSampler,
    const GroundWalkConfig& walkConfig = GroundWalkConfig{},
    bool requestExtract = false,
    bool requestAbort = false,
    float zoomDelta = 0.0f) {
    FieldSessionBridgeResult result{};

    const float rawZoomFactor = session.weaponState().effectiveZoom;
    const float rawExtSensScale = session.lookSensitivityScale();
    const float zoomFactor =
        (std::isfinite(rawZoomFactor) && rawZoomFactor > 0.0f) ? rawZoomFactor : 1.0f;
    const float extSensScale =
        (std::isfinite(rawExtSensScale) && rawExtSensScale > 0.0f) ? rawExtSensScale : 1.0f;

    // Only apply edge/look/zoom deltas once per render frame across multi-step frames so
    // mouse counts and zoom steps are never double-applied when the fixed-step accumulator
    // runs >1 tick.
    bool consumedLook = false;

    result.frame = shell.advanceFrame(
        rawFrameDtSeconds,
        rawInput,
        [&](double fixedDtSeconds, const FrameInputSnapshot& snap) {
            if (result.missionCompletedThisFrame || shell.router().state() != AppState::LiveHunt) {
                return;
            }
            FrameInputSnapshot stepSnap = snap;
            float stepZoomDelta = zoomDelta;
            if (consumedLook || !rawInput.focused || snap.released) {
                stepSnap.lookYawDeltaRad = 0.0f;
                stepSnap.lookPitchDeltaRad = 0.0f;
                stepSnap.reloadPressed = false;
                stepZoomDelta = 0.0f;
            }
            consumedLook = true;

            const GroundWalkInput walkIn = toGroundWalkInput(stepSnap, walkConfig.mouseSensitivity);
            result.lastWalkStep = stepGroundWalk(
                walkState, walkIn, static_cast<float>(fixedDtSeconds), groundSampler, walkConfig);
            result.walkedThisFrame = true;

            FieldSessionInput sessionIn{};
            sessionIn.player = makeFieldPlayerPose(walkState);
            sessionIn.weapon = toFieldWeaponInput(stepSnap, rawInput.focused, stepZoomDelta);
            sessionIn.requestExtract = requestExtract;
            sessionIn.requestAbort = requestAbort;

            result.lastSessionStep = session.step(
                sessionIn, static_cast<float>(fixedDtSeconds), groundSampler);
            result.steppedSessionThisFrame = true;

            if (result.lastSessionStep.missionStatus != MissionStatus::Active &&
                shell.router().state() == AppState::LiveHunt) {
                shell.router().completeHunt(session.summary());
                result.missionCompletedThisFrame = true;
            }
        },
        zoomFactor,
        extSensScale);

    result.frame.state = shell.router().state();
    return result;
}

struct ZoneWalkFieldBridgeResult {
    AppFrameReport frame{};
    ZoneWalkFrame lastZoneFrame{};
    FieldSessionStepResult lastSessionStep{};
    bool walkedThisFrame = false;
    bool steppedSessionThisFrame = false;
    bool missionCompletedThisFrame = false;
};

// Headless bridge overload pairing AppShell with pp::ZoneWalkSession and pp::FieldSession.
// Honors ZoneWalkSession's built-in sampler, boundary enforcement, and mouse sensitivity.
inline ZoneWalkFieldBridgeResult advanceAppShellWithZoneWalkSession(
    AppShell& shell,
    ZoneWalkSession& zoneWalk,
    FieldSession& session,
    double rawFrameDtSeconds,
    const RawFrameInput& rawInput,
    bool requestExtract = false,
    bool requestAbort = false,
    float zoomDelta = 0.0f) {
    ZoneWalkFieldBridgeResult result{};

    const float rawZoomFactor = session.weaponState().effectiveZoom;
    const float rawExtSensScale = session.lookSensitivityScale();
    const float zoomFactor =
        (std::isfinite(rawZoomFactor) && rawZoomFactor > 0.0f) ? rawZoomFactor : 1.0f;
    const float extSensScale =
        (std::isfinite(rawExtSensScale) && rawExtSensScale > 0.0f) ? rawExtSensScale : 1.0f;
    const float walkSens = zoneWalk.controller().config().ground.mouseSensitivity;

    // Consume look, reload, and zoom edge deltas only once per render frame across multi-step ticks.
    bool consumedLook = false;

    result.frame = shell.advanceFrame(
        rawFrameDtSeconds,
        rawInput,
        [&](double fixedDtSeconds, const FrameInputSnapshot& snap) {
            if (result.missionCompletedThisFrame || shell.router().state() != AppState::LiveHunt) {
                return;
            }
            FrameInputSnapshot stepSnap = snap;
            float stepZoomDelta = zoomDelta;
            if (consumedLook || !rawInput.focused || snap.released) {
                stepSnap.lookYawDeltaRad = 0.0f;
                stepSnap.lookPitchDeltaRad = 0.0f;
                stepSnap.reloadPressed = false;
                stepZoomDelta = 0.0f;
            }
            consumedLook = true;

            const GroundWalkInput walkIn = toGroundWalkInput(stepSnap, walkSens);
            result.lastZoneFrame = zoneWalk.stepGround(walkIn, static_cast<float>(fixedDtSeconds));
            result.walkedThisFrame = true;

            FieldSessionInput sessionIn{};
            sessionIn.player = makeFieldPlayerPose(zoneWalk.controller().state());
            sessionIn.weapon = toFieldWeaponInput(stepSnap, rawInput.focused, stepZoomDelta);
            sessionIn.requestExtract = requestExtract;
            sessionIn.requestAbort = requestAbort;

            auto samplerFn = [&](float x, float z) noexcept -> GroundSample {
                return zoneWalk.sampler().sample(x, z);
            };
            result.lastSessionStep = session.step(
                sessionIn, static_cast<float>(fixedDtSeconds), samplerFn);
            result.steppedSessionThisFrame = true;

            if (result.lastSessionStep.missionStatus != MissionStatus::Active &&
                shell.router().state() == AppState::LiveHunt) {
                shell.router().completeHunt(session.summary());
                result.missionCompletedThisFrame = true;
            }
        },
        zoomFactor,
        extSensScale);

    result.frame.state = shell.router().state();
    return result;
}

} // namespace pp::app
