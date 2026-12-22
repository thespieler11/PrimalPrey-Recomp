#pragma once

#include "app/app_settings.hpp"
#include "app/contract_catalog.hpp"
#include "app/frame_limiter.hpp"
#include "app/iso_setup.hpp"
#include "app/shell_cli_args.hpp"
#include "app/shell_controller.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace pp::app {

// Portable startup/shutdown sequence helper for the M5 playable app shell host:
//   1. Parse CLI arguments (parseShellCliArgs)
//   2. Load & sanitize INI settings if provided
//   3. Apply CLI preset (if any) and display/FOV/fps-cap overrides
//   4. Load Missions.sss contract catalog if provided
//   5. Select initial contract if requested
//   6. Configure FrameLimiter from effective DisplayConfig + fps cap
//   7. Populate compact single-line startupSummary diagnostics
//   8. Shutdown helper optionally persists updated AppSettings back to INI

struct ShellHostStartupResult {
    bool ok = true;
    bool exitEarly = false;
    bool loadedSettings = false;
    bool loadedCatalog = false;
    bool selectedInitialContract = false;
    bool preparedGameData = false;
    std::size_t preparedFilesExtracted = 0;
    std::size_t preparedFilesSkipped = 0;
    std::size_t preparedUprezFilesApplied = 0;
    std::string preparedSourceKind;
    std::string preparedHomeDir;
    std::string homeDir;
    bool startPlay = false;
    std::size_t settingsMalformedLines = 0;
    std::size_t settingsIgnoredKeys = 0;
    std::string settingsWarning;
    std::string message;
    std::string settingsPath;
    int effectiveFpsCap = 0;
    ShellSettingsPreset effectivePreset = ShellSettingsPreset::Default;
    std::string effectivePresetName = shellSettingsPresetName(ShellSettingsPreset::Default);
    std::string startupSummary;
};

inline std::string formatShellStartupSummary(const ShellHostStartupResult& result,
                                             const DisplayConfig& display) {
    char buf[160];
    std::snprintf(
        buf,
        sizeof(buf),
        "fpsCap=%d settings=%s catalog=%s",
        result.effectiveFpsCap,
        result.loadedSettings ? "loaded" : "default",
        result.loadedCatalog ? "loaded" : "none");
    std::string out = std::string("preset=") +
                      (result.effectivePresetName.empty() ? "default" : result.effectivePresetName) + " " +
                      formatDisplaySummaryLine(display) + " " + buf;
    if (result.startPlay) {
        out += " play=1";
    }
    if (!result.homeDir.empty()) {
        out += " home=";
        out += result.homeDir;
    }
    return out;
}

struct ShellHostSession {
    ShellCliArgs cli{};
    AppSettings settings{};
    ShellController controller{};
    FrameLimiter frameLimiter{};
    ShellHostStartupResult startup{};
};

