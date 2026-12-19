#include "hud/hud_runtime.hpp"

#include <algorithm>
#include <cctype>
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

bool parseBoolToken(std::string_view tok, bool& out) noexcept {
    const std::string lower = toLowerAscii(tok);
    if (lower == "1" || lower == "on" || lower == "true" || lower == "yes") {
        out = true;
        return true;
    }
    if (lower == "0" || lower == "off" || lower == "false" || lower == "no") {
        out = false;
        return true;
    }
    return false;
}

bool parseFloatToken(std::string_view tok, float& out) noexcept {
    if (tok.empty()) return false;
    std::string buf(tok);
    char* end = nullptr;
    const float v = std::strtof(buf.c_str(), &end);
    if (end == buf.c_str() || *end != '\0') return false;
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
    BitmapFontMetrics derived{};
    if (catalog_.deriveDigitFontMetrics(derived, 1.0f)) {
        config_.font = derived;
    }
    return true;
}

HudFrameOutput HudRuntime::update(const HudSnapshot& snapshot,
                                  double dtSec,
                                  const HudRuntimeInputs& inputs) {
    HudFrameOutput out{};
    HudSnapshot effective = snapshot;

    // Cancel active optics and callbox when player is dead (health <= 0).
    if (effective.vitals.health <= 0.0f) {
        optics_.clearOptics();
        callBox_.unequip(&screens_);
        effective.callboxActive = false;
        pendingEquipmentEvents_.clear();
    } else {
        // Advance callbox timer before draining events.
        callBox_.update(dtSec);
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
        if (content.font.glyphWidth <= 0.0f) {
            content.font = smallFont_.fallbackMetrics();
        }
        if (inputs.dialogElapsedSeconds > 0.0f) {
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
    out.hudDepth = clHudDepth_;

    ++stats_.updateCalls;
    stats_.mergedSpriteCount = out.mergedSprites.size();
    stats_.mergedTextCount = out.mergedTexts.size();
    return out;
}

bool HudRuntime::executeConsoleCommand(std::string_view command, std::string* outMessage) {
    const std::string_view trimmed = trimAscii(command);
    if (trimmed.empty()) return false;

    const auto tokens = splitTokens(trimmed);
    if (tokens.empty()) return false;

    const std::string first = toLowerAscii(tokens[0]);

    // hud <help|status|anchors|fonts|screens|optics|sprite <stem>>
    if (first == "hud") {
        if (tokens.size() == 1 || (tokens.size() == 2 && toLowerAscii(tokens[1]) == "status")) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatStatus();
            return true;
        }
        const std::string sub = toLowerAscii(tokens[1]);
        if (tokens.size() == 2 && sub == "help") {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatHelp();
            return true;
        }
        if (tokens.size() == 2 && sub == "anchors") {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatAnchors();
            return true;
        }
        if (tokens.size() == 2 && sub == "fonts") {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatFonts();
            return true;
        }
        if (tokens.size() == 2 && sub == "screens") {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatScreens();
            return true;
        }
        if (tokens.size() == 2 && sub == "optics") {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = formatOptics();
            return true;
        }
        if (tokens.size() == 3 && sub == "sprite") {
            std::string msg;
            formatSpriteInfo(tokens[2], msg);
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = std::move(msg);
            return true;
        }
        return false;
    }

    // layout s|h|sm <layer> [target]
    if (first == "layout") {
        const bool ok = screens_.executeCommand(trimmed);
        if (ok) {
            ++stats_.consoleCommands;
            if (outMessage) *outMessage = std::string(trimmed);
        }
        return ok;
    }

    // callbox <next|prev|use|stop|on|off> / usecallbox [0|1|on|off] (VA 0x005EF5C8)
    if (first == "callbox" || first == "usecallbox") {
        const bool ok = callBox_.executeCommand(trimmed, &screens_);
        if (ok) {
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = std::string("callbox=") + callBoxPhaseName(callBox_.phase());
            }
        }
        return ok;
    }

    // usestasismine (VA 0x005EF5D4) / usebait (VA 0x005EF5E4)
    if (first == kCmdUseStasisMine || first == kCmdUseBait) {
        if (tokens.size() != 1) return false;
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
        const bool ok = optics_.executeConsoleCommand(trimmed);
        if (ok) {
            optics_.syncScreenState(screens_, config_.viewportWidth);
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = std::string("optics=") + opticsModeName(optics_.mode());
            }
        }
        return ok;
    }

    // "[set] <cvar> <value>"
    std::size_t keyIdx = 0;
    if (first == "set" && tokens.size() >= 3) {
        keyIdx = 1;
    }
    if (keyIdx + 1 >= tokens.size()) return false;

    const std::string key = toLowerAscii(tokens[keyIdx]);
    const std::string_view val = tokens[keyIdx + 1];

    if (key == kCvarClHud) {
        bool b = false;
        if (!parseBoolToken(val, b)) return false;
        config_.clHud = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_hud=1" : "cl_hud=0";
        return true;
    }
    if (key == kCvarClAmmoString) {
        bool b = false;
        if (!parseBoolToken(val, b)) return false;
        config_.clAmmoString = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_ammostring=1" : "cl_ammostring=0";
        return true;
    }
    if (key == kCvarClShowWind) {
        bool b = false;
        if (!parseBoolToken(val, b)) return false;
        config_.clShowWind = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_showwind=1" : "cl_showwind=0";
        return true;
    }
    if (key == kCvarClLgunImage) {
        bool b = false;
        if (!parseBoolToken(val, b)) return false;
        config_.clLgunImage = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "cl_lgunimage=1" : "cl_lgunimage=0";
        return true;
    }
    if (key == kCvarClHudDepth) {
        float d = 0.0f;
        if (!parseFloatToken(val, d)) return false;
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
        if (!parseFloatToken(val, fov)) return false;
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
        if (!parseBoolToken(val, b)) return false;
        showTsuKeyLegend_ = b;
        ++stats_.consoleCommands;
        if (outMessage) *outMessage = b ? "tsu_key=1" : "tsu_key=0";
        return true;
    }
    if (key == "cl_scopeindex" && keyIdx == 1) {
        const std::size_t offset =
            static_cast<std::size_t>(tokens[keyIdx].data() - trimmed.data());
        const bool ok = optics_.executeConsoleCommand(trimmed.substr(offset));
        if (ok) {
            optics_.syncScreenState(screens_, config_.viewportWidth);
            ++stats_.consoleCommands;
            if (outMessage) {
                *outMessage = "cl_scopeindex=" + std::to_string(optics_.scopeIndex());
            }
        }
        return ok;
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
        << " depth=" << clHudDepth_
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
           " HELP - Lists HUD diagnostic commands\n"
           " ANCHORS - Shows screens.scr anchor regions for active viewport\n"
           " FONTS - Shows f_16/f_11 bitmap font metrics and STX catalog size\n"
           " SCREENS - Shows active screens.scr layers and modal state\n"
           " OPTICS - Shows binoculars/scope mode, FOV, and showweapon rule\n"
           " SPRITE <stem> - Shows STX catalog metadata for a sprite stem";
}

std::string HudRuntime::formatAnchors() const {
    const HudScreenAnchors a = computeHudScreenAnchors(config_.viewportWidth,
                                                       config_.viewportHeight);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "viewport=" << config_.viewportWidth << "x" << config_.viewportHeight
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
        << "config.font=" << config_.font.glyphWidth << "x" << config_.font.glyphHeight
        << " adv=" << config_.font.advanceX
        << " line=" << config_.font.lineSpacing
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

void HudRuntime::reset() noexcept {
    config_ = HudConfig{};
    largeFont_ = BitmapFontAtlas::makeDefaultLarge();
    smallFont_ = BitmapFontAtlas::makeDefaultSmall();
    config_.font = largeFont_.fallbackMetrics();
    screens_.reset();
    optics_.clearOptics();
    callBox_.reset();
    pendingEquipmentEvents_.clear();
    clHudDepth_ = 0.0f;
    showTsuKeyLegend_ = false;
    stats_ = HudRuntimeStats{};
}

} // namespace pp::hud
