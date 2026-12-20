#include "hud/hud_runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace pp::hud {

namespace {

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string_view trimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::vector<std::string_view> splitTokens(std::string_view sv) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        const std::size_t start = i;
        while (i < sv.size() && !std::isspace(static_cast<unsigned char>(sv[i]))) ++i;
        if (i > start) {
            tokens.push_back(sv.substr(start, i - start));
        }
    }
    return tokens;
}

bool iequalsAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool hasHexPrefix(std::string_view tok) noexcept {
    if (!tok.empty() && (tok.front() == '+' || tok.front() == '-')) {
        tok.remove_prefix(1);
    }
    return tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X');
}

bool parseBoolToken(std::string_view tok, bool& out) noexcept {
    tok = trimAscii(tok);
    if (tok == "1" || iequalsAscii(tok, "on") || iequalsAscii(tok, "true") ||
        iequalsAscii(tok, "yes")) {
        out = true;
        return true;
    }
    if (tok == "0" || iequalsAscii(tok, "off") || iequalsAscii(tok, "false") ||
        iequalsAscii(tok, "no")) {
        out = false;
        return true;
    }
    return false;
}

bool parseFloatToken(std::string_view tok, float& out) noexcept {
    tok = trimAscii(tok);
    if (tok.empty() || hasHexPrefix(tok)) return false;
    std::string buf(tok);
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(buf.c_str(), &end);
    if (errno != 0 || end != buf.c_str() + buf.size() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

void appendSprites(std::vector<HudSpriteCommand>& dst,
                   const std::vector<HudSpriteCommand>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
}

void appendTexts(std::vector<HudTextCommand>& dst,
                 const std::vector<HudTextCommand>& src) {
    dst.insert(dst.end(), src.begin(), src.end());
}

float finiteOr(float v, float fallback = 0.0f) noexcept {
    return std::isfinite(v) ? v : fallback;
}

float nonNegFinite(float v, float fallback = 0.0f) noexcept {
    return (std::isfinite(v) && v >= 0.0f) ? v : fallback;
}

} // namespace

const char* equipmentUseKindName(EquipmentUseKind kind) noexcept {
    switch (kind) {
        case EquipmentUseKind::StasisMine: return "stasismine";
        case EquipmentUseKind::Bait:       return "bait";
    }
    return "unknown";
}

HudRuntime::HudRuntime()
    : largeFont_(BitmapFontAtlas::makeDefaultLarge()),
      smallFont_(BitmapFontAtlas::makeDefaultSmall()) {
    config_.font = largeFont_.fallbackMetrics();
    callBox_.setTargets(makeDefaultCallBoxTargets());
}

bool HudRuntime::loadCatalog(const std::filesystem::path& stxDir,
                             std::vector<std::string>* errors) {
    const bool ok = catalog_.loadDirectory(stxDir, errors);
    if (!ok) {
        return false;
    }
    largeFont_.populateDigitsFromCatalog(catalog_, 1.0f);
    // Keep config_.font at its readable text metrics (10x16, advance=9) rather
    // than overwriting it with 64x64 hud_icon_0..9 digit sprite dimensions,
    // which otherwise pushes ammo/timer/binoc/area text far off its anchors
    // when rendered with the authentic Interface/fonts TGA font in HudD3D11Overlay.
    return true;
}

HudFrameOutput HudRuntime::update(const HudSnapshot& snapshot,
                                  double dtSec,
                                  const HudRuntimeInputs& inputs) {
    HudFrameOutput out{};
    HudSnapshot effective = snapshot;

    // Cancel active optics and callbox when player is dead (health <= 0 or NaN).
    if (!(effective.vitals.health > 0.0f)) {
        optics_.clearOptics();
        callBox_.unequip(&screens_);
        effective.callboxActive = false;
        pendingEquipmentEvents_.clear();
    } else {
        // Advance callbox timer before draining events.
        const double safeDt = (std::isfinite(dtSec) && dtSec > 0.0) ? dtSec : 0.0;
        callBox_.update(safeDt);
        out.equipmentUseEvents.swap(pendingEquipmentEvents_);
        stats_.drainedEquipmentEvents += out.equipmentUseEvents.size();
    }
    out.callBoxAudioEvents = callBox_.drainAudioEvents();
    stats_.drainedCallBoxEvents += out.callBoxAudioEvents.size();

    // Sync optics & callbox into snapshot and screen layout slots.
    optics_.applyToSnapshot(effective);
    optics_.syncScreenState(screens_, config_.viewportWidth);

    if (callBox_.isEquipped()) {
        callBox_.applyToSnapshot(effective);
        screens_.show(ScreenLayoutSlot::HudCallbox);
    } else {
        screens_.hide(ScreenLayoutSlot::HudCallbox);
    }

    if (effective.showHudTime) {
        screens_.show(ScreenLayoutSlot::HudTime);
    } else {
        screens_.hide(ScreenLayoutSlot::HudTime);
    }

    // Build base HUD layout.
    out.baseLayout = computeHudLayout(config_, effective);
    appendSprites(out.mergedSprites, out.baseLayout.sprites);
    appendTexts(out.mergedTexts, out.baseLayout.texts);

    // Build optics overlay when binoculars/NVG/scope are active.
    if (optics_.mode() != OpticsMode::None) {
        out.opticsLayout = optics_.buildOverlayLayout(config_.viewportWidth,
                                                      config_.viewportHeight,
                                                      smallFont_.fallbackMetrics());
        appendSprites(out.mergedSprites, out.opticsLayout.sprites);
        appendTexts(out.mergedTexts, out.opticsLayout.texts);
    }

    // Build callbox widget when equipped.
    if (callBox_.isEquipped()) {
        out.callBoxLayout = callBox_.buildLayout(config_, out.baseLayout.anchors);
        appendSprites(out.mergedSprites, out.callBoxLayout.sprites);
        appendTexts(out.mergedTexts, out.callBoxLayout.texts);
    }

    // Optional TSU key legend overlay.
    if (config_.clHud && (showTsuKeyLegend_ || inputs.showTsuKeyLegend)) {
        TsuKeyLegendConfig legendCfg{};
        legendCfg.font = smallFont_.fallbackMetrics();
        out.tsuKeyLegend = computeTsuKeyLegend(legendCfg);
        appendSprites(out.mergedSprites, out.tsuKeyLegend.sprites);
        appendTexts(out.mergedTexts, out.tsuKeyLegend.texts);
    }

    // Optional gameinfo modal/panel dialog.
    if (inputs.showGameInfoDialog) {
        HudDialogContent content = inputs.dialogContent;
        const BitmapFontMetrics fallback = smallFont_.fallbackMetrics();
        if (!std::isfinite(content.font.glyphWidth) || content.font.glyphWidth <= 0.0f) {
            content.font.glyphWidth = fallback.glyphWidth;
        }
        if (!std::isfinite(content.font.glyphHeight) || content.font.glyphHeight <= 0.0f) {
            content.font.glyphHeight = fallback.glyphHeight;
        }
        if (!std::isfinite(content.font.advanceX) || content.font.advanceX <= 0.0f) {
            content.font.advanceX = fallback.advanceX;
        }
        if (!std::isfinite(content.font.lineSpacing) || content.font.lineSpacing <= 0.0f) {
            content.font.lineSpacing = fallback.lineSpacing;
        }
        if (std::isfinite(inputs.dialogElapsedSeconds) && inputs.dialogElapsedSeconds > 0.0f) {
            content.elapsedSeconds = inputs.dialogElapsedSeconds;
        }
        out.dialogPanel = buildGameInfoPanel(config_.viewportWidth,
                                             config_.viewportHeight,
                                             inputs.dialogSlot,
                                             content);
        out.hasDialogPanel = true;
        screens_.show(inputs.dialogSlot, /*modal=*/true);
        appendSprites(out.mergedSprites, out.dialogPanel.sprites);
        appendTexts(out.mergedTexts, out.dialogPanel.texts);
    }

    // Deterministic back-to-front sprite ordering.
    sortHudSpritesByLayer(out.mergedSprites);

    out.activeFovDeg = optics_.effectiveFovDeg();
    out.hudDepth = finiteOr(clHudDepth_);

    ++stats_.updateCalls;
    stats_.mergedSpriteCount = out.mergedSprites.size();
    stats_.mergedTextCount = out.mergedTexts.size();
    return out;
}

bool HudRuntime::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        if (outMessage) *outMessage = "Single-line HUD command required.";
        return false;
    }
    const std::string_view trimmed = trimAscii(command);
    if (trimmed.empty()) {
        if (outMessage) *outMessage = "Empty HUD command (try: hud help)";
        return false;
    }

    const auto tokens = splitTokens(trimmed);
    if (tokens.empty()) {
        if (outMessage) *outMessage = "Empty HUD command (try: hud help)";
        return false;
    }

    const std::string first = toLowerAscii(tokens[0]);

    // hud <help|status|stats|anchors|fonts|screens|optics|callbox|crosshair|radar|equipment|sprite <stem>|sprites [prefix]>
    if (first == "hud") {
        if (tokens.size() == 1 || (tokens.size() == 2 && toLowerAscii(tokens[1]) == "status")) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatStatus();
            return true;
        }
        const std::string sub = toLowerAscii(tokens[1]);
        if (sub == "help" || sub == "status" || sub == "stats" || sub == "anchors" ||
            sub == "fonts" || sub == "screens" || sub == "cvars" || sub == "audit" ||
            sub == "optics" || sub == "callbox" || sub == "crosshair" || sub == "radar" ||
            sub == "equipment") {
            if (tokens.size() != 2) {
                if (outMessage) *outMessage = "Usage: hud " + sub;
                return false;
            }
            ++stats_.consoleCommands;
            if (outMessage) {
                if (sub == "help")           *outMessage = formatHelp();
                else if (sub == "status")    *outMessage = formatStatus();
                else if (sub == "stats")     *outMessage = formatStats();
                else if (sub == "anchors")   *outMessage = formatAnchors();
                else if (sub == "fonts")     *outMessage = formatFonts();
                else if (sub == "screens")   *outMessage = formatScreens();
                else if (sub == "cvars")     *outMessage = formatCvars();
                else if (sub == "audit")     *outMessage = formatAudit();
                else if (sub == "optics")    *outMessage = formatOptics();
                else if (sub == "callbox")   *outMessage = formatCallBox();
                else if (sub == "crosshair") *outMessage = formatCrosshair();
                else if (sub == "radar")     *outMessage = formatRadar();
                else if (sub == "equipment") *outMessage = formatEquipment();
            }
            return true;
        }
        if (sub == "sprites") {
            if (tokens.size() > 3) {
                if (outMessage) *outMessage = "Usage: hud sprites [prefix]";
                return false;
            }
            const std::string_view prefix = (tokens.size() == 3) ? tokens[2] : std::string_view{};
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatSprites(prefix);
            return true;
        }
        if (sub == "sprite") {
            if (tokens.size() != 3) {
                if (outMessage) *outMessage = "Usage: hud sprite <stem>";
                return false;
            }
            std::string msg;
            formatSpriteInfo(tokens[2], msg);
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = std::move(msg);
            return true;
        }
        if (outMessage) {
            *outMessage = "Unknown hud subcommand: " + sub;
        }
        return false;
    }

    // layout s|h|sm <layer> [target]
    if (first == "layout") {
        std::string delegateMsg;
        const bool ok = screens_.executeCommand(trimmed, outMessage ? &delegateMsg : nullptr);
        if (ok) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = std::string(trimmed);
        } else if (outMessage) {
            *outMessage = delegateMsg.empty()
                              ? "Usage: layout s|h|sm <layer> [target]"
                              : std::move(delegateMsg);
        }
        return ok;
    }

    // callbox <next|prev|use|stop|on|off> / usecallbox [0|1|on|off] (VA 0x005EF5C8)
    if (first == "callbox" || first == "usecallbox") {
        std::string delegateMsg;
        const bool ok = callBox_.executeCommand(trimmed, &screens_, outMessage ? &delegateMsg : nullptr);
        if (ok) {
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = std::string("callbox=") + callBoxPhaseName(callBox_.phase());
            }
        } else if (outMessage) {
            *outMessage = !delegateMsg.empty()
                              ? std::move(delegateMsg)
                              : (first == "callbox"
                                     ? "Usage: callbox <next|prev|use|stop|on|off>"
                                     : "Usage: usecallbox [0|1|on|off]");
        }
        return ok;
    }

    // usestasismine (VA 0x005EF5D4) / usebait (VA 0x005EF5E4)
    if (first == kCmdUseStasisMine || first == kCmdUseBait) {
        if (tokens.size() != 1) {
            if (outMessage) *outMessage = "Usage: " + first;
            return false;
        }
        const EquipmentUseKind kind = (first == kCmdUseStasisMine)
                                          ? EquipmentUseKind::StasisMine
                                          : EquipmentUseKind::Bait;
        pendingEquipmentEvents_.push_back(kind);
        ++stats_.consoleCommands;
        if (outMessage) {
            *outMessage = std::string("equip=") + equipmentUseKindName(kind);
        }
        return true;
    }

    // Optics console commands
    if (first == "setbinoc" || first == "setscope" || first == "setscopefov" ||
        first == "usebinoculars" || first == "usenightvision" || first == "usethermal" ||
        first == "loadscope" || first == "usescope" || first == "unusescope" ||
        first == "cl_scopeindex") {
        std::string delegateMsg;
        const bool ok = optics_.executeConsoleCommand(trimmed, outMessage ? &delegateMsg : nullptr);
        if (ok) {
            optics_.syncScreenState(screens_, config_.viewportWidth);
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = std::string("optics=") + opticsModeName(optics_.mode());
            }
        } else if (outMessage) {
            if (!delegateMsg.empty())           *outMessage = std::move(delegateMsg);
            else if (first == "setbinoc")       *outMessage = "Usage: setbinoc <0|1|on|off> [nightvision|0|1]";
            else if (first == "setscope")       *outMessage = "Usage: setscope <0|1|on|off> [index]";
            else if (first == "setscopefov")    *outMessage = "Usage: setscopefov <fovInt>";
            else if (first == "usebinoculars")  *outMessage = "Usage: usebinoculars [0|1|on|off]";
            else if (first == "usenightvision") *outMessage = "Usage: usenightvision [0|1|on|off]";
            else if (first == "usethermal")     *outMessage = "Usage: usethermal [0|1|on|off]";
            else if (first == "usescope")       *outMessage = "Usage: usescope [0|1|on|off] (requires loaded scope)";
            else if (first == "cl_scopeindex")  *outMessage = "Usage: cl_scopeindex <int>";
            else                                *outMessage = "Usage: " + first;
        }
        return ok;
    }

    // "[set] <cvar> <value>"
    std::size_t keyIdx = 0;
    if (first == "set") {
        if (tokens.size() < 3) {
            if (outMessage) *outMessage = "Usage: set <cvar> <value>";
            return false;
        }
        keyIdx = 1;
    }
    if (tokens.size() != keyIdx + 2) {
        if (outMessage) {
            *outMessage = "Usage: " + toLowerAscii(tokens[keyIdx]) + " <value>";
        }
        return false;
    }

    const std::string key = toLowerAscii(tokens[keyIdx]);
    const std::string_view val = tokens[keyIdx + 1];

    if (key == kCvarClHud) {
        bool b = false;
        if (!parseBoolToken(val, b)) {
            if (outMessage) *outMessage = "Usage: cl_hud <0|1|on|off>";
            return false;
        }
        config_.clHud = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_hud=1" : "cl_hud=0";
        return true;
    }
    if (key == kCvarClAmmoString) {
        bool b = false;
        if (!parseBoolToken(val, b)) {
            if (outMessage) *outMessage = "Usage: cl_ammostring <0|1|on|off>";
            return false;
        }
        config_.clAmmoString = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_ammostring=1" : "cl_ammostring=0";
        return true;
    }
    if (key == kCvarClShowWind) {
        bool b = false;
        if (!parseBoolToken(val, b)) {
            if (outMessage) *outMessage = "Usage: cl_showwind <0|1|on|off>";
            return false;
        }
        config_.clShowWind = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_showwind=1" : "cl_showwind=0";
        return true;
    }
    if (key == kCvarClLgunImage) {
        bool b = false;
        if (!parseBoolToken(val, b)) {
            if (outMessage) *outMessage = "Usage: cl_lgunimage <0|1|on|off>";
            return false;
        }
        config_.clLgunImage = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_lgunimage=1" : "cl_lgunimage=0";
        return true;
    }
    if (key == kCvarClHudDepth) {
        float d = 0.0f;
        if (!parseFloatToken(val, d)) {
            if (outMessage) *outMessage = "Usage: cl_huddepth <float>";
            return false;
        }
        clHudDepth_ = d;
        ++stats_.consoleCommands;
        if (outMessage) {
            std::ostringstream oss;
            oss << "cl_huddepth=" << std::fixed << std::setprecision(2) << clHudDepth_;
            *outMessage = oss.str();
        }
        return true;
    }
    if (key == kCvarClFov) {
        float fov = 0.0f;
        if (!parseFloatToken(val, fov)) {
            if (outMessage) *outMessage = "Usage: cl_fov <deg>";
            return false;
        }
        optics_.setBaseFovDeg(fov);
        ++stats_.consoleCommands;
        if (outMessage) {
            std::ostringstream oss;
            oss << "cl_fov=" << std::fixed << std::setprecision(2) << optics_.baseFovDeg();
            *outMessage = oss.str();
        }
        return true;
    }
    if (key == "tsu_key") {
        bool b = false;
        if (!parseBoolToken(val, b)) {
            if (outMessage) *outMessage = "Usage: tsu_key <0|1|on|off>";
            return false;
        }
        showTsuKeyLegend_ = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "tsu_key=1" : "tsu_key=0";
        return true;
    }
    if (key == "cl_scopeindex" && keyIdx == 1) {
        const std::size_t offset =
            static_cast<std::size_t>(tokens[keyIdx].data() - trimmed.data());
        std::string delegateMsg;
        const bool ok = optics_.executeConsoleCommand(
            trimmed.substr(offset), outMessage ? &delegateMsg : nullptr);
        if (ok) {
            optics_.syncScreenState(screens_, config_.viewportWidth);
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = "cl_scopeindex=" + std::to_string(optics_.scopeIndex());
            }
        } else if (outMessage) {
            *outMessage = delegateMsg.empty()
                              ? "Usage: set cl_scopeindex <int>"
                              : std::move(delegateMsg);
        }
        return ok;
    }

    if (outMessage) {
        *outMessage = "Unknown HUD command: " + key;
    }
    return false;
}

