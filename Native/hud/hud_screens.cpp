#include "hud/hud_screens.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>

namespace pp::hud {

namespace {

constexpr std::array<ScreenSlotDescriptor, 14> kSlotTable = {{
    {ScreenLayoutSlot::HudWeapon, "hudweapon", "screens.scr:hudweapon"},
    {ScreenLayoutSlot::HudCallbox, "hudcallbox", "screens.scr:hudcallbox"},
    {ScreenLayoutSlot::HudTime, "hud", "screens.scr:hudtime"},
    {ScreenLayoutSlot::BinocInfoHiRes, "binocinfo", "screens.scr:hiresbinoc"},
    {ScreenLayoutSlot::BinocInfoLowRes, "binocinfo", "screens.scr:lowresbinoc"},
    {ScreenLayoutSlot::MissionDialog, "gameinfo", "screens.scr:missiondialog"},
    {ScreenLayoutSlot::MissionStartDialog, "gameinfo", "screens.scr:missionstartdialog"},
    {ScreenLayoutSlot::MissionCompleteDialog, "gameinfo", "screens.scr:missioncompletedialog"},
    {ScreenLayoutSlot::WinDialog, "gameinfo", "screens.scr:windialog"},
    {ScreenLayoutSlot::TrophyDialog, "gameinfo", "screens.scr:trophydialog"},
    {ScreenLayoutSlot::DescribeDino, "gameinfo", "screens.scr:describedino"},
    {ScreenLayoutSlot::PrizeDialog, "gameinfo", "screens.scr:prizedialog"},
    {ScreenLayoutSlot::ItemUsedDialog, "hud", "screens.scr:itemuseddialog"},
    {ScreenLayoutSlot::OutOfBounds, "hud", "screens.scr:outofbounds"},
}};

std::string defaultTitleForSlot(ScreenLayoutSlot slot) {
    switch (slot) {
        case ScreenLayoutSlot::MissionDialog: return "MISSION BRIEFING";
        case ScreenLayoutSlot::MissionStartDialog: return "MISSION START";
        case ScreenLayoutSlot::MissionCompleteDialog: return "MISSION COMPLETE";
        case ScreenLayoutSlot::WinDialog: return "HUNT SUCCESSFUL";
        case ScreenLayoutSlot::TrophyDialog: return "TROPHY RECORDED";
        case ScreenLayoutSlot::DescribeDino: return "DINOPEDIA ENTRY";
        case ScreenLayoutSlot::PrizeDialog: return "PRIZE TROPHY";
        case ScreenLayoutSlot::ItemUsedDialog: return "ITEM USED";
        case ScreenLayoutSlot::OutOfBounds: return "OUT OF BOUNDS";
        case ScreenLayoutSlot::BinocInfoHiRes:
        case ScreenLayoutSlot::BinocInfoLowRes: return "BINOCULARS";
        case ScreenLayoutSlot::HudWeapon: return "WEAPON";
        case ScreenLayoutSlot::HudCallbox: return "CALLBOX";
        case ScreenLayoutSlot::HudTime: return "TIME";
    }
    return "INFO";
}

float clampToFloat(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    constexpr double kMaxF = static_cast<double>(std::numeric_limits<float>::max());
    if (v > kMaxF) return std::numeric_limits<float>::max();
    if (v < -kMaxF) return -std::numeric_limits<float>::max();
    return static_cast<float>(v);
}

std::string formatElapsedMmSs(float seconds) {
    const float safeSec =
        (std::isfinite(seconds) && seconds > 0.0f) ? std::min(seconds, 359999.0f) : 0.0f;
    const int total = static_cast<int>(std::floor(safeSec));
    const int mm = total / 60;
    const int ss = total % 60;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mm, ss);
    return buf;
}

} // namespace

ScreenSlotDescriptor screenSlotDescriptor(ScreenLayoutSlot slot) noexcept {
    for (const auto& entry : kSlotTable) {
        if (entry.slot == slot) {
            return entry;
        }
    }
    return kSlotTable.front();
}

const char* screenSlotLayer(ScreenLayoutSlot slot) noexcept {
    return screenSlotDescriptor(slot).layer;
}

const char* screenSlotTarget(ScreenLayoutSlot slot) noexcept {
    return screenSlotDescriptor(slot).target;
}