inline ShellHostStartupResult initializeShellHost(ShellHostSession& session,
                                                  int argc,
                                                  const char* const* argv) {
    ShellHostStartupResult result{};
    session.cli = parseShellCliArgs(argc, argv);

    if (!session.cli.ok) {
        result.ok = false;
        result.exitEarly = true;
        result.message = session.cli.error;
        session.startup = result;
        return result;
    }

    if (session.cli.showHelp) {
        result.ok = true;
        result.exitEarly = true;
        result.message = formatShellCliUsage(argc > 0 && argv && argv[0] ? argv[0] : "app_shell");
        session.startup = result;
        return result;
    }

    if (session.cli.prepareSourcePath.empty() &&
        (!session.cli.dataDirPath.empty() || !session.cli.uprezDirPath.empty() ||
         session.cli.prepareDryRun || session.cli.preparePreserveExisting)) {
        result.ok = false;
        result.exitEarly = true;
        result.message = "Requested --data-dir, --uprez-dir, --prepare-dry-run, or --prepare-preserve-existing without --prepare-source";
        session.startup = result;
        return result;
    }

    if (!session.cli.prepareSourcePath.empty()) {
        result.exitEarly = true;
        if (session.cli.dataDirPath.empty()) {
            result.ok = false;
            result.message = "Requested --prepare-source without --data-dir";
            session.startup = result;
            return result;
        }
        iso_setup::SetupPrepareOptions prepOpts{};
        prepOpts.sourcePath = std::filesystem::u8path(session.cli.prepareSourcePath);
        prepOpts.destRoot = std::filesystem::u8path(session.cli.dataDirPath);
        if (!session.cli.uprezDirPath.empty()) {
            prepOpts.uprezOverlayDir = std::filesystem::u8path(session.cli.uprezDirPath);
        }
        prepOpts.dryRun = session.cli.prepareDryRun;
        prepOpts.preserveExisting = session.cli.preparePreserveExisting;
        const iso_setup::SetupPrepareResult prepRes = iso_setup::prepareGameData(prepOpts);
        result.preparedSourceKind = iso_setup::sourceKindName(prepRes.detectedKind);
        if (!prepRes.ok) {
            result.ok = false;
            result.message = prepRes.error.empty()
                                 ? "Game data prepare failed"
                                 : prepRes.error;
            session.startup = result;
            return result;
        }
        result.ok = true;
        result.preparedGameData = true;
        result.preparedFilesExtracted = prepRes.filesExtracted;
        result.preparedFilesSkipped = prepRes.filesSkipped;
        result.preparedUprezFilesApplied = prepRes.uprezFilesApplied;
        result.preparedHomeDir = prepRes.resolvedHomeDir.generic_u8string();
        result.message = std::string(session.cli.prepareDryRun ? "Prepared (dry-run) " : "Prepared ") +
                         std::to_string(prepRes.filesExtracted) + " file(s) from " +
                         result.preparedSourceKind +
                         (prepRes.volumeId.empty() ? "" : (" [" + prepRes.volumeId + "]")) +
                         " (skipped=" + std::to_string(prepRes.filesSkipped) +
                         ", uprez=" + std::to_string(prepRes.uprezFilesApplied) +
                         ") -> " + result.preparedHomeDir;
        session.startup = result;
        return result;
    }

    session.controller.reset();
    session.settings = AppSettings{};

    if (!session.cli.settingsPath.empty()) {
        result.settingsPath = session.cli.settingsPath;
        AppSettings loaded{};
        const AppSettingsParseResult parseRes = loadAppSettingsFile(session.cli.settingsPath, loaded);
        if (parseRes.ok) {
            session.settings = sanitizeAppSettings(loaded);
            result.loadedSettings = true;
            result.settingsMalformedLines = static_cast<std::size_t>(
                parseRes.malformedLines > 0 ? parseRes.malformedLines : 0);
            result.settingsIgnoredKeys = static_cast<std::size_t>(
                parseRes.ignoredKeys > 0 ? parseRes.ignoredKeys : 0);
            if (parseRes.malformedLines > 0 || parseRes.ignoredKeys > 0) {
                std::string warning;
                if (parseRes.malformedLines > 0) {
                    warning = "Settings file had " + std::to_string(parseRes.malformedLines) +
                              " malformed line(s)";
                }
                if (parseRes.ignoredKeys > 0) {
                    if (!warning.empty()) warning += " and ";
                    else warning = "Settings file had ";
                    warning += std::to_string(parseRes.ignoredKeys) + " ignored key(s)";
                }
                result.settingsWarning = warning + ": " + session.cli.settingsPath;
            }
        } else {
            result.settingsWarning = parseRes.error.empty()
                ? ("Failed to load settings from " + session.cli.settingsPath)
                : ("Failed to load settings from " + session.cli.settingsPath + ": " + parseRes.error);
        }
    }

    if (session.cli.preset) {
        result.effectivePreset = *session.cli.preset;
        result.effectivePresetName = shellSettingsPresetName(*session.cli.preset);
        session.settings = buildShellSettingsPreset(*session.cli.preset, session.settings);
    }

    int fpsCap = 0;
    applyCliOverrides(session.cli, session.settings.display, fpsCap);
    result.effectiveFpsCap = fpsCap;
    applySettings(session.controller.shell(), session.settings);

    result.homeDir = session.cli.homePath;
    result.startPlay = session.cli.startPlay;

    session.frameLimiter.configureFromDisplay(session.controller.shell().display(), fpsCap);

    if (!session.cli.sssPath.empty()) {
        std::vector<ContractCatalogEntry> catalog;
        if (!loadContractCatalogFile(session.cli.sssPath, catalog)) {
            result.ok = false;
            result.exitEarly = true;
            result.message = "Failed to load Missions.sss from " + session.cli.sssPath;
            result.startupSummary = formatShellStartupSummary(result, session.controller.shell().display());
            session.startup = result;
            return result;
        }
        session.controller.setCatalog(std::move(catalog));
        result.loadedCatalog = true;
    }

    if (!session.cli.initialContractId.empty()) {
        if (!result.loadedCatalog) {
            result.ok = false;
            result.exitEarly = true;
            result.message = "Requested --contract without a loaded --sss catalog";
            result.startupSummary = formatShellStartupSummary(result, session.controller.shell().display());
            session.startup = result;
            return result;
        }
        if (!session.controller.selectCatalogContractById(session.cli.initialContractId)) {
            result.ok = false;
            result.exitEarly = true;
            result.message = "Initial contract not found: " + session.cli.initialContractId +
                             " (" + std::to_string(session.controller.catalog().size()) +
                             " loaded)";
            result.startupSummary = formatShellStartupSummary(result, session.controller.shell().display());
            session.startup = result;
            return result;
        }
        result.selectedInitialContract = true;
    }

    result.startupSummary = formatShellStartupSummary(result, session.controller.shell().display());
    session.startup = result;
    return result;
}

inline bool shutdownShellHost(ShellHostSession& session, bool persistSettings = true) {
    session.settings = captureSettings(session.controller.shell());
    bool saved = true;
    if (persistSettings && !session.startup.settingsPath.empty()) {
        saved = saveAppSettingsFile(session.startup.settingsPath, session.settings);
    }
    if (!session.controller.shell().router().isExiting()) {
        session.controller.shell().router().requestExit();
    }
    session.controller.syncAfterExternalTransition();
    return saved;
}

} // namespace pp::app