std::string HudRuntime::formatStatus() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "hud=" << (config_.clHud ? 1 : 0)
        << " ammo=" << (config_.clAmmoString ? 1 : 0)
        << " wind=" << (config_.clShowWind ? 1 : 0)
        << " lgun=" << (config_.clLgunImage ? 1 : 0)
        << " depth=" << finiteOr(clHudDepth_)
        << " optics=" << opticsModeName(optics_.mode())
        << " fov=" << optics_.effectiveFovDeg()
        << " callbox=" << callBoxPhaseName(callBox_.phase())
        << " tsu_key=" << (showTsuKeyLegend_ ? 1 : 0)
        << " sprites=" << stats_.mergedSpriteCount
        << " texts=" << stats_.mergedTextCount;
    return oss.str();
}

std::string HudRuntime::formatHelp() const {
    return "HUD commands:\n"
           " STATUS - Shows HUD cvar, optics, callbox, and frame stats\n"
           " STATS - Shows HUD runtime update, merge, event, and command counters\n"
           " CVARS - Shows HUD console variables and PrimalPrey.exe VAs\n"
           " AUDIT - Audits required HUD STX stems, fonts, and screen readiness\n"
           " HELP - Lists HUD diagnostic commands\n"
           " ANCHORS - Shows screens.scr anchor regions for active viewport\n"
           " FONTS - Shows f_16/f_11 bitmap font metrics and STX catalog size\n"
           " SCREENS - Shows active screens.scr layers and modal state\n"
           " OPTICS - Shows binoculars/scope mode, FOV, and showweapon rule\n"
           " CALLBOX - Shows SDECallBox phase, selected target, and lure list\n"
           " CROSSHAIR - Shows SDECrosshair scale, showweapon, and bar thresholds\n"
           " RADAR - Shows TSU radar disc config, wind flag, and sprite readiness\n"
           " EQUIPMENT - Shows pending equipment events and HUD cvars\n"
           " SPRITE <stem> - Shows STX catalog metadata for a sprite stem\n"
           " SPRITES [prefix] - Lists STX catalog stems with optional prefix filter";
}