std::optional<ScreenLayoutSlot> findScreenSlot(std::string_view layer,
                                               std::string_view target) noexcept {
    for (const auto& entry : kSlotTable) {
        if (layer == entry.layer && target == entry.target) {
            return entry.slot;
        }
    }
    return std::nullopt;
}

std::string formatLayoutCommand(ScreenCommandOp op, ScreenLayoutSlot slot) {
    const auto desc = screenSlotDescriptor(slot);
    const char* verb = "s";
    switch (op) {
        case ScreenCommandOp::Show: verb = "s"; break;
        case ScreenCommandOp::Hide: verb = "h"; break;
        case ScreenCommandOp::ShowModal: verb = "sm"; break;
    }
    std::string cmd = "layout ";
    cmd += verb;
    cmd += ' ';
    cmd += desc.layer;
    cmd += ' ';
    cmd += desc.target;
    return cmd;
}

bool parseLayoutCommand(std::string_view command, ScreenLayoutCommand& out) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        return false;
    }
    std::vector<std::string> tokens;
    std::string cur;
    for (char c : command) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!cur.empty()) {
                tokens.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        tokens.push_back(std::move(cur));
    }

    if (tokens.size() < 3 || tokens.size() > 4 || tokens[0] != "layout") {
        return false;
    }

    ScreenCommandOp op = ScreenCommandOp::Show;
    if (tokens[1] == "s") {
        op = ScreenCommandOp::Show;
    } else if (tokens[1] == "h") {
        op = ScreenCommandOp::Hide;
    } else if (tokens[1] == "sm") {
        op = ScreenCommandOp::ShowModal;
    } else {
        return false;
    }

    // "layout s" and "layout sm" require a target; "layout h" may omit it (e.g. "layout h binocinfo").
    if (op != ScreenCommandOp::Hide && tokens.size() < 4) {
        return false;
    }

    out.op = op;
    out.layer = tokens[2];
    out.target = (tokens.size() >= 4) ? tokens[3] : std::string{};
    out.raw = std::string(command);
    return true;
}

void HudScreenState::show(ScreenLayoutSlot slot, bool modal) {
    const auto desc = screenSlotDescriptor(slot);
    const std::string layer(desc.layer);
    activeByLayer_[layer] = slot;
    modalByLayer_[layer] = modal;
    recordCommand(modal ? ScreenCommandOp::ShowModal : ScreenCommandOp::Show, layer, desc.target);
}

void HudScreenState::hide(ScreenLayoutSlot slot) {
    const auto desc = screenSlotDescriptor(slot);
    const std::string layer(desc.layer);
    auto it = activeByLayer_.find(layer);
    if (it != activeByLayer_.end() && it->second == slot) {
        activeByLayer_.erase(it);
        modalByLayer_.erase(layer);
    }
    recordCommand(ScreenCommandOp::Hide, layer, desc.target);
}

void HudScreenState::hideLayer(std::string_view layer) {
    const std::string key(layer);
    activeByLayer_.erase(key);
    modalByLayer_.erase(key);
    recordCommand(ScreenCommandOp::Hide, key, {});
}

void HudScreenState::setBinocVisible(bool visible, float viewportW) {
    if (visible) {
        // Matches HudScreenAnchors threshold (PLACEHOLDER: pending PrimalPrey.exe parity).
        const ScreenLayoutSlot slot = (std::isfinite(viewportW) && viewportW >= 800.0f)
                                          ? ScreenLayoutSlot::BinocInfoHiRes
                                          : ScreenLayoutSlot::BinocInfoLowRes;
        show(slot, false);
    } else {
        hideLayer("binocinfo");
    }
}

bool HudScreenState::executeCommand(std::string_view command, std::string* outMessage) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        if (outMessage) *outMessage = "Single-line layout command required.";
        return false;
    }
    ScreenLayoutCommand parsed{};
    if (!parseLayoutCommand(command, parsed)) {
        if (outMessage) *outMessage = "Usage: layout s|h|sm <layer> [target]";
        return false;
    }

    if (parsed.op == ScreenCommandOp::Hide) {
        if (parsed.target.empty()) {
            hideLayer(parsed.layer);
            if (outMessage) *outMessage = std::string(command);
            return true;
        }
        auto slot = findScreenSlot(parsed.layer, parsed.target);
        if (!slot) {
            if (outMessage) {
                *outMessage = "Unknown layout slot: " + parsed.layer + " " + parsed.target;
            }
            return false;
        }
        hide(*slot);
        if (outMessage) *outMessage = std::string(command);
        return true;
    }

    auto slot = findScreenSlot(parsed.layer, parsed.target);
    if (!slot) {
        if (outMessage) {
            *outMessage = "Unknown layout slot: " + parsed.layer + " " + parsed.target;
        }
        return false;
    }
    show(*slot, parsed.op == ScreenCommandOp::ShowModal);
    if (outMessage) *outMessage = std::string(command);
    return true;
}

