#pragma once

#include "app/shell_controller.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace pp::app {

// Deterministic staged loading coordinator for AppState::Loading.
//
// Tracks progress across the standard hunt-load stages in [0.0, 1.0]:
//   - ZoneGeometry     (0.00 -> 0.40)
//   - CatalogAssets    (0.40 -> 0.70)
//   - SessionEntities  (0.70 -> 0.90)
//   - Finalize         (0.90 -> 1.00)
//
// On completion, transitions the GameStateRouter from Loading -> LiveHunt and
// calls ShellController::syncAfterExternalTransition(). On failure, records
// the error and transitions back to ContractBriefing.

enum class LoadStage : std::uint8_t {
    Idle = 0,
    ZoneGeometry = 1,
    CatalogAssets = 2,
    SessionEntities = 3,
    Finalize = 4,
    Completed = 5,
    Failed = 6,
};

inline const char* loadStageName(LoadStage stage) noexcept {
    switch (stage) {
        case LoadStage::Idle: return "Idle";
        case LoadStage::ZoneGeometry: return "ZoneGeometry";
        case LoadStage::CatalogAssets: return "CatalogAssets";
        case LoadStage::SessionEntities: return "SessionEntities";
        case LoadStage::Finalize: return "Finalize";
        case LoadStage::Completed: return "Completed";
        case LoadStage::Failed: return "Failed";
    }
    return "Unknown";
}

inline float loadStageBaseProgress(LoadStage stage) noexcept {
    switch (stage) {
        case LoadStage::Idle: return 0.0f;
        case LoadStage::ZoneGeometry: return 0.0f;
        case LoadStage::CatalogAssets: return 0.40f;
        case LoadStage::SessionEntities: return 0.70f;
        case LoadStage::Finalize: return 0.90f;
        case LoadStage::Completed: return 1.0f;
        case LoadStage::Failed: return 0.0f;
    }
    return 0.0f;
}

inline float loadStageEndProgress(LoadStage stage) noexcept {
    switch (stage) {
        case LoadStage::Idle: return 0.0f;
        case LoadStage::ZoneGeometry: return 0.40f;
        case LoadStage::CatalogAssets: return 0.70f;
        case LoadStage::SessionEntities: return 0.90f;
        case LoadStage::Finalize: return 1.0f;
        case LoadStage::Completed: return 1.0f;
        case LoadStage::Failed: return 0.0f;
    }
    return 0.0f;
}

struct LoadCoordinatorStatus {
    LoadStage stage = LoadStage::Idle;
    float progress = 0.0f;
    bool active = false;
    bool completed = false;
    bool failed = false;
    std::string statusMessage;
    std::string error;
};

class LoadingCoordinator {
public:
    LoadCoordinatorStatus status() const noexcept { return status_; }
    LoadStage stage() const noexcept { return status_.stage; }
    float progress() const noexcept { return status_.progress; }
    bool isActive() const noexcept { return status_.active; }
    bool isCompleted() const noexcept { return status_.completed; }
    bool isFailed() const noexcept { return status_.failed; }
    const std::string& error() const noexcept { return status_.error; }

    void reset() noexcept {
        status_ = LoadCoordinatorStatus{};
    }

    // Begins tracking a load session if the router is currently in AppState::Loading.
    bool begin(ShellController& controller,
               std::string_view message = "Loading zone geometry") {
        auto& router = controller.shell().router();
        if (router.state() != AppState::Loading) {
            return false;
        }
        status_ = LoadCoordinatorStatus{};
        status_.stage = LoadStage::ZoneGeometry;
        status_.progress = 0.0f;
        status_.active = true;
        bool hasNonSpace = false;
        for (const char ch : message) {
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
                hasNonSpace = true;
                break;
            }
        }
        status_.statusMessage = hasNonSpace ? std::string(message) : std::string("Loading zone geometry");
        router.setLoadProgress(0.0f);
        return true;
    }

    // Updates intra-stage fraction in [0, 1] and mirrors computed total progress to the router.
    bool setStageProgress(ShellController& controller,
                          LoadStage stage,
                          float stageFraction,
                          std::string_view message = {}) {
        auto& router = controller.shell().router();
        if (!status_.active || router.state() != AppState::Loading) {
            return false;
        }
        if (stage == LoadStage::Idle ||
            stage == LoadStage::Completed ||
            stage == LoadStage::Failed) {
            return false;
        }
        float clamped = stageFraction;
        if (!std::isfinite(clamped) || clamped < 0.0f) clamped = 0.0f;
        if (clamped > 1.0f) clamped = 1.0f;

        const float base = loadStageBaseProgress(stage);
        const float end = loadStageEndProgress(stage);
        const float total = base + (end - base) * clamped;

        status_.stage = stage;
        status_.progress = total;
        bool hasNonSpace = false;
        for (const char ch : message) {
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\v' && ch != '\f') {
                hasNonSpace = true;
                break;
            }
        }
        if (hasNonSpace) {
            status_.statusMessage = std::string(message);
        }
        router.setLoadProgress(total);
        return true;
    }

    // Deterministic step helper: advances to the next stage (or completes on Finalize).
    bool advanceStage(ShellController& controller) {
        if (!status_.active || controller.shell().router().state() != AppState::Loading) {
            return false;
        }
        switch (status_.stage) {
            case LoadStage::ZoneGeometry:
                return setStageProgress(controller, LoadStage::CatalogAssets, 0.0f, "Loading catalog assets");
            case LoadStage::CatalogAssets:
                return setStageProgress(controller, LoadStage::SessionEntities, 0.0f, "Initializing session entities");
            case LoadStage::SessionEntities:
                return setStageProgress(controller, LoadStage::Finalize, 0.0f, "Finalizing hunt");
            case LoadStage::Finalize:
                return complete(controller);
            case LoadStage::Idle:
            case LoadStage::Completed:
            case LoadStage::Failed:
                return false;
        }
        return false;
    }

    // Completes loading and transitions router Loading -> LiveHunt.
    bool complete(ShellController& controller) {
        auto& router = controller.shell().router();
        if (router.state() != AppState::Loading) {
            return false;
        }
        if (router.completeLoad() != TransitionResult::Ok) {
            return false;
        }
        status_.stage = LoadStage::Completed;
        status_.progress = 1.0f;
        status_.active = false;
        status_.completed = true;
        status_.failed = false;
        status_.statusMessage = "Load complete";
        status_.error.clear();
        controller.syncAfterExternalTransition();
        return true;
    }

    // Fails loading, surfaces the reason, and returns router to ContractBriefing.
    bool fail(ShellController& controller, const std::string& reason) {
        auto& router = controller.shell().router();
        if (router.state() != AppState::Loading) {
            return false;
        }
        if (router.failLoad(reason) != TransitionResult::Ok) {
            return false;
        }
        status_.stage = LoadStage::Failed;
        status_.progress = 0.0f;
        status_.active = false;
        status_.completed = false;
        status_.failed = true;
        status_.statusMessage = "Load failed";
        status_.error = reason;
        controller.syncAfterExternalTransition();
        return true;
    }

private:
    LoadCoordinatorStatus status_{};
};

} // namespace pp::app