std::string HudRuntime::formatStats() const {
    std::ostringstream oss;
    oss << "updates=" << stats_.updateCalls
        << " sprites=" << stats_.mergedSpriteCount
        << " texts=" << stats_.mergedTextCount
        << " drainedCallBox=" << stats_.drainedCallBoxEvents
        << " drainedEquip=" << stats_.drainedEquipmentEvents
        << " commands=" << stats_.consoleCommands;
    return oss.str();
}

std::string HudRuntime::formatCvars() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << kCvarClHud << "=" << (config_.clHud ? 1 : 0) << " (0x005EECFC)\n"
        << kCvarClAmmoString << "=" << (config_.clAmmoString ? 1 : 0) << " (0x005EED28)\n"
        << kCvarClHudDepth << "=" << finiteOr(clHudDepth_) << " (0x005EED4C)\n"
        << kCvarClShowWind << "=" << (config_.clShowWind ? 1 : 0) << " (0x005EEE04)\n"
        << kCvarClLgunImage << "=" << (config_.clLgunImage ? 1 : 0) << " (0x005EEE24)\n"
        << kCvarClFov << "=" << optics_.baseFovDeg() << " (0x005EEE5C)\n"
        << "cl_scopeindex=" << optics_.scopeIndex() << " (0x005EEE38)\n"
        << "tsu_key=" << (showTsuKeyLegend_ ? 1 : 0);
    return oss.str();
}