bool HudScreenState::isVisible(ScreenLayoutSlot slot) const noexcept {
    const auto desc = screenSlotDescriptor(slot);
    auto it = activeByLayer_.find(desc.layer);
    return it != activeByLayer_.end() && it->second == slot;
}

std::optional<ScreenLayoutSlot> HudScreenState::activeInLayer(std::string_view layer) const noexcept {
    auto it = activeByLayer_.find(std::string(layer));
    if (it == activeByLayer_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool HudScreenState::hasModalDialog() const noexcept {
    for (const auto& kv : modalByLayer_) {
        if (kv.second) {
            return true;
        }
    }
    return false;
}

void HudScreenState::reset() noexcept {
    activeByLayer_.clear();
    modalByLayer_.clear();
    log_.clear();
}

void HudScreenState::recordCommand(ScreenCommandOp op,
                                   const std::string& layer,
                                   const std::string& target) {
    if (maxLogEntries_ == 0) {
        return;
    }
    if (log_.size() >= maxLogEntries_) {
        log_.erase(log_.begin());
    }
    ScreenLayoutCommand entry{};
    entry.op = op;
    entry.layer = layer;
    entry.target = target;
    entry.raw = "layout ";
    switch (op) {
        case ScreenCommandOp::Show: entry.raw += 's'; break;
        case ScreenCommandOp::Hide: entry.raw += 'h'; break;
        case ScreenCommandOp::ShowModal: entry.raw += "sm"; break;
    }
    entry.raw += ' ';
    entry.raw += layer;
    if (!target.empty()) {
        entry.raw += ' ';
        entry.raw += target;
    }
    log_.push_back(std::move(entry));
}

std::vector<std::string> wrapHudText(std::string_view text,
                                     const BitmapFontMetrics& font,
                                     float maxWidthPixels,
                                     float scale) {
    std::vector<std::string> lines;
    if (text.empty()) {
        return lines;
    }
    if (!std::isfinite(maxWidthPixels) || maxWidthPixels <= 0.0f) {
        lines.emplace_back(text);
        return lines;
    }

    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t eol = text.find_first_of("\r\n", pos);
        const std::string_view segment =
            (eol == std::string_view::npos) ? text.substr(pos) : text.substr(pos, eol - pos);

        std::istringstream iss{std::string(segment)};
        std::string word;
        std::string current;
        bool anyWord = false;
        while (iss >> word) {
            anyWord = true;
            if (current.empty()) {
                current = word;
            } else {
                const std::string candidate = current + " " + word;
                if (font.measureTextWidth(candidate, scale) <= maxWidthPixels) {
                    current = candidate;
                } else {
                    lines.push_back(std::move(current));
                    current = word;
                }
            }
        }
        if (anyWord) {
            lines.push_back(std::move(current));
        } else if (eol != std::string_view::npos || pos > 0) {
            lines.emplace_back();
        }

        if (eol == std::string_view::npos) {
            break;
        }
        if (text[eol] == '\r' && (eol + 1) < text.size() && text[eol + 1] == '\n') {
            pos = eol + 2;
        } else {
            pos = eol + 1;
        }
    }
    return lines;
}

HudPanelLayout buildGameInfoPanel(float viewportW,
                                  float viewportH,
                                  ScreenLayoutSlot slot,
                                  const HudDialogContent& content) {
    HudPanelLayout panel{};
    panel.slot = slot;

    const double w = (std::isfinite(viewportW) && viewportW > 1.0f)
                         ? static_cast<double>(viewportW)
                         : 1.0;
    const double h = (std::isfinite(viewportH) && viewportH > 1.0f)
                         ? static_cast<double>(viewportH)
                         : 1.0;

    // PLACEHOLDER: pending PrimalPrey.exe parity (screens.scr not extracted yet).
    const double panelW = std::min(520.0, w * 0.72);
    const double panelH = std::min(340.0, h * 0.68);
    const double pad = 18.0;
    panel.bounds = {
        clampToFloat((w - panelW) * 0.5),
        clampToFloat((h - panelH) * 0.5),
        clampToFloat(panelW),
        clampToFloat(panelH),
    };

    // Backdrop panel + top header bar.
    panel.sprites.push_back({
        "panel_bg",
        "hud_bar_solid_unavailable",
        panel.bounds,
        {12, 18, 16, 224},
        CrosshairBlendMode::AlphaBlend,
        0.0f,
        1.0f,
        1.0f,
        20,
    });
    panel.sprites.push_back({
        "panel_header",
        "hud_bar_solid_full",
        {panel.bounds.x, panel.bounds.y, panel.bounds.w, 34.0f},
        {48, 86, 62, 235},
        CrosshairBlendMode::AlphaBlend,
        0.0f,
        1.0f,
        1.0f,
        21,
    });

    const double panelX = static_cast<double>(panel.bounds.x);
    const double panelY = static_cast<double>(panel.bounds.y);
    const double panelBottom = panelY + static_cast<double>(panel.bounds.h);

    const std::string title = content.title.empty() ? defaultTitleForSlot(slot) : content.title;
    panel.texts.push_back({
        "panel_title",
        title,
        clampToFloat(panelX + pad),
        clampToFloat(panelY + 9.0),
        1.1f,
        {240, 248, 220, 255},
        22,
    });

    double cursorY = panelY + 48.0;
    const float textMaxW = clampToFloat(std::max(40.0, static_cast<double>(panel.bounds.w) - pad * 2.0));
    const double maxBodyY = panelBottom - (content.showStats ? 72.0 : 40.0);
    const double lineSpacing =
        (std::isfinite(content.font.lineSpacing) && content.font.lineSpacing > 0.0f)
            ? static_cast<double>(content.font.lineSpacing)
            : 16.0;
    int lineIdx = 0;

    for (const auto& paragraph : content.bodyLines) {
        if (cursorY + lineSpacing > maxBodyY) {
            break;
        }
        const auto wrapped = wrapHudText(paragraph, content.font, textMaxW, 1.0f);
        for (const auto& line : wrapped) {
            if (cursorY + lineSpacing > maxBodyY) {
                break;
            }
            panel.texts.push_back({
                "panel_body_" + std::to_string(lineIdx++),
                line,
                clampToFloat(panelX + pad),
                clampToFloat(cursorY),
                1.0f,
                {220, 226, 214, 255},
                22,
            });
            cursorY += lineSpacing;
        }
    }

    if (content.showStats) {
        const float safeWeight =
            (std::isfinite(content.trophyWeightKg) && content.trophyWeightKg > 0.0f)
                ? content.trophyWeightKg
                : 0.0f;
        char statsBuf[128]{};
        std::snprintf(statsBuf,
                      sizeof(statsBuf),
                      "TIME %s   SCORE %d   TROPHY %.1f kg",
                      formatElapsedMmSs(content.elapsedSeconds).c_str(),
                      content.missionScore,
                      static_cast<double>(safeWeight));
        panel.texts.push_back({
            "panel_stats",
            statsBuf,
            clampToFloat(panelX + pad),
            clampToFloat(panelBottom - 54.0),
            1.0f,
            {196, 232, 168, 255},
            22,
        });
    }

    if (!content.footerHint.empty()) {
        panel.texts.push_back({
            "panel_footer",
            content.footerHint,
            clampToFloat(panelX + pad),
            clampToFloat(panelBottom - 28.0),
            0.9f,
            {180, 190, 178, 255},
            22,
        });
    }

    return panel;
}

TsuKeyLegendLayout computeTsuKeyLegend(const TsuKeyLegendConfig& config) {
    struct LegendEntry {
        CompassBlipKind kind;
        const char* id;
        const char* label;
    };
    constexpr std::array<LegendEntry, 4> kEntries = {{
        {CompassBlipKind::Player, "tsu_key_player", "PLAYER"},
        {CompassBlipKind::Dino, "tsu_key_dino", "DINO"},
        {CompassBlipKind::Goal, "tsu_key_goal", "GOAL"},
        {CompassBlipKind::Item, "tsu_key_item", "ITEM"},
    }};

    TsuKeyLegendLayout out{};
    const float safeX = std::isfinite(config.x) ? config.x : 0.0f;
    const float safeY = std::isfinite(config.y) ? config.y : 0.0f;
    const float safeW = (std::isfinite(config.width) && config.width >= 0.0f) ? config.width : 0.0f;
    const float safeRowH =
        (std::isfinite(config.rowHeight) && config.rowHeight >= 0.0f) ? config.rowHeight : 0.0f;
    const float safeIconSize =
        (std::isfinite(config.iconSize) && config.iconSize >= 0.0f) ? config.iconSize : 0.0f;
    const double pad = 6.0;
    const double dX = static_cast<double>(safeX);
    const double dY = static_cast<double>(safeY);
    const double dRowH = static_cast<double>(safeRowH);
    const double dIconSize = static_cast<double>(safeIconSize);
    const float height = clampToFloat(pad * 2.0 + dRowH * static_cast<double>(kEntries.size()));
    out.bounds = {safeX, safeY, safeW, height};

    out.sprites.push_back({
        "tsu_key_bg",
        kTsuKeySpriteStem,
        out.bounds,
        {255, 255, 255, 210},
        CrosshairBlendMode::AlphaBlend,
        0.0f,
        1.0f,
        1.0f,
        4,
    });

    for (std::size_t i = 0; i < kEntries.size(); ++i) {
        const auto& e = kEntries[i];
        const double rowY = dY + pad + dRowH * static_cast<double>(i);
        const double iconY = rowY + (dRowH - dIconSize) * 0.5;
        out.sprites.push_back({
            std::string(e.id) + "_icon",
            blipSpriteStem(e.kind),
            {clampToFloat(dX + pad), clampToFloat(iconY), safeIconSize, safeIconSize},
            {255, 255, 255, 255},
            CrosshairBlendMode::AlphaBlend,
            0.0f,
            1.0f,
            1.0f,
            5,
        });
        out.texts.push_back({
            std::string(e.id) + "_label",
            e.label,
            clampToFloat(dX + pad + dIconSize + 8.0),
            clampToFloat(rowY + 2.0),
            0.9f,
            {220, 232, 216, 255},
            6,
        });
    }

    return out;
}

void sortHudSpritesByLayer(std::vector<HudSpriteCommand>& sprites) {
    std::stable_sort(sprites.begin(),
                     sprites.end(),
                     [](const HudSpriteCommand& a, const HudSpriteCommand& b) {
                         return a.layer < b.layer;
                     });
}

PlayerCollisionToastPlan planPlayerCollisionToast(std::uint32_t collisionFlags,
                                                  bool terrainOutOfBounds,
                                                  bool outOfBoundsActive) noexcept {
    // Mirrors SPlayer::vtable[26] (0x004B6AED..0x004B6C39, vt=0x005C43A0) exact priority chain.
    PlayerCollisionToastPlan plan{};
    if ((collisionFlags & kPlayerCollisionStaticActor) != 0u) {
        plan.matchedFlag = kPlayerCollisionStaticActor;
        plan.debugLabel = "Collided with static actor";
        return plan;
    }
    if ((collisionFlags & kPlayerCollisionTreePixel) != 0u) {
        plan.matchedFlag = kPlayerCollisionTreePixel;
        plan.debugLabel = "Collided with a tree pixel";
        return plan;
    }
    if ((collisionFlags & kPlayerCollisionTree) != 0u) {
        plan.matchedFlag = kPlayerCollisionTree;
        plan.debugLabel = "Collided with a tree";
        return plan;
    }
    if ((collisionFlags & kPlayerCollisionTerrain) != 0u) {
        plan.matchedFlag = kPlayerCollisionTerrain;
        plan.debugLabel = "Collided with terrain";
        if (terrainOutOfBounds && !outOfBoundsActive) {
            plan.showOutOfBoundsToast = true;
            plan.toastTarget = screenSlotTarget(ScreenLayoutSlot::OutOfBounds);
            plan.toastDurationMs = kHudToastDefaultDurationMs;
        }
        return plan;
    }
    if ((collisionFlags & kPlayerCollisionWater) != 0u) {
        plan.matchedFlag = kPlayerCollisionWater;
        plan.debugLabel = "Collided with water";
        return plan;
    }
    if ((collisionFlags & kPlayerCollisionOtherActor) != 0u) {
        plan.matchedFlag = kPlayerCollisionOtherActor;
        plan.debugLabel = "Collided with another actor";
        return plan;
    }
    return plan;
}

} // namespace pp::hud