std::string HudRuntime::formatAudit() const {
    static constexpr const char* kCoreStems[] = {
        "tsu",
        "tsu_map",
        "tsu_compass",
        "tsu_beam",
        "tsu_blip_player",
        "tsu_blip_dino", // TSUBlips-tsu_blip_dino--24-0 (0x005F2534)
        "hud_compass",
        "hud_icon_0",
        "hud_icon_1",
        "hud_icon_2",
        "hud_icon_3",
        "hud_icon_4",
        "hud_icon_5",
        "hud_icon_6",
        "hud_icon_7",
        "hud_icon_8",
        "hud_icon_9",
    };
    int present = 0;
    std::ostringstream missing;
    for (const char* stem : kCoreStems) {
        if (catalog_.find(stem) != nullptr) {
            ++present;
        } else {
            if (missing.tellp() > 0) missing << ",";
            missing << stem;
        }
    }
    const int total = static_cast<int>(sizeof(kCoreStems) / sizeof(kCoreStems[0]));
    std::ostringstream oss;
    oss << "hudAudit: catalog=" << catalog_.size()
        << " coreStems=" << present << "/" << total
        << " complete=" << (present == total ? 1 : 0)
        << " f16Glyphs=" << largeFont_.glyphCount()
        << " f11Glyphs=" << smallFont_.glyphCount()
        << " modal=" << (screens_.hasModalDialog() ? 1 : 0);
    if (missing.tellp() > 0) {
        oss << " missing=" << missing.str();
    }
    return oss.str();
}

std::string HudRuntime::formatAnchors() const {
    const HudScreenAnchors a = computeHudScreenAnchors(config_.viewportWidth,
                                                       config_.viewportHeight);
    const float safeW = nonNegFinite(config_.viewportWidth);
    const float safeH = nonNegFinite(config_.viewportHeight);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "viewport=" << safeW << "x" << safeH
        << " binocRes=" << (a.binocHighRes ? "hires" : "lowres")
        << "\n"
        << " hudweapon: x=" << a.hudWeapon.x << " y=" << a.hudWeapon.y
        << " w=" << a.hudWeapon.w << " h=" << a.hudWeapon.h << " (0x005F1030)\n"
        << " hudcallbox: x=" << a.hudCallbox.x << " y=" << a.hudCallbox.y
        << " w=" << a.hudCallbox.w << " h=" << a.hudCallbox.h << " (0x005F18E4)\n"
        << " hudtime: x=" << a.hudTime.x << " y=" << a.hudTime.y
        << " w=" << a.hudTime.w << " h=" << a.hudTime.h << " (0x005F5418)\n"
        << " binocinfo: x=" << a.binocInfo.x << " y=" << a.binocInfo.y
        << " w=" << a.binocInfo.w << " h=" << a.binocInfo.h
        << " (" << (a.binocHighRes ? "0x005F16B8" : "0x005F16E4") << ")";
    return oss.str();
}

std::string HudRuntime::formatFonts() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "large(" << largeFont_.name() << ", 0x005F8B4C):"
        << " glyphs=" << largeFont_.glyphCount()
        << " fallback=" << largeFont_.fallbackMetrics().glyphWidth << "x"
        << largeFont_.fallbackMetrics().glyphHeight
        << " adv=" << largeFont_.fallbackMetrics().advanceX
        << " line=" << largeFont_.fallbackMetrics().lineSpacing << "\n"
        << "small(" << smallFont_.name() << ", 0x005F94AC):"
        << " glyphs=" << smallFont_.glyphCount()
        << " fallback=" << smallFont_.fallbackMetrics().glyphWidth << "x"
        << smallFont_.fallbackMetrics().glyphHeight
        << " adv=" << smallFont_.fallbackMetrics().advanceX
        << " line=" << smallFont_.fallbackMetrics().lineSpacing << "\n"
        << "config.font=" << nonNegFinite(config_.font.glyphWidth) << "x"
        << nonNegFinite(config_.font.glyphHeight)
        << " adv=" << nonNegFinite(config_.font.advanceX)
        << " line=" << nonNegFinite(config_.font.lineSpacing)
        << " catalogSprites=" << catalog_.size();
    return oss.str();
}

std::string HudRuntime::formatScreens() const {
    static constexpr const char* kLayers[] = {
        "hudweapon",
        "hudcallbox",
        "hud",
        "binocinfo",
        "gameinfo",
    };
    std::ostringstream oss;
    oss << "modal=" << (screens_.hasModalDialog() ? 1 : 0)
        << " logEntries=" << screens_.commandLog().size();
    for (const char* layer : kLayers) {
        const auto active = screens_.activeInLayer(layer);
        oss << "\n " << layer << "=";
        if (active.has_value()) {
            oss << screenSlotTarget(*active);
        } else {
            oss << "hidden";
        }
    }
    return oss.str();
}

std::string HudRuntime::formatOptics() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "mode=" << opticsModeName(optics_.mode())
        << " scopeLoaded=" << (optics_.hasScopeLoaded() ? 1 : 0)
        << " scopeIndex=" << optics_.scopeIndex()
        << " baseFov=" << optics_.baseFovDeg()
        << " scopeFov=" << optics_.scopeFovDeg()
        << " scopeFovInt=" << optics_.scopeFovInt()
        << " effectiveFov=" << optics_.effectiveFovDeg()
        << " zoom=" << optics_.effectiveZoomFactor() << "x"
        << " showWeapon=" << (optics_.showsWeapon() ? 1 : 0);
    if (optics_.hasTarget()) {
        oss << " target=" << optics_.targetDinoName()
            << " dist=" << optics_.targetDistanceMeters()
            << " bearing=" << optics_.targetBearingDeg();
    }
    return oss.str();
}

std::string HudRuntime::formatCallBox() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "phase=" << callBoxPhaseName(callBox_.phase())
        << " equipped=" << (callBox_.isEquipped() ? 1 : 0)
        << " calling=" << (callBox_.isCalling() ? 1 : 0)
        << " index=" << callBox_.selectedIndex()
        << " targets=" << callBox_.targets().size()
        << " elapsed=" << callBox_.elapsedCallSec()
        << "/" << callBox_.callDurationSec()
        << " pendingAudio=" << callBox_.pendingAudioEventCount()
        << " (0x005F1730)";
    if (const CallBoxTarget* sel = callBox_.selectedTarget()) {
        oss << "\n selected=" << sel->dinoName
            << " roar=" << sel->roarStem
            << " range=" << sel->lureRangeMeters
            << " special=" << (sel->isSpecialGroup ? 1 : 0);
    }
    return oss.str();
}

std::string HudRuntime::formatCrosshair() const {
    const ReticleMode mode = optics_.activeReticleMode();
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "modelScale=" << kSdeCrosshairModelScale
        << " showWeapon=" << (optics_.showsWeapon() ? 1 : 0)
        << " raycastMs=" << kCrosshairTargetRaycastIntervalMs
        << " raycastRange=" << kCrosshairTargetRaycastRange
        << " segments=" << kCrosshairBarSegmentCount
        << " paletteStride=" << kCrosshairBarPaletteStride
        << " activeReticle=" << reticleSpriteStem(mode, ReticleColor::Neutral)
        << " (0x005C1B30)";
    return oss.str();
}

std::string HudRuntime::formatRadar() const {
    static constexpr const char* kRadarStems[] = {
        "tsu",
        "tsu_map",
        "tsu_compass",
        "tsu_beam",
        "tsu_blip_player",
        "hud_compass",
    };
    int present = 0;
    std::ostringstream missing;
    for (const char* stem : kRadarStems) {
        if (catalog_.find(stem) != nullptr) {
            ++present;
        } else {
            if (missing.tellp() > 0) missing << ",";
            missing << stem;
        }
    }
    const int total = static_cast<int>(sizeof(kRadarStems) / sizeof(kRadarStems[0]));
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "cl_hud=" << (config_.clHud ? 1 : 0)
        << " showRadarDisc=" << (config_.showRadarDisc ? 1 : 0)
        << " range=" << nonNegFinite(config_.radarRange)
        << " cl_showwind=" << (config_.clShowWind ? 1 : 0)
        << " tsu_key=" << (showTsuKeyLegend_ ? 1 : 0)
        << " sprites=" << present << "/" << total;
    if (missing.tellp() > 0) {
        oss << " missing=" << missing.str();
    }
    return oss.str();
}

std::string HudRuntime::formatEquipment() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << "cl_huddepth=" << finiteOr(clHudDepth_)
        << " cl_lgunimage=" << (config_.clLgunImage ? 1 : 0)
        << " cl_fov=" << optics_.baseFovDeg()
        << " tsu_key=" << (showTsuKeyLegend_ ? 1 : 0)
        << " pending=" << pendingEquipmentEvents_.size()
        << " drained=" << stats_.drainedEquipmentEvents;
    if (!pendingEquipmentEvents_.empty()) {
        oss << " queue=";
        for (std::size_t i = 0; i < pendingEquipmentEvents_.size(); ++i) {
            if (i > 0) oss << ",";
            oss << equipmentUseKindName(pendingEquipmentEvents_[i]);
        }
    }
    return oss.str();
}

bool HudRuntime::formatSpriteInfo(std::string_view stem, std::string& outMessage) const {
    const std::string normalized = HudSpriteCatalog::normalizeStxStem(stem);
    const HudSpriteMeta* meta = catalog_.find(normalized);
    if (!meta) {
        outMessage = "sprite not found: " + normalized;
        return false;
    }
    std::ostringstream oss;
    oss << "sprite=" << meta->stem
        << " file=" << meta->filename
        << " size=" << meta->width << "x" << meta->height
        << " regions=" << meta->regionCount
        << " alpha=" << (meta->hasAlphaMask ? 1 : 0);
    outMessage = oss.str();
    return true;
}

std::string HudRuntime::formatSprites(std::string_view prefix) const {
    const std::string lowerPrefix = toLowerAscii(prefix);
    std::vector<const HudSpriteMeta*> matches;
    for (const auto& [stem, meta] : catalog_.entries()) {
        if (lowerPrefix.empty() ||
            toLowerAscii(stem).rfind(lowerPrefix, 0) == 0) {
            matches.push_back(&meta);
        }
    }
    std::ostringstream oss;
    oss << "matched=" << matches.size()
        << " total=" << catalog_.size();
    if (!lowerPrefix.empty()) {
        oss << " prefix=" << lowerPrefix;
    }
    for (const HudSpriteMeta* m : matches) {
        oss << "\n " << m->stem
            << " " << m->width << "x" << m->height
            << " r=" << m->regionCount
            << " a=" << (m->hasAlphaMask ? 1 : 0);
    }
    return oss.str();
}

void HudRuntime::reset() {
    config_ = HudConfig{};
    largeFont_ = BitmapFontAtlas::makeDefaultLarge();
    smallFont_ = BitmapFontAtlas::makeDefaultSmall();
    config_.font = largeFont_.fallbackMetrics();
    screens_.reset();
    optics_.clearOptics();
    callBox_.reset();
    callBox_.setTargets(makeDefaultCallBoxTargets());
    pendingEquipmentEvents_.clear();
    clHudDepth_ = 0.0f;
    showTsuKeyLegend_ = false;
    stats_ = HudRuntimeStats{};
}

} // namespace pp::hud
