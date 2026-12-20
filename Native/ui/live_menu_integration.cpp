#include "ui/live_menu_integration.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace pp::ui {

namespace {

constexpr UiColor kBgDark{16, 20, 22, 235};
constexpr UiColor kBgOverlay{8, 10, 12, 190};
constexpr UiColor kPanelBg{28, 34, 38, 240};
constexpr UiColor kPanelBorder{92, 108, 104, 255};
constexpr UiColor kItemBg{38, 46, 50, 230};
constexpr UiColor kItemHoverBg{56, 70, 74, 245};
constexpr UiColor kItemFocusBg{70, 96, 78, 250};
constexpr UiColor kItemSelectedBg{52, 82, 60, 248};
constexpr UiColor kItemDisabledBg{28, 30, 32, 175};
constexpr UiColor kAccentGold{218, 182, 92, 255};
constexpr UiColor kAccentGreen{96, 196, 118, 255};
constexpr UiColor kAccentRed{208, 86, 82, 255};
constexpr UiColor kAccentAmber{216, 152, 64, 255};
constexpr UiColor kTextPrimary{236, 238, 232, 255};
constexpr UiColor kTextSecondary{182, 192, 186, 255};
constexpr UiColor kTextMuted{128, 136, 132, 255};
constexpr UiColor kSliderTrack{44, 52, 56, 255};
constexpr UiColor kHeaderBg{20, 26, 28, 248};
constexpr UiColor kFooterBg{18, 22, 24, 245};

float clampFloat(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int clampInt(int v, int lo, int hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void pushRect(UiDrawList& dl,
              UiRect r,
              UiColor fill,
              UiColor border,
              bool focused = false,
              bool hovered = false,
              bool selected = false,
              bool disabled = false,
              std::string_view itemId = {},
              int itemIndex = -1) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::FilledRect;
    p.rect = r;
    p.color = fill;
    p.borderColor = border;
    p.focused = focused;
    p.hovered = hovered;
    p.selected = selected;
    p.disabled = disabled;
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

void pushBorder(UiDrawList& dl,
                UiRect r,
                UiColor border,
                bool focused = false,
                bool hovered = false,
                std::string_view itemId = {},
                int itemIndex = -1) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::StrokedRect;
    p.rect = r;
    p.color = border;
    p.borderColor = border;
    p.focused = focused;
    p.hovered = hovered;
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

void pushText(UiDrawList& dl,
              UiRect r,
              std::string_view text,
              UiColor color,
              float fontSize = 14.0f,
              std::string_view itemId = {},
              int itemIndex = -1) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::Text;
    p.rect = r;
    p.color = color;
    p.text = std::string(text);
    p.fontSize = fontSize;
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

void pushBadge(UiDrawList& dl,
               UiRect r,
               std::string_view text,
               UiColor bg,
               UiColor fg,
               std::string_view itemId = {}) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::Badge;
    p.rect = r;
    p.color = bg;
    p.borderColor = fg;
    p.text = std::string(text);
    p.fontSize = 12.0f;
    p.itemId = std::string(itemId);
    dl.primitives.push_back(std::move(p));
}

struct ImageFallbackMeta {
    UiColor bg;
    UiColor border;
    std::string_view label;
};

ImageFallbackMeta imageFallbackForAsset(std::string_view assetKey) noexcept {
    if (assetKey.rfind("mission_previews:", 0) == 0) {
        return {UiColor{28, 48, 38, 240}, UiColor{110, 168, 118, 255}, "Mission"};
    }
    if (assetKey.rfind("dino_pedia_previews:", 0) == 0) {
        return {UiColor{52, 38, 26, 240}, UiColor{194, 138, 78, 255}, "Dino"};
    }
    if (assetKey.rfind("ssm:trophy_sign_", 0) == 0) {
        return {UiColor{54, 46, 24, 240}, UiColor{218, 182, 92, 255}, "Trophy"};
    }
    if (assetKey.rfind("choose_mission:", 0) == 0) {
        return {UiColor{46, 40, 22, 240}, UiColor{218, 182, 92, 255}, "Star"};
    }
    if (assetKey.rfind("loader:", 0) == 0 || assetKey.rfind("loading_screen:", 0) == 0) {
        return {UiColor{20, 32, 28, 200}, UiColor{86, 122, 102, 255}, "Loading"};
    }
    return {UiColor{30, 38, 42, 235}, kPanelBorder, "Image"};
}

// Word-wrap text into multiple lines that fit within maxWidthPx for both the
// bitmap rasterizer (advance ~0.86*fontSize) and HUD overlay text quads.
std::vector<std::string> wrapTextToWidth(std::string_view text,
                                         float maxWidthPx,
                                         float fontSize) {
    std::vector<std::string> out;
    if (text.empty()) {
        return out;
    }
    const float safeFont = std::max(8.0f, fontSize);
    const float approxCharW = safeFont * 0.86f;
    const std::size_t maxChars =
        std::max<std::size_t>(12u, static_cast<std::size_t>(std::max(1.0f, maxWidthPx) / approxCharW));

    auto wrapParagraph = [&](std::string_view para) {
        // Trim trailing CR.
        while (!para.empty() && para.back() == '\r') {
            para.remove_suffix(1u);
        }
        // Trim leading spaces.
        std::size_t pos = 0u;
        while (pos < para.size() && (para[pos] == ' ' || para[pos] == '\t')) {
            ++pos;
        }
        if (pos >= para.size()) {
            out.emplace_back();
            return;
        }

        std::string current;
        while (pos < para.size()) {
            while (pos < para.size() && (para[pos] == ' ' || para[pos] == '\t')) {
                ++pos;
            }
            if (pos >= para.size()) {
                break;
            }
            const std::size_t wordStart = pos;
            while (pos < para.size() && para[pos] != ' ' && para[pos] != '\t') {
                ++pos;
            }
            std::string_view word = para.substr(wordStart, pos - wordStart);

            if (current.empty()) {
                while (word.size() > maxChars) {
                    out.emplace_back(word.substr(0u, maxChars));
                    word.remove_prefix(maxChars);
                }
                current.assign(word.data(), word.size());
            } else if (current.size() + 1u + word.size() <= maxChars) {
                current.push_back(' ');
                current.append(word.data(), word.size());
            } else {
                out.push_back(std::move(current));
                current.clear();
                while (word.size() > maxChars) {
                    out.emplace_back(word.substr(0u, maxChars));
                    word.remove_prefix(maxChars);
                }
                current.assign(word.data(), word.size());
            }
        }
        if (!current.empty()) {
            out.push_back(std::move(current));
        }
    };

    std::size_t start = 0u;
    for (std::size_t i = 0u; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            wrapParagraph(text.substr(start, i - start));
            start = i + 1u;
        }
    }
    return out;
}

std::string shortZoneLabel(std::string_view mapOrSubtitle) {
    if (mapOrSubtitle.empty()) {
        return "ZONE";
    }
    std::string_view s = mapOrSubtitle;
    const std::size_t slash = s.find_last_of("/\\");
    if (slash != std::string_view::npos && slash + 1u < s.size()) {
        s = s.substr(slash + 1u);
    }
    const std::size_t dot = s.rfind('.');
    if (dot != std::string_view::npos && dot > 0u) {
        s = s.substr(0u, dot);
    }
    if (s.size() > 8u) {
        s = s.substr(0u, 8u);
    }
    std::string out(s);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - ('a' - 'A'));
        }
    }
    return out.empty() ? std::string("ZONE") : out;
}

struct RowWindow {
    std::size_t first = 0;
    std::size_t count = 0;
};

RowWindow computeRowWindow(std::size_t total,
                           int focusedRowIdx,
                           std::size_t maxVisible,
                           std::size_t alignStep = 1) noexcept {
    if (total == 0 || maxVisible == 0) {
        return {0, 0};
    }
    if (total <= maxVisible) {
        return {0, total};
    }
    std::size_t first = 0;
    if (focusedRowIdx >= 0 && static_cast<std::size_t>(focusedRowIdx) >= maxVisible &&
        static_cast<std::size_t>(focusedRowIdx) < total) {
        const std::size_t f = static_cast<std::size_t>(focusedRowIdx);
        first = (f + 1) - maxVisible;
        if (alignStep > 1) {
            first = ((first + alignStep - 1) / alignStep) * alignStep;
        }
        if (first + maxVisible > total) {
            first = total - maxVisible;
        }
    }
    return {first, std::min(maxVisible, total - first)};
}

void emitScrollIndicatorBadge(UiDrawList& dl, const RowWindow& win, std::size_t total) {
    if (total <= win.count || win.count == 0) {
        return;
    }
    const std::size_t firstHuman = win.first + 1;
    const std::size_t lastHuman = win.first + win.count;
    const std::string label =
        std::to_string(firstHuman) + "-" + std::to_string(lastHuman) + " of " + std::to_string(total);
    pushBadge(dl, {dl.viewportW - 156.0f, 62.0f, 116.0f, 20.0f},
              label, UiColor{28, 36, 40, 235}, kTextSecondary, "scroll_indicator");
}

std::string joinSummaryLines(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& line : lines) {
        if (line.empty()) continue;
        if (!out.empty()) out += "  |  ";
        out += line;
    }
    return out;
}

float emitSummaryBar(UiDrawList& dl,
                     const std::vector<std::string>& summaryLines,
                     float x,
                     float y,
                     float w) {
    const std::string joined = joinSummaryLines(summaryLines);
    if (joined.empty()) {
        return 0.0f;
    }
    pushText(dl, {x, y, w, 18.0f}, joined, kTextSecondary, 12.0f, "summary_bar");
    return 22.0f;
}

float computeButtonWidth(std::size_t count,
                         float availW,
                         float gap,
                         float minW,
                         float maxW) noexcept {
    if (count == 0) return maxW;
    const float raw = (availW - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    return std::min(maxW, std::max(minW, raw));
}

void pushImage(UiDrawList& dl,
               UiRect r,
               std::string_view assetKey,
               std::string_view itemId = {}) {
    if (assetKey.empty()) return;
    const auto fb = imageFallbackForAsset(assetKey);
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::ImageQuad;
    p.rect = r;
    p.color = fb.bg;
    p.borderColor = fb.border;
    p.text = std::string(fb.label);
    p.assetKey = std::string(assetKey);
    p.itemId = std::string(itemId);
    dl.primitives.push_back(std::move(p));
}

void pushSlider(UiDrawList& dl,
                UiRect r,
                float progress01,
                UiColor fillColor,
                std::string_view label,
                bool focused = false,
                bool hovered = false,
                std::string_view itemId = {},
                int itemIndex = -1) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::SliderBar;
    p.rect = r;
    p.color = fillColor;
    p.borderColor = focused ? kAccentGold : kPanelBorder;
    p.text = std::string(label);
    p.progress = clampFloat(progress01, 0.0f, 1.0f);
    p.focused = focused;
    p.hovered = hovered;
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

void pushHitRegion(UiDrawList& dl,
                   UiRect r,
                   std::string_view itemId,
                   int itemIndex,
                   bool enabled,
                   bool isSlider = false) {
    UiHitRegion hit;
    hit.rect = r;
    hit.itemId = std::string(itemId);
    hit.itemIndex = itemIndex;
    hit.isSlider = isSlider;
    hit.enabled = enabled;
    dl.hitRegions.push_back(std::move(hit));
}

UiColor resolveItemFill(bool focused, bool hovered, bool selected, bool disabled) noexcept {
    if (disabled) return kItemDisabledBg;
    if (focused) return kItemFocusBg;
    if (hovered) return kItemHoverBg;
    if (selected) return kItemSelectedBg;
    return kItemBg;
}

UiColor resolveItemBorder(bool focused, bool hovered, bool disabled) noexcept {
    if (disabled) return UiColor{60, 64, 66, 180};
    if (focused) return kAccentGold;
    if (hovered) return kAccentGreen;
    return kPanelBorder;
}

} // namespace

// ============================================================================
// UiDrawList helpers
// ============================================================================

const UiHitRegion* UiDrawList::hitTest(float x, float y) const noexcept {
    for (auto it = hitRegions.rbegin(); it != hitRegions.rend(); ++it) {
        if (it->rect.contains(x, y)) {
            return &(*it);
        }
    }
    return nullptr;
}

const UiHitRegion* UiDrawList::findHitById(std::string_view id) const noexcept {
    for (const auto& h : hitRegions) {
        if (h.itemId == id) return &h;
    }
    return nullptr;
}

std::size_t UiDrawList::countKind(UiPrimitiveKind kind) const noexcept {
    std::size_t n = 0;
    for (const auto& p : primitives) {
        if (p.kind == kind) ++n;
    }
    return n;
}

// ============================================================================
// LiveMenuInputEvent builders
// ============================================================================

LiveMenuInputEvent LiveMenuInputEvent::fromMenuNavInput(
    const pp::app::MenuNavInput& nav) noexcept {
    LiveMenuInputEvent ev;
    ev.moveUp = nav.movePrevPressed;
    ev.moveDown = nav.moveNextPressed;
    ev.confirm = nav.confirmPressed;
    ev.cancel = nav.cancelPressed;
    ev.mouseClick = nav.confirmClick;
    return ev;
}

LiveMenuInputEvent LiveMenuInputEvent::fromRawFrameInput(
    const pp::app::RawFrameInput& raw,
    const pp::app::ActionBindingTable& bindings,
    float mouseX,
    float mouseY,
    bool hasMousePos,
    bool mouseClick) noexcept {
    LiveMenuInputEvent ev;
    if (!raw.focused) {
        return ev;
    }
    auto isActive = [&](pp::app::AppAction action) noexcept {
        const auto& b = bindings.get(action);
        return raw.hasKey(b.primaryKey) || raw.hasKey(b.secondaryKey) ||
               raw.hasMouse(b.mouse) || raw.hasPad(b.pad);
    };
    ev.moveUp = raw.hasKey(pp::app::AppKey::Up) || raw.hasKey(pp::app::AppKey::W) ||
                raw.hasPad(pp::app::AppPadBtn::DPadUp) ||
                (raw.padConnected && raw.moveStickY > 0.6f);
    ev.moveDown = raw.hasKey(pp::app::AppKey::Down) || raw.hasKey(pp::app::AppKey::S) ||
                  raw.hasPad(pp::app::AppPadBtn::DPadDown) ||
                  (raw.padConnected && raw.moveStickY < -0.6f);
    ev.moveLeft = raw.hasKey(pp::app::AppKey::Left) || raw.hasKey(pp::app::AppKey::A) ||
                  raw.hasPad(pp::app::AppPadBtn::DPadLeft) ||
                  (raw.padConnected && raw.moveStickX < -0.6f);
    ev.moveRight = raw.hasKey(pp::app::AppKey::Right) || raw.hasKey(pp::app::AppKey::D) ||
                   raw.hasPad(pp::app::AppPadBtn::DPadRight) ||
                   (raw.padConnected && raw.moveStickX > 0.6f);
    ev.confirm = isActive(pp::app::AppAction::Confirm);
    ev.cancel = isActive(pp::app::AppAction::Cancel);
    ev.pause = isActive(pp::app::AppAction::Pause);
    ev.mouseX = mouseX;
    ev.mouseY = mouseY;
    ev.hasMousePos = hasMousePos;
    ev.mouseClick = mouseClick;
    return ev;
}

// ============================================================================
// LiveMenuIntegration implementation
// ============================================================================

LiveMenuIntegration::LiveMenuIntegration(const pp::profile::SandboxProfileStore& store,
                                         const CareerCatalog& catalog,
                                         const DinopediaCatalog* dinopedia,
                                         const StoreAssetReport* storeAssets,
                                         pp::app::AppShell* externalShell,
                                         bool enforceEpisodeGate)
    : store_(store),
      catalog_(catalog),
      dinopedia_(dinopedia),
      menu_(store_, catalog_, dinopedia_, enforceEpisodeGate) {
    if (storeAssets != nullptr) {
        menu_.setStoreAssetReport(storeAssets);
    }
    if (externalShell != nullptr) {
        shell_ = externalShell;
    } else {
        ownedShell_ = std::make_unique<pp::app::AppShell>();
        shell_ = ownedShell_.get();
    }
    workingSettings_ = menu_.loadSettings();
    applySettingsToShell(workingSettings_);
    syncNavigation();
}

std::vector<pp::app::MenuNavItem> LiveMenuIntegration::buildNavItemsForCurrentView() const {
    if (pauseMenuOpen_) {
        return {
            {"resume", "Resume Hunt", true},
            {"settings", "Settings", true},
            {"restart_hunt", "Restart Hunt", true},
            {"main_menu", "Main Menu", true},
            {"exit", "Exit Game", true},
        };
    }

    if (settingsOpen_) {
        return {
            {"resolution", "Resolution", true},
            {"fov_slider", "Field of View", true},
            {"volume_slider", "Master Volume", true},
            {"sensitivity_slider", "Mouse Sensitivity", true},
            {"toggle_inverty", "Invert Mouse Y", true},
            {"toggle_autoreload", "Auto Reload", true},
            {"toggle_hud", "Show HUD", true},
            {"toggle_sound3d", "3D Sound", true},
            {"toggle_music", "Music", true},
            {"toggle_ambient", "Ambient Animals", true},
            {"toggle_fastscopes", "Fast Scopes", true},
            {"toggle_interfacemusic", "Menu Music", true},
            {"apply_settings", "Apply Settings", true},
            {"back", "Back", true},
        };
    }

    const ScreenViewModel vm = menu_.buildCurrentView();
    std::vector<pp::app::MenuNavItem> items;
    items.reserve(vm.rows.size() + vm.actions.size());
    for (const auto& r : vm.rows) {
        items.push_back({r.id, r.title, r.selectable && !r.locked});
    }
    for (const auto& a : vm.actions) {
        items.push_back({a.id, a.label, a.enabled});
    }
    return items;
}

void LiveMenuIntegration::syncNavigation(bool preserveFocus) {
    std::string prevId;
    std::string prevHoverId;
    if (preserveFocus) {
        if (const auto* sel = nav_.selectedItem(); sel != nullptr) {
            prevId = sel->id;
        }
        const auto& oldItems = nav_.items();
        if (hoveredIndex_ >= 0 && static_cast<std::size_t>(hoveredIndex_) < oldItems.size()) {
            prevHoverId = oldItems[static_cast<std::size_t>(hoveredIndex_)].id;
        }
    }
    auto items = buildNavItemsForCurrentView();
    nav_.setItems(std::move(items));
    int restoredHover = -1;
    if (preserveFocus && (!prevId.empty() || !prevHoverId.empty())) {
        const auto& newItems = nav_.items();
        for (std::size_t i = 0; i < newItems.size(); ++i) {
            if (!prevId.empty() && newItems[i].enabled && newItems[i].id == prevId) {
                nav_.selectIndex(static_cast<int>(i));
                prevId.clear();
            }
            if (!prevHoverId.empty() && newItems[i].enabled && newItems[i].id == prevHoverId) {
                restoredHover = static_cast<int>(i);
                prevHoverId.clear();
            }
            if (prevId.empty() && prevHoverId.empty()) {
                break;
            }
        }
    }
    hoveredIndex_ = restoredHover;
}

pp::app::ContractSelection LiveMenuIntegration::makeContractSelection(
    const HuntLaunchDescriptor& desc) const {
    pp::app::ContractSelection sel;
    sel.contractId = desc.contractObjectName;
    sel.title = desc.contractDisplayName.empty() ? desc.contractObjectName : desc.contractDisplayName;
    sel.zoneFile = desc.zoneName;
    sel.missionKey = desc.contractObjectName;
    return sel;
}

void LiveMenuIntegration::syncRouterToScreen(ScreenId screen) {
    if (screen != ScreenId::TrophyRoom) {
        inspectedTrophy_.reset();
    }
    if (screen != ScreenId::Dinopedia) {
        inspectedSpecies_.reset();
    }
    auto& r = shell_->router();
    if (r.isExiting()) return;

    switch (screen) {
        case ScreenId::MainMenu:
        case ScreenId::ProfileSelect:
        case ScreenId::ContractSelect:
        case ScreenId::LoadoutStore:
        case ScreenId::TrophyRoom:
        case ScreenId::Dinopedia:
        case ScreenId::Credits:
            pauseMenuOpen_ = false;
            if (r.state() != pp::app::AppState::MainMenu) {
                r.backToMenu();
            }
            break;
        case ScreenId::HuntBriefing:
            pauseMenuOpen_ = false;
            if (auto desc = menu_.buildLaunchDescriptor()) {
                pendingLaunch_ = *desc;
                r.selectContract(makeContractSelection(*desc));
            }
            break;
        case ScreenId::Loading:
            pauseMenuOpen_ = false;
            if (auto desc = menu_.buildLaunchDescriptor()) {
                pendingLaunch_ = *desc;
                if (r.state() == pp::app::AppState::MainMenu ||
                    r.state() == pp::app::AppState::TrophySummary) {
                    r.selectContract(makeContractSelection(*desc));
                }
            }
            if (r.state() == pp::app::AppState::LiveHunt ||
                r.state() == pp::app::AppState::PauseMenu) {
                r.restartHunt();
            } else if (r.state() == pp::app::AppState::ContractBriefing ||
                       r.state() == pp::app::AppState::MainMenu ||
                       r.state() == pp::app::AppState::TrophySummary) {
                r.startLoad();
            }
            break;
        case ScreenId::InHunt:
            pauseMenuOpen_ = false;
            if (r.state() == pp::app::AppState::Loading) {
                r.completeLoad();
            } else if (r.state() == pp::app::AppState::PauseMenu) {
                r.resume();
            }
            break;
        case ScreenId::PostHuntSummary:
            pauseMenuOpen_ = false;
            if (r.state() == pp::app::AppState::LiveHunt ||
                r.state() == pp::app::AppState::PauseMenu) {
                r.completeHunt(pp::HuntSummary{});
            }
            break;
    }
}

bool LiveMenuIntegration::openProfileSelect() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::ProfileSelect);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(menu_.currentScreen());
    lastStatus_ = "Profile Select";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::createAndSelectProfile(std::string_view hunterName) {
    const auto res = menu_.createHunter(hunterName);
    lastStatus_ = menu_.lastStatusMessage();
    if (res.ok) {
        syncNavigation();
    }
    return res.ok;
}

bool LiveMenuIntegration::selectProfile(std::string_view hunterName) {
    const auto res = menu_.selectHunter(hunterName);
    lastStatus_ = menu_.lastStatusMessage();
    if (res.ok) {
        syncNavigation(true);
    }
    return res.ok;
}

bool LiveMenuIntegration::openContractSelect() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::ContractSelect);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(menu_.currentScreen());
    lastStatus_ = "Mission Select";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::selectContract(std::string_view contractObjectName) {
    const auto res = menu_.selectContract(contractObjectName);
    lastStatus_ = menu_.lastStatusMessage();
    if (!res.ok) {
        return false;
    }
    syncNavigation(true);
    return true;
}

bool LiveMenuIntegration::openLoadoutStore() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::LoadoutStore);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(menu_.currentScreen());
    lastStatus_ = "Loadout / Shop";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openHuntBriefing() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().enterHuntBriefing();
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pendingLaunch_ = menu_.buildLaunchDescriptor();
    syncRouterToScreen(ScreenId::HuntBriefing);
    lastStatus_ = "Hunt Briefing";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::beginHuntLoad() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::Loading);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pendingLaunch_ = menu_.buildLaunchDescriptor();
    lastFieldConfig_ = buildFieldRuntimeConfig();
    syncRouterToScreen(ScreenId::Loading);
    lastStatus_ = "Loading Hunt";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::setLoadProgress(float progress) {
    shell_->router().setLoadProgress(progress);
    return true;
}

bool LiveMenuIntegration::finishHuntLoad() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    if (menu_.currentScreen() == ScreenId::Loading) {
        const auto res = menu_.flow().transitionTo(ScreenId::InHunt);
        if (!res.ok) {
            lastStatus_ = res.error;
            return false;
        }
    }
    if (shell_->router().state() == pp::app::AppState::Loading) {
        shell_->router().completeLoad();
    }
    lastStatus_ = "Live Hunt Active";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openPauseMenu() {
    if (shell_->router().state() != pp::app::AppState::LiveHunt &&
        menu_.currentScreen() != ScreenId::InHunt) {
        return false;
    }
    pauseMenuOpen_ = true;
    settingsOpen_ = false;
    if (shell_->router().state() == pp::app::AppState::LiveHunt) {
        shell_->router().requestPause();
    }
    lastStatus_ = "Paused";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::resumeHunt() {
    if (!pauseMenuOpen_ && shell_->router().state() != pp::app::AppState::PauseMenu) {
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    if (shell_->router().state() == pp::app::AppState::PauseMenu) {
        shell_->router().resume();
    }
    lastStatus_ = "Live Hunt Active";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openSettings() {
    workingSettings_ = menu_.loadSettings();
    settingsReturnScreen_ = menu_.currentScreen();
    settingsReturnToPause_ = pauseMenuOpen_;
    pauseMenuOpen_ = false;
    settingsOpen_ = true;
    lastStatus_ = "Settings";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::closeSettings(bool applyChanges) {
    if (!settingsOpen_) return false;
    bool applied = false;
    if (applyChanges) {
        applied = applyWorkingSettings();
    }
    settingsOpen_ = false;
    if (settingsReturnToPause_) {
        pauseMenuOpen_ = true;
        settingsReturnToPause_ = false;
        lastStatus_ = applied ? "Settings saved" : "Paused";
    } else {
        lastStatus_ = applied ? "Settings saved" : "Settings cancelled";
    }
    syncNavigation();
    return true;
}

namespace {
struct ResolutionPreset {
    int width;
    int height;
};

constexpr std::array<ResolutionPreset, 5> kResolutionPresets{{
    {640, 480},
    {1280, 720},
    {1600, 900},
    {1920, 1080},
    {2560, 1440},
}};
} // namespace

bool LiveMenuIntegration::adjustFov(int deltaDegrees) {
    workingSettings_.fov = clampInt(workingSettings_.fov + deltaDegrees, 60, 120);
    lastStatus_ = "FOV: " + std::to_string(workingSettings_.fov);
    return true;
}

bool LiveMenuIntegration::cycleResolution(int delta) {
    int currentIdx = 1; // default 1280x720
    for (std::size_t i = 0; i < kResolutionPresets.size(); ++i) {
        if (kResolutionPresets[i].width == workingSettings_.resolutionWidth &&
            kResolutionPresets[i].height == workingSettings_.resolutionHeight) {
            currentIdx = static_cast<int>(i);
            break;
        }
    }
    const int n = static_cast<int>(kResolutionPresets.size());
    const int nextIdx = ((currentIdx + delta) % n + n) % n;
    workingSettings_.resolutionWidth = kResolutionPresets[static_cast<std::size_t>(nextIdx)].width;
    workingSettings_.resolutionHeight = kResolutionPresets[static_cast<std::size_t>(nextIdx)].height;
    lastStatus_ = "Resolution: " + std::to_string(workingSettings_.resolutionWidth) + "x" +
                  std::to_string(workingSettings_.resolutionHeight);
    return true;
}

bool LiveMenuIntegration::adjustVolume(int deltaPercent) {
    workingSettings_.masterVolume = clampInt(workingSettings_.masterVolume + deltaPercent, 0, 100);
    lastStatus_ = "Master Volume: " + std::to_string(workingSettings_.masterVolume) + "%";
    return true;
}

bool LiveMenuIntegration::adjustSensitivity(int deltaPercent) {
    workingSettings_.mouseSensitivity =
        clampInt(workingSettings_.mouseSensitivity + deltaPercent, 20, 300);
    lastStatus_ = "Mouse Sensitivity: " + std::to_string(workingSettings_.mouseSensitivity) + "%";
    return true;
}

bool LiveMenuIntegration::toggleSetting(std::string_view settingKey) {
    if (settingKey == "toggle_inverty") {
        workingSettings_.invertMouseY = !workingSettings_.invertMouseY;
        lastStatus_ = std::string("Invert Mouse Y: ") +
                      (workingSettings_.invertMouseY ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_autoreload") {
        workingSettings_.autoReloadEnabled = !workingSettings_.autoReloadEnabled;
        lastStatus_ = std::string("Auto Reload: ") + (workingSettings_.autoReloadEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_hud") {
        workingSettings_.hudEnabled = !workingSettings_.hudEnabled;
        lastStatus_ = std::string("Show HUD: ") + (workingSettings_.hudEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_sound3d") {
        workingSettings_.sound3DEnabled = !workingSettings_.sound3DEnabled;
        lastStatus_ = std::string("3D Sound: ") + (workingSettings_.sound3DEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_music") {
        workingSettings_.soundMusicEnabled = !workingSettings_.soundMusicEnabled;
        lastStatus_ = std::string("Music: ") + (workingSettings_.soundMusicEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_ambient") {
        workingSettings_.ambientAnimalsEnabled = !workingSettings_.ambientAnimalsEnabled;
        lastStatus_ = std::string("Ambient Animals: ") +
                      (workingSettings_.ambientAnimalsEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_fastscopes") {
        workingSettings_.fastScopesEnabled = !workingSettings_.fastScopesEnabled;
        lastStatus_ = std::string("Fast Scopes: ") +
                      (workingSettings_.fastScopesEnabled ? "ON" : "OFF");
        return true;
    }
    if (settingKey == "toggle_interfacemusic") {
        workingSettings_.interfaceMusicEnabled = !workingSettings_.interfaceMusicEnabled;
        lastStatus_ = std::string("Menu Music: ") +
                      (workingSettings_.interfaceMusicEnabled ? "ON" : "OFF");
        return true;
    }
    return false;
}

void LiveMenuIntegration::applySettingsToShell(const SettingsSnapshot& s) noexcept {
    if (shell_ == nullptr) return;
    auto disp = shell_->display();
    disp.verticalFovDegrees = static_cast<float>(clampInt(s.fov, 60, 120));
    if (s.resolutionWidth >= 320 && s.resolutionHeight >= 200) {
        disp.width = clampInt(s.resolutionWidth, 320, 16384);
        disp.height = clampInt(s.resolutionHeight, 200, 16384);
    }
    shell_->setDisplay(disp);

    const pp::app::SensitivitySettings defaults{};
    auto sens = shell_->controls().settings();
    const float scale = static_cast<float>(clampInt(s.mouseSensitivity, 20, 300)) / 100.0f;
    sens.mouseYawDegPerCount = defaults.mouseYawDegPerCount * scale;
    sens.mousePitchDegPerCount = defaults.mousePitchDegPerCount * scale;
    sens.invertMouseY = s.invertMouseY;
    sens.invertStickY = s.invertMouseY;
    shell_->controls().setSettings(sens);
}

bool LiveMenuIntegration::applyWorkingSettings() {
    workingSettings_.fov = clampInt(workingSettings_.fov, 60, 120);
    workingSettings_.masterVolume = clampInt(workingSettings_.masterVolume, 0, 100);
    workingSettings_.mouseSensitivity = clampInt(workingSettings_.mouseSensitivity, 20, 300);
    workingSettings_.resolutionWidth = clampInt(workingSettings_.resolutionWidth, 320, 16384);
    workingSettings_.resolutionHeight = clampInt(workingSettings_.resolutionHeight, 200, 16384);
    try {
        menu_.saveSettings(workingSettings_);
        applySettingsToShell(workingSettings_);
        ++settingsApplyCount_;
        lastStatus_ = "Settings saved";
        return true;
    } catch (const std::exception& ex) {
        lastStatus_ = ex.what();
        return false;
    }
}

bool LiveMenuIntegration::openTrophyRoom() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::TrophyRoom);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(ScreenId::TrophyRoom);
    lastStatus_ = "Trophy Room";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openDinopedia() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::Dinopedia);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(ScreenId::Dinopedia);
    lastStatus_ = "Dinopedia";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openCredits() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    const auto res = menu_.flow().transitionTo(ScreenId::Credits);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    syncRouterToScreen(ScreenId::Credits);
    lastStatus_ = "Credits";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::returnToMainMenu() {
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    inspectedTrophy_.reset();
    inspectedSpecies_.reset();
    if (menu_.currentScreen() == ScreenId::Loading ||
        menu_.currentScreen() == ScreenId::HuntBriefing) {
        (void)menu_.flow().transitionTo(ScreenId::ContractSelect);
    }
    const auto tr = menu_.flow().transitionTo(ScreenId::MainMenu);
    if (!tr.ok) {
        lastStatus_ = tr.error;
        return false;
    }
    syncRouterToScreen(ScreenId::MainMenu);
    lastStatus_ = "Main Menu";
    syncNavigation();
    return true;
}

pp::profile::ImportProfileResult LiveMenuIntegration::importProfileReadOnly(
    const std::filesystem::path& sourceDir,
    std::string_view destHunterName,
    bool importConfig,
    bool selectAfterImport) {
    auto res = pp::profile::importProfileReadOnly(sourceDir, destHunterName, store_, importConfig);
    if (res.ok && selectAfterImport) {
        menu_.selectHunter(res.hunterName);
        if (importConfig) {
            workingSettings_ = menu_.loadSettings();
        }
        syncNavigation();
    }
    lastStatus_ = res.ok ? ("Imported profile: " + res.hunterName) : res.error;
    return res;
}

std::optional<pp::FieldRuntimeConfig> LiveMenuIntegration::buildFieldRuntimeConfig(
    std::uint32_t fallbackSeed) const {
    const auto desc = menu_.buildLaunchDescriptor();
    if (!desc.has_value()) {
        return std::nullopt;
    }
    pp::FieldRuntimeConfig cfg{};
    cfg.fallbackRngSeed = fallbackSeed;
    cfg.autoSelectWeaponPayloadFromMission = true;
    cfg.syncWildlifeBoundsFromSampler = true;
    return cfg;
}

pp::FieldRuntime LiveMenuIntegration::startFieldRuntimeHunt(
    const pp::ZoneWalkSampler& walkSampler,
    const pp::HuntSpawnResult* huntResult,
    const pp::MissionSpec* missionSpec,
    const pp::DinosaurScript* dinosaurs,
    const std::vector<pp::FieldLoadedActor>* loadedActorsOverride,
    const pp::ZoneWalkFrame* initialWalkFrame) {
    if (menu_.currentScreen() == ScreenId::HuntBriefing ||
        menu_.currentScreen() == ScreenId::ContractSelect ||
        menu_.currentScreen() == ScreenId::LoadoutStore) {
        beginHuntLoad();
    }
    auto cfgOpt = buildFieldRuntimeConfig();
    pp::FieldRuntimeConfig cfg = cfgOpt.has_value() ? *cfgOpt : pp::FieldRuntimeConfig{};
    lastFieldConfig_ = cfg;
    if (auto desc = menu_.buildLaunchDescriptor()) {
        SettingsSnapshot effective = workingSettings_;
        effective.fov = desc->fov;
        applySettingsToShell(effective);
    }
    setLoadProgress(1.0f);
    pp::FieldRuntime runtime = pp::FieldRuntime::create(
        walkSampler, huntResult, missionSpec, dinosaurs, cfg, loadedActorsOverride, initialWalkFrame);
    finishHuntLoad();
    return runtime;
}

LiveMenuStepResult LiveMenuIntegration::completeHuntFromFieldRuntime(
    const pp::FieldRuntime& runtime,
    std::optional<TrophyRecord> trophy,
    bool persistEpisodeMarker,
    std::string_view episodeToken) {
    LiveMenuStepResult out;
    const pp::HuntSummary sum = runtime.summary();
    const bool succeeded = (runtime.missionStatus() == pp::MissionStatus::Succeeded) ||
                           (sum.status == pp::MissionStatus::Succeeded);

    if (shell_->router().state() == pp::app::AppState::PauseMenu) {
        pauseMenuOpen_ = false;
        shell_->router().resume();
    }

    PostHuntOutcome outcome;
    outcome.succeeded = succeeded;
    if (auto c = menu_.flow().selectedContract()) {
        outcome.missionObjectName = c->objectName;
        outcome.prizeMoney = succeeded ? c->rewardCredits : 0;
    }
    outcome.elapsedSeconds = static_cast<std::int32_t>(
        sum.elapsedSeconds > 0.0 ? sum.elapsedSeconds : 0.0);
    outcome.trophy = std::move(trophy);

    const auto tr = menu_.completeHuntAndSave(std::move(outcome), persistEpisodeMarker, episodeToken);
    out.handled = tr.ok;
    out.stateChanged = tr.ok;
    out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
    lastStatus_ = out.message;

    if (tr.ok && (shell_->router().state() == pp::app::AppState::LiveHunt ||
                  shell_->router().state() == pp::app::AppState::PauseMenu)) {
        shell_->router().completeHunt(sum);
    }
    if (tr.ok) {
        syncNavigation();
    }
    return out;
}

LiveMenuStepResult LiveMenuIntegration::activateItem(std::string_view itemId) {
    LiveMenuStepResult out;
    out.activatedId = std::string(itemId);

    // Pause menu overlay
    if (pauseMenuOpen_) {
        if (itemId == "resume") {
            out.handled = resumeHunt();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "settings") {
            out.handled = openSettings();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "restart_hunt") {
            out.handled = beginHuntLoad();
            out.stateChanged = out.handled;
            out.launchedHunt = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "main_menu") {
            out.handled = returnToMainMenu();
            out.stateChanged = out.handled;
            out.returnedToMenu = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "exit") {
            pauseMenuOpen_ = false;
            shell_->router().requestExit();
            out.handled = true;
            out.stateChanged = true;
            out.exitedApp = true;
            out.message = "Exiting";
            lastStatus_ = out.message;
            return out;
        }
        return out;
    }

    // Settings overlay
    if (settingsOpen_) {
        if (itemId == "resolution") {
            out.handled = cycleResolution(1);
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "fov_slider") {
            out.handled = adjustFov(5);
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "volume_slider") {
            out.handled = adjustVolume(5);
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "sensitivity_slider") {
            out.handled = adjustSensitivity(10);
            out.message = lastStatus_;
            return out;
        }
        if (toggleSetting(itemId)) {
            out.handled = true;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "apply_settings") {
            out.handled = closeSettings(true);
            out.stateChanged = out.handled;
            out.settingsApplied = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "back") {
            out.handled = closeSettings(false);
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        return out;
    }

    // Screen-level dispatch
    const ScreenId screen = menu_.currentScreen();
    if (itemId == "settings") {
        out.handled = openSettings();
        out.stateChanged = out.handled;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::MainMenu && itemId == "exit") {
        shell_->router().requestExit();
        out.handled = true;
        out.stateChanged = true;
        out.exitedApp = true;
        out.message = "Exiting";
        lastStatus_ = out.message;
        return out;
    }
    if (screen == ScreenId::HuntBriefing &&
        (itemId == "start_hunt" || itemId == "begin_loading" || itemId == "launch")) {
        out.handled = beginHuntLoad();
        out.stateChanged = out.handled;
        out.launchedHunt = out.handled;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::Loading && itemId == "enter_hunt") {
        out.handled = finishHuntLoad();
        out.stateChanged = out.handled;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::ProfileSelect && itemId == "create") {
        std::vector<std::string> existing;
        try {
            existing = store_.listProfiles();
        } catch (...) {
        }
        auto nameExists = [&](std::string_view candidate) noexcept {
            for (const auto& name : existing) {
                if (pp::detail::hunt::iequalsAscii(name, candidate)) {
                    return true;
                }
            }
            return false;
        };
        std::string defaultName = "Hunter";
        for (int n = 2; nameExists(defaultName) && n < 1000; ++n) {
            defaultName = "Hunter " + std::to_string(n);
        }
        out.handled = createAndSelectProfile(defaultName);
        out.stateChanged = out.handled;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::InHunt && itemId == "pause") {
        out.handled = openPauseMenu();
        out.stateChanged = out.handled;
        out.message = lastStatus_;
        return out;
    }

    // Row-level interactive activation for playable menu screens.
    const ScreenViewModel vm = menu_.buildCurrentView();
    if (vm.findRow(itemId) != nullptr) {
        if (screen == ScreenId::ProfileSelect) {
            out.handled = selectProfile(itemId);
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (screen == ScreenId::ContractSelect) {
            out.handled = selectContract(itemId);
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (screen == ScreenId::LoadoutStore) {
            if (const auto active = menu_.flow().activeProfile(); active.has_value()) {
                auto containsCaseInsensitive = [](const auto& container, std::string_view key) noexcept {
                    for (const auto& entry : container) {
                        if (pp::detail::hunt::iequalsAscii(entry, key)) return true;
                    }
                    return false;
                };
                auto handleStoreItem = [&](StoreItem::Kind kind,
                                           const std::vector<StoreItem>& items,
                                           const std::set<std::string>& ownedSet,
                                           bool isWeapon) -> TransitionResult {
                    for (const auto& item : items) {
                        if (!pp::detail::hunt::iequalsAscii(item.id, itemId)) continue;
                        const bool owned = containsCaseInsensitive(ownedSet, item.id);
                        if (!owned) {
                            return menu_.purchaseItemAndSave(kind, item.id);
                        }
                        if (isWeapon) {
                            const bool equipped = active->isWeaponEquipped(item.id);
                            return menu_.equipWeaponSlotAndSave(item.id, !equipped);
                        }
                        const bool equipped =
                            containsCaseInsensitive(active->equippedEquipmentIds, item.id);
                        return menu_.equipEquipmentAndSave(item.id, !equipped);
                    }
                    return TransitionResult::fail("store item not found: " +
                                                 std::string(itemId));
                };
                bool matched = false;
                TransitionResult tr = TransitionResult::fail("item not found");
                for (const auto& w : catalog_.weapons) {
                    if (pp::detail::hunt::iequalsAscii(w.id, itemId)) {
                        matched = true;
                        tr = handleStoreItem(StoreItem::Kind::Weapon, catalog_.weapons,
                                             active->ownedWeapons, true);
                        break;
                    }
                }
                if (!matched) {
                    for (const auto& eq : catalog_.equipment) {
                        if (pp::detail::hunt::iequalsAscii(eq.id, itemId)) {
                            matched = true;
                            tr = handleStoreItem(StoreItem::Kind::Equipment, catalog_.equipment,
                                                 active->ownedEquipment, false);
                            break;
                        }
                    }
                }
                if (matched) {
                    out.handled = tr.ok;
                    out.stateChanged = tr.ok;
                    out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
                    lastStatus_ = out.message;
                    if (tr.ok) {
                        syncNavigation(true);
                    }
                    return out;
                }
            }
        }
        if (screen == ScreenId::TrophyRoom) {
            const auto tr = menu_.dispatchAction("inspect_trophy", itemId);
            out.handled = tr.ok;
            out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
            lastStatus_ = out.message;
            if (tr.ok) {
                inspectedTrophy_ = menu_.inspectTrophyActor(itemId);
            }
            return out;
        }
        if (screen == ScreenId::Dinopedia) {
            const auto tr = menu_.dispatchAction("inspect_species", itemId);
            out.handled = tr.ok;
            out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
            lastStatus_ = out.message;
            if (tr.ok && dinopedia_ != nullptr) {
                if (const auto* card = dinopedia_->find(itemId)) {
                    inspectedSpecies_ = *card;
                } else {
                    inspectedSpecies_.reset();
                }
            }
            return out;
        }
        if (screen == ScreenId::PostHuntSummary) {
            const auto tr = menu_.flow().transitionTo(ScreenId::TrophyRoom);
            out.handled = tr.ok;
            out.stateChanged = tr.ok;
            if (tr.ok) {
                syncRouterToScreen(ScreenId::TrophyRoom);
                inspectedTrophy_ = menu_.inspectTrophyActor(itemId);
                if (!inspectedTrophy_.has_value() && menu_.flow().activeProfile().has_value()) {
                    const auto gallery =
                        TrophyRoomGallery::build(menu_.flow().activeProfile()->trophies);
                    const auto matches = gallery.signsForSpecies(itemId);
                    if (!matches.empty() && matches.back() != nullptr) {
                        inspectedTrophy_ = gallery.buildInfoCard(matches.back()->slotIndex);
                    }
                }
                lastStatus_ = inspectedTrophy_.has_value()
                    ? ("Inspected trophy: " + inspectedTrophy_->title)
                    : "Trophy Room";
                syncNavigation();
            } else {
                lastStatus_ = tr.error;
            }
            out.message = lastStatus_;
            return out;
        }
    }

    const auto tr = menu_.dispatchAction(itemId);
    out.handled = tr.ok;
    out.stateChanged = tr.ok && (menu_.currentScreen() != screen);
    out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
    lastStatus_ = out.message;
    if (tr.ok) {
        if (screen == ScreenId::TrophyRoom &&
            (itemId == "clear_filter" || itemId == "sort_slot" ||
             itemId == "sort_weight" || itemId == "sort_species" ||
             itemId == "cycle_sort")) {
            inspectedTrophy_.reset();
        }
        if (screen == ScreenId::Dinopedia &&
            (itemId == "filter_carnivore" || itemId == "filter_herbivore" ||
             itemId == "clear_diet_filter")) {
            inspectedSpecies_.reset();
        }
        syncRouterToScreen(menu_.currentScreen());
        if (menu_.currentScreen() == ScreenId::MainMenu && screen != ScreenId::MainMenu) {
            out.returnedToMenu = true;
        }
        syncNavigation();
        if (screen == ScreenId::ProfileSelect &&
            menu_.currentScreen() == ScreenId::ProfileSelect &&
            menu_.isConfirmingDeleteHunter()) {
            const auto& items = nav_.items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (items[i].enabled && items[i].id == "cancel_delete") {
                    nav_.selectIndex(static_cast<int>(i));
                    break;
                }
            }
        }
    }
    return out;
}

LiveMenuStepResult LiveMenuIntegration::handleInput(const LiveMenuInputEvent& ev,
                                                    float viewportW,
                                                    float viewportH) {
    LiveMenuStepResult out;

    // Pause toggle during live hunt or pause overlay.
    if (ev.pause) {
        if (pauseMenuOpen_) {
            out.handled = resumeHunt();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (settingsOpen_) {
            out.handled = closeSettings(false);
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (menu_.currentScreen() == ScreenId::InHunt ||
            shell_->router().state() == pp::app::AppState::LiveHunt) {
            out.handled = openPauseMenu();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
    }

    // Cancel / back navigation.
    if (ev.cancel) {
        if (settingsOpen_) {
            out.handled = closeSettings(false);
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (pauseMenuOpen_) {
            out.handled = resumeHunt();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (menu_.currentScreen() == ScreenId::Loading) {
            return activateItem("cancel");
        }
        if (menu_.currentScreen() == ScreenId::InHunt ||
            shell_->router().state() == pp::app::AppState::LiveHunt) {
            out.handled = openPauseMenu();
            out.stateChanged = out.handled;
            out.message = lastStatus_;
            return out;
        }
        if (menu_.currentScreen() == ScreenId::ProfileSelect &&
            menu_.isConfirmingDeleteHunter()) {
            return activateItem("cancel_delete");
        }
        if (menu_.currentScreen() == ScreenId::PostHuntSummary ||
            menu_.currentScreen() == ScreenId::TrophyRoom ||
            menu_.currentScreen() == ScreenId::Dinopedia) {
            return activateItem("main_menu");
        }
        if (menu_.currentScreen() != ScreenId::MainMenu) {
            return activateItem("back");
        }
    }

    // Never let gameplay keys, clicks, or stick input navigate the hidden InHunt screen
    // or accidentally activate its abort ("main_menu") action during an active hunt.
    if (isInLiveHunt()) {
        return out;
    }

    // Settings slider/preset left/right adjustment.
    if (settingsOpen_) {
        const auto* sel = nav_.selectedItem();
        if (sel != nullptr && sel->id == "resolution") {
            if (ev.moveLeft) {
                out.handled = cycleResolution(-1);
                out.message = lastStatus_;
                return out;
            }
            if (ev.moveRight) {
                out.handled = cycleResolution(1);
                out.message = lastStatus_;
                return out;
            }
        }
        if (sel != nullptr && sel->id == "fov_slider") {
            if (ev.moveLeft) {
                out.handled = adjustFov(-5);
                out.message = lastStatus_;
                return out;
            }
            if (ev.moveRight) {
                out.handled = adjustFov(5);
                out.message = lastStatus_;
                return out;
            }
            if (std::fabs(ev.sliderDelta) > 1e-4f) {
                out.handled = adjustFov(static_cast<int>(std::lround(ev.sliderDelta * 60.0f)));
                out.message = lastStatus_;
                return out;
            }
        }
        if (sel != nullptr && sel->id == "volume_slider") {
            if (ev.moveLeft) {
                out.handled = adjustVolume(-5);
                out.message = lastStatus_;
                return out;
            }
            if (ev.moveRight) {
                out.handled = adjustVolume(5);
                out.message = lastStatus_;
                return out;
            }
            if (std::fabs(ev.sliderDelta) > 1e-4f) {
                out.handled = adjustVolume(static_cast<int>(std::lround(ev.sliderDelta * 100.0f)));
                out.message = lastStatus_;
                return out;
            }
        }
        if (sel != nullptr && sel->id == "sensitivity_slider") {
            if (ev.moveLeft) {
                out.handled = adjustSensitivity(-10);
                out.message = lastStatus_;
                return out;
            }
            if (ev.moveRight) {
                out.handled = adjustSensitivity(10);
                out.message = lastStatus_;
                return out;
            }
            if (std::fabs(ev.sliderDelta) > 1e-4f) {
                out.handled =
                    adjustSensitivity(static_cast<int>(std::lround(ev.sliderDelta * 280.0f)));
                out.message = lastStatus_;
                return out;
            }
        }
    }

    pp::app::MenuNavInput navIn;
    navIn.movePrevPressed = ev.moveUp || ev.moveLeft;
    navIn.moveNextPressed = ev.moveDown || ev.moveRight;
    navIn.confirmPressed = ev.confirm;
    navIn.confirmClick = ev.mouseClick;

    if (ev.hasMousePos) {
        const UiDrawList dl = buildDrawList(viewportW, viewportH);
        const UiHitRegion* hit = dl.hitTest(ev.mouseX, ev.mouseY);
        if (hit != nullptr && hit->enabled && hit->itemIndex >= 0) {
            hoveredIndex_ = hit->itemIndex;
            navIn.hoveredIndex = hit->itemIndex;
            if (ev.mouseClick && settingsOpen_ && hit->isSlider) {
                nav_.selectIndex(hit->itemIndex);
                const float t = clampFloat((ev.mouseX - hit->rect.x) /
                                               std::max(hit->rect.w, 1.0f),
                                           0.0f, 1.0f);
                if (hit->itemId == "fov_slider") {
                    workingSettings_.fov =
                        clampInt(static_cast<int>(std::lround(60.0f + t * 60.0f)), 60, 120);
                    out.handled = true;
                    out.message = "FOV: " + std::to_string(workingSettings_.fov);
                    lastStatus_ = out.message;
                    return out;
                }
                if (hit->itemId == "volume_slider") {
                    workingSettings_.masterVolume =
                        clampInt(static_cast<int>(std::lround(t * 100.0f)), 0, 100);
                    out.handled = true;
                    out.message = "Master Volume: " +
                                  std::to_string(workingSettings_.masterVolume) + "%";
                    lastStatus_ = out.message;
                    return out;
                }
                if (hit->itemId == "sensitivity_slider") {
                    workingSettings_.mouseSensitivity =
                        clampInt(static_cast<int>(std::lround(20.0f + t * 280.0f)), 20, 300);
                    out.handled = true;
                    out.message = "Mouse Sensitivity: " +
                                  std::to_string(workingSettings_.mouseSensitivity) + "%";
                    lastStatus_ = out.message;
                    return out;
                }
            }
        } else {
            hoveredIndex_ = -1;
        }
    }

    const pp::app::MenuNavResult navRes = nav_.step(navIn);
    if (navRes.activated()) {
        const auto* item = nav_.selectedItem();
        if (item != nullptr) {
            return activateItem(item->id);
        }
    }
    if (navRes.selectionChanged) {
        out.handled = true;
        if (const auto* item = nav_.selectedItem()) {
            out.message = item->label;
        }
    }
    return out;
}

std::string LiveMenuIntegration::buildSettingsRowText(std::string_view id) const {
    if (id == "resolution") {
        return "Resolution: " + std::to_string(workingSettings_.resolutionWidth) + "x" +
               std::to_string(workingSettings_.resolutionHeight);
    }
    if (id == "fov_slider") return "Field of View: " + std::to_string(workingSettings_.fov) + " deg";
    if (id == "volume_slider") {
        return "Master Volume: " + std::to_string(workingSettings_.masterVolume) + "%";
    }
    if (id == "sensitivity_slider") {
        return "Mouse Sensitivity: " + std::to_string(workingSettings_.mouseSensitivity) + "%";
    }
    if (id == "toggle_inverty") {
        return std::string("Invert Mouse Y: ") + (workingSettings_.invertMouseY ? "ON" : "OFF");
    }
    if (id == "toggle_autoreload") return std::string("Auto Reload: ") + (workingSettings_.autoReloadEnabled ? "ON" : "OFF");
    if (id == "toggle_hud") return std::string("Show HUD: ") + (workingSettings_.hudEnabled ? "ON" : "OFF");
    if (id == "toggle_sound3d") return std::string("3D Sound: ") + (workingSettings_.sound3DEnabled ? "ON" : "OFF");
    if (id == "toggle_music") return std::string("Music: ") + (workingSettings_.soundMusicEnabled ? "ON" : "OFF");
    if (id == "toggle_ambient") return std::string("Ambient Animals: ") + (workingSettings_.ambientAnimalsEnabled ? "ON" : "OFF");
    if (id == "toggle_fastscopes") return std::string("Fast Scopes: ") + (workingSettings_.fastScopesEnabled ? "ON" : "OFF");
    if (id == "toggle_interfacemusic") return std::string("Menu Music: ") + (workingSettings_.interfaceMusicEnabled ? "ON" : "OFF");
    if (id == "apply_settings") return "Apply Settings";
    if (id == "back") return "Back";
    return std::string(id);
}

std::string LiveMenuIntegration::buildSettingsRowTooltip(std::string_view id) const {
    if (id == "resolution") return "Cycle display resolution preset (Left/Right or click).";
    if (id == "fov_slider") return "Adjust vertical field of view (60-120 deg).";
    if (id == "volume_slider") return "Adjust master audio volume (0-100%).";
    if (id == "sensitivity_slider") return "Adjust mouse look sensitivity (20-300%).";
    if (id == "toggle_inverty") {
        return workingSettings_.invertMouseY
            ? "Vertical mouse/stick look inverted."
            : "Vertical mouse/stick look normal.";
    }
    if (id == "toggle_autoreload") {
        return workingSettings_.autoReloadEnabled
            ? "Auto-reload enabled."
            : "Auto-reload disabled.";
    }
    if (id == "toggle_hud") {
        return workingSettings_.hudEnabled ? "In-hunt HUD enabled." : "In-hunt HUD hidden.";
    }
    if (id == "toggle_sound3d") {
        return std::string(workingSettings_.sound3DEnabled ? kSet3DSoundOffTip : kSet3DSoundOnTip);
    }
    if (id == "toggle_music") {
        return std::string(workingSettings_.soundMusicEnabled ? kSetMusicOffTip : kSetMusicOnTip);
    }
    if (id == "toggle_ambient") {
        return std::string(workingSettings_.ambientAnimalsEnabled
                               ? kSetAmbientAnimalsOffTip
                               : kSetAmbientAnimalsOnTip);
    }
    if (id == "toggle_fastscopes") {
        return workingSettings_.fastScopesEnabled
            ? "Fast scope rendering enabled."
            : "Fast scope rendering disabled.";
    }
    if (id == "toggle_interfacemusic") {
        return workingSettings_.interfaceMusicEnabled
            ? "Menu music enabled."
            : "Menu music disabled.";
    }
    if (id == "apply_settings") return std::string(kSettingsApplyTip);
    if (id == "back") return std::string(kSettingsCancelTip);
    return {};
}

// ============================================================================
// Concrete 2D UI Draw-List Emission
// ============================================================================

void LiveMenuIntegration::emitChrome(UiDrawList& dl,
                                     std::string_view headerTitle,
                                     std::string_view backgroundAssetKey) const {
    const float w = dl.viewportW;
    const float h = dl.viewportH;
    pushRect(dl, {0.0f, 0.0f, w, h}, kBgDark, kBgDark);
    if (!backgroundAssetKey.empty()) {
        pushImage(dl, {0.0f, 0.0f, w, h}, backgroundAssetKey, "backdrop");
    }
    pushRect(dl, {0.0f, 0.0f, w, 58.0f}, kHeaderBg, kPanelBorder);
    pushText(dl, {24.0f, 14.0f, w * 0.55f, 30.0f}, headerTitle, kAccentGold, 22.0f, "header_title");
    if (!dl.creditsBadge.empty()) {
        pushBadge(dl, {w - 220.0f, 14.0f, 196.0f, 30.0f}, dl.creditsBadge,
                  UiColor{42, 54, 40, 240}, kAccentGold, "credits_badge");
    }
    pushRect(dl, {0.0f, h - 40.0f, w, 40.0f}, kFooterBg, kPanelBorder);
    pushText(dl, {24.0f, h - 30.0f, w - 260.0f, 20.0f},
             dl.statusLine.empty() ? "Ready" : dl.statusLine, kTextSecondary, 13.0f, "status_line");
    pushText(dl, {w - 230.0f, h - 30.0f, 210.0f, 20.0f},
             "Up/Down Enter Esc", kTextMuted, 12.0f, "nav_hint");
}

void LiveMenuIntegration::emitMainMenuPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float panelW = std::min(380.0f, std::max(220.0f, dl.viewportW - 96.0f));
    const float panelX = 48.0f;
    const float panelY = 96.0f;
    const float gap = 8.0f;
    const float maxPanelH = std::max(120.0f, dl.viewportH - panelY - 68.0f);
    const float maxRowStep = vm.actions.empty()
        ? 52.0f
        : std::min(52.0f, (maxPanelH - 36.0f) / static_cast<float>(vm.actions.size()));
    const float rowH = std::max(26.0f, maxRowStep - gap);
    const float panelH = 36.0f + static_cast<float>(vm.actions.size()) * (rowH + gap);
    pushRect(dl, {panelX, panelY, panelW, panelH}, kPanelBg, kPanelBorder);

    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const UiRect r{panelX + 16.0f, panelY + 20.0f + static_cast<float>(i) * (rowH + gap),
                       panelW - 32.0f, rowH};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, idx);
        pushText(dl, {r.x + 14.0f, r.y + std::max(0.0f, (rowH - 22.0f) * 0.5f), r.w - 28.0f, std::min(22.0f, rowH)},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 16.0f, a.id, idx);
        pushHitRegion(dl, r, a.id, idx, a.enabled);
        if (focused && !a.tooltip.empty()) {
            dl.activeTooltip = a.tooltip;
        }
    }
}

void LiveMenuIntegration::emitProfileSelectPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float x = 48.0f;
    float y = 88.0f;
    const float w = dl.viewportW - 96.0f;
    pushRect(dl, {x, y - 12.0f, w, dl.viewportH - 134.0f}, kPanelBg, kPanelBorder);
    y += emitSummaryBar(dl, vm.summaryLines, x + 20.0f, y - 2.0f, w - 200.0f);

    const float rowH = 52.0f;
    const float rowGap = 8.0f;
    const float availH = std::max(rowH, dl.viewportH - 126.0f - y);
    const std::size_t maxRows =
        static_cast<std::size_t>(std::max(1, static_cast<int>((availH + rowGap) / (rowH + rowGap))));
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{x + 20.0f, y, w - 40.0f, rowH};
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 resolveItemBorder(focused, hovered, row.locked),
                 focused, hovered, row.selected, row.locked, row.id, navIdx);
        pushText(dl, {r.x + 14.0f, r.y + 8.0f, r.w - 180.0f, 20.0f},
                 row.title, kTextPrimary, 15.0f, row.id, navIdx);
        pushText(dl, {r.x + 14.0f, r.y + 29.0f, r.w - 180.0f, 16.0f},
                 row.subtitle, kTextSecondary, 12.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + r.w - 140.0f, r.y + 13.0f, 124.0f, 26.0f},
                      row.badge, UiColor{42, 62, 52, 240}, kAccentGold, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
        y += rowH + rowGap;
    }

    if (vm.rows.empty()) {
        pushText(dl, {x + 24.0f, y + 12.0f, w - 48.0f, 24.0f},
                 "No hunter profiles yet. Create a new hunter to begin.",
                 kTextSecondary, 14.0f, "profiles_empty_hint");
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float bx = x + 20.0f;
    const float by = dl.viewportH - 110.0f;
    const float btnGap = 12.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), w - 40.0f, btnGap, 96.0f, 180.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 38.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 12.0f, r.y + 9.0f, r.w - 24.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 14.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitContractSelectPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float startX = 40.0f;
    const float startY = 82.0f + emitSummaryBar(dl, vm.summaryLines, startX, 64.0f, dl.viewportW - 220.0f);
    const float cardW = std::min(370.0f, std::max(220.0f, dl.viewportW - 80.0f));
    const float cardH = 112.0f;
    const float gap = 16.0f;
    const int cols = std::max(1, static_cast<int>((dl.viewportW - 64.0f) / (cardW + gap)));
    const float availH = std::max(cardH, dl.viewportH - 112.0f - startY);
    const int maxRows = std::max(1, static_cast<int>((availH + gap) / (cardH + gap)));
    const std::size_t maxCards = static_cast<std::size_t>(cols * maxRows);
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxCards,
                                           static_cast<std::size_t>(cols));
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t vis = i - win.first;
        const int col = static_cast<int>(vis) % cols;
        const int rIdx = static_cast<int>(vis) / cols;
        const UiRect r{startX + static_cast<float>(col) * (cardW + gap),
                       startY + static_cast<float>(rIdx) * (cardH + gap),
                       cardW, cardH};
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 resolveItemBorder(focused, hovered, row.locked),
                 focused, hovered, row.selected, row.locked, row.id, navIdx);
        if (!row.previewAssetKey.empty()) {
            const UiRect thumb{r.x + 8.0f, r.y + 8.0f, 96.0f, 96.0f};
            pushImage(dl, thumb, row.previewAssetKey, row.id);

            // Styled mission card badge overlay so thumbnails read clearly even
            // when external STX preview art is not bound to the quad.
            UiColor accent = kAccentGreen;
            UiColor cardBg{24, 42, 34, 240};
            std::string typeTag = row.badge.empty() ? std::string("HUNT") : row.badge;
            if (row.locked) {
                accent = kAccentRed;
                cardBg = UiColor{40, 26, 26, 240};
                typeTag = "LOCKED";
            } else if (row.badge == "Trophy") {
                accent = kAccentGold;
                cardBg = UiColor{46, 38, 20, 240};
                typeTag = "TROPHY";
            } else if (row.badge == "Random") {
                accent = kAccentAmber;
                cardBg = UiColor{44, 32, 20, 240};
                typeTag = "RANDOM";
            } else if (row.badge == "Completed") {
                accent = kAccentGold;
                cardBg = UiColor{30, 44, 30, 240};
                typeTag = "DONE";
            }
            pushRect(dl, {thumb.x + 2.0f, thumb.y + 2.0f, thumb.w - 4.0f, thumb.h - 4.0f},
                     cardBg, accent, focused, hovered, row.selected, row.locked, row.id, navIdx);
            pushRect(dl, {thumb.x + 2.0f, thumb.y + 2.0f, thumb.w - 4.0f, 18.0f},
                     accent, accent, false, false, false, row.locked, row.id, navIdx);
            pushText(dl, {thumb.x + 6.0f, thumb.y + 4.0f, thumb.w - 12.0f, 14.0f},
                     typeTag, UiColor{16, 20, 22, 255}, 11.0f, row.id, navIdx);
            pushText(dl, {thumb.x + 6.0f, thumb.y + 38.0f, thumb.w - 12.0f, 18.0f},
                     shortZoneLabel(row.subtitle), accent, 12.0f, row.id, navIdx);
            if (!row.value.empty()) {
                pushText(dl, {thumb.x + 6.0f, thumb.y + 68.0f, thumb.w - 12.0f, 16.0f},
                         row.value, kTextSecondary, 10.0f, row.id, navIdx);
            }
        }
        pushText(dl, {r.x + 114.0f, r.y + 10.0f, r.w - 126.0f, 22.0f},
                 row.title, row.locked ? kTextMuted : kTextPrimary, 15.0f, row.id, navIdx);
        pushText(dl, {r.x + 114.0f, r.y + 36.0f, r.w - 126.0f, 18.0f},
                 row.subtitle, kTextSecondary, 12.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + 114.0f, r.y + 72.0f, 110.0f, 24.0f},
                      row.badge, row.locked ? kItemDisabledBg : UiColor{42, 62, 52, 240},
                      row.locked ? kAccentRed : kAccentGold, row.id);
        }
        if (!row.starAssetKey.empty()) {
            pushImage(dl, {r.x + r.w - 36.0f, r.y + 72.0f, 24.0f, 24.0f}, row.starAssetKey, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (vm.rows.empty()) {
        pushText(dl, {startX, startY + 24.0f, dl.viewportW - 80.0f, 24.0f},
                 "No contracts available for this profile.",
                 kTextSecondary, 15.0f, "contracts_empty_hint");
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float bx = 40.0f;
    const float by = dl.viewportH - 96.0f;
    const float btnGap = 12.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), dl.viewportW - 80.0f, btnGap, 96.0f, 180.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 38.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 12.0f, r.y + 9.0f, r.w - 24.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 14.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitLoadoutStorePrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    float y = 66.0f;
    y += emitSummaryBar(dl, vm.summaryLines, 40.0f, y, dl.viewportW - 220.0f);
    y += 4.0f;

    const float rowH = 48.0f;
    const float rowGap = 6.0f;
    const float availH = std::max(rowH, dl.viewportH - 112.0f - y);
    const std::size_t maxRows =
        static_cast<std::size_t>(std::max(1, static_cast<int>((availH + rowGap) / (rowH + rowGap))));
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    const float rowW = dl.viewportW - 80.0f;
    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{40.0f, y, rowW, rowH};
        bool isWeaponRow = false;
        for (const auto& w : catalog_.weapons) {
            if (pp::detail::hunt::iequalsAscii(w.id, row.id)) {
                isWeaponRow = true;
                break;
            }
        }
        const UiColor stripColor = isWeaponRow
            ? (row.selected ? UiColor{216, 178, 92, 255} : UiColor{156, 118, 60, 235})
            : (row.selected ? UiColor{96, 198, 134, 255} : UiColor{68, 128, 118, 235});
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 resolveItemBorder(focused, hovered, row.locked),
                 focused, hovered, row.selected, row.locked, row.id, navIdx);
        // Category strip + compact tag badge so Weapon vs Equipment rows scan instantly.
        pushRect(dl, {r.x + 2.0f, r.y + 2.0f, 6.0f, r.h - 4.0f}, stripColor, stripColor);
        pushBadge(dl, {r.x + 14.0f, r.y + 11.0f, 48.0f, 24.0f},
                  isWeaponRow ? "WPN" : "EQP",
                  isWeaponRow ? UiColor{74, 58, 32, 240} : UiColor{34, 62, 58, 240},
                  stripColor, row.id);
        pushText(dl, {r.x + 70.0f, r.y + 6.0f, r.w - 270.0f, 18.0f},
                 row.title, row.locked ? kTextMuted : kTextPrimary, 15.0f, row.id, navIdx);
        pushText(dl, {r.x + 70.0f, r.y + 26.0f, r.w - 270.0f, 16.0f},
                 row.subtitle, kTextSecondary, 12.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + r.w - 190.0f, r.y + 11.0f, 174.0f, 26.0f},
                      row.badge, row.selected ? UiColor{40, 88, 52, 245} : UiColor{44, 52, 58, 240},
                      row.locked ? kAccentAmber : kAccentGold, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
        y += rowH + rowGap;
    }

    if (vm.rows.empty()) {
        pushText(dl, {40.0f, y + 16.0f, rowW, 24.0f},
                 "No store items available.", kTextSecondary, 15.0f, "store_empty_hint");
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float bx = 40.0f;
    const float by = dl.viewportH - 96.0f;
    const float btnGap = 11.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), dl.viewportW - 80.0f, btnGap, 96.0f, 185.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 38.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 12.0f, r.y + 9.0f, r.w - 24.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 14.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitHuntBriefingPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float pw = std::min(760.0f, dl.viewportW - 120.0f);
    const float px = (dl.viewportW - pw) * 0.5f;
    const float py = 100.0f;
    constexpr float kBriefingFontSize = 14.0f;
    constexpr float kBriefingLineStep = 22.0f;
    constexpr float kBriefingParaGap = 6.0f;
    const float contentW = pw - 48.0f;

    std::vector<std::string> wrappedLines;
    wrappedLines.reserve(vm.summaryLines.size() * 2u);
    for (std::size_t i = 0; i < vm.summaryLines.size(); ++i) {
        const auto wrapped = wrapTextToWidth(vm.summaryLines[i], contentW, kBriefingFontSize);
        if (wrapped.empty()) {
            continue;
        }
        for (const auto& wl : wrapped) {
            wrappedLines.push_back(wl);
        }
        if (wrapped.size() > 1u && i + 1u < vm.summaryLines.size()) {
            wrappedLines.emplace_back();
        }
    }

    const float estContentH = 62.0f + static_cast<float>(wrappedLines.size()) * kBriefingLineStep +
                              kBriefingParaGap + 80.0f;
    const float maxPh = std::max(180.0f, dl.viewportH - py - 68.0f);
    const float ph = std::min(std::max(380.0f, estContentH), maxPh);
    pushRect(dl, {px, py, pw, ph}, kPanelBg, kAccentGold);
    pushText(dl, {px + 24.0f, py + 20.0f, contentW, 28.0f}, vm.title, kAccentGold, 20.0f);

    float bx = px + 24.0f;
    const float by = py + ph - 64.0f;
    float ly = py + 62.0f;
    for (const auto& line : wrappedLines) {
        if (ly + 20.0f > by - 10.0f) break;
        if (line.empty()) {
            ly += kBriefingParaGap;
            continue;
        }
        pushText(dl, {px + 24.0f, ly, contentW, 20.0f}, line, kTextPrimary, kBriefingFontSize);
        ly += kBriefingLineStep;
    }

    const int baseIdx = static_cast<int>(vm.rows.size());
    const float btnGap = 16.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), pw - 48.0f, btnGap, 100.0f, 180.0f);
    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = baseIdx + static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const UiRect r{bx, by, btnW, 42.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, idx);
        pushText(dl, {r.x + 14.0f, r.y + 11.0f, r.w - 28.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 15.0f, a.id, idx);
        pushHitRegion(dl, r, a.id, idx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
    }
}

void LiveMenuIntegration::emitLoadingPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const std::size_t maxSummary = std::min<std::size_t>(vm.summaryLines.size(), 4u);
    const float actionsH = vm.actions.empty() ? 0.0f : 56.0f;
    const float panelH = 140.0f + static_cast<float>(maxSummary) * 22.0f + actionsH;
    const float pw = std::min(680.0f, dl.viewportW - 120.0f);
    const float px = (dl.viewportW - pw) * 0.5f;
    const float py = (dl.viewportH - panelH) * 0.5f;
    pushRect(dl, {px, py, pw, panelH}, kPanelBg, kPanelBorder);
    pushText(dl, {px + 24.0f, py + 22.0f, pw - 48.0f, 26.0f}, vm.title, kTextPrimary, 18.0f);

    float ly = py + 54.0f;
    for (std::size_t i = 0; i < maxSummary; ++i) {
        pushText(dl, {px + 24.0f, ly, pw - 48.0f, 18.0f},
                 vm.summaryLines[i], kTextSecondary, 13.0f, "load_summary_line");
        ly += 22.0f;
    }

    const float sliderY = py + panelH - 54.0f - actionsH;
    pushSlider(dl, {px + 24.0f, sliderY, pw - 48.0f, 28.0f},
               shell_->router().loadProgress(), kAccentGreen, "Loading Zone", false, false, "load_progress");

    if (!vm.actions.empty()) {
        float bx = px + 24.0f;
        const float by = py + panelH - 54.0f;
        const float btnGap = 12.0f;
        const float btnW = computeButtonWidth(vm.actions.size(), pw - 48.0f, btnGap, 96.0f, 160.0f);
        const int baseIdx = static_cast<int>(vm.rows.size());
        for (std::size_t i = 0; i < vm.actions.size(); ++i) {
            const auto& a = vm.actions[i];
            const int idx = baseIdx + static_cast<int>(i);
            const bool focused = (nav_.selectedIndex() == idx);
            const bool hovered = (hoveredIndex_ == idx);
            const UiRect r{bx, by, btnW, 36.0f};
            pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                     resolveItemBorder(focused, hovered, !a.enabled),
                     focused, hovered, false, !a.enabled, a.id, idx);
            pushText(dl, {r.x + 12.0f, r.y + 8.0f, r.w - 24.0f, 20.0f},
                     a.label, a.enabled ? kTextPrimary : kTextMuted, 14.0f, a.id, idx);
            pushHitRegion(dl, r, a.id, idx, a.enabled);
            if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
            bx += btnW + btnGap;
        }
    }
}

void LiveMenuIntegration::emitInHuntPrimitives(UiDrawList& dl) const {
    // Minimal non-intrusive badge during live hunt; full gameplay HUD is rendered by Native/hud.
    pushBadge(dl, {dl.viewportW - 176.0f, 14.0f, 156.0f, 28.0f},
              "ESC: Pause Menu", UiColor{16, 22, 24, 175}, kTextSecondary, "pause_hint");
}

void LiveMenuIntegration::emitPauseMenuPrimitives(UiDrawList& dl) const {
    const float w = dl.viewportW;
    const float h = dl.viewportH;
    pushRect(dl, {0.0f, 0.0f, w, h}, kBgOverlay, kBgOverlay);

    const float pw = std::min(360.0f, std::max(220.0f, w - 48.0f));
    const float ph = std::min(330.0f, std::max(200.0f, h - 76.0f));
    const float px = (w - pw) * 0.5f;
    const float py = std::max(12.0f, (h - 58.0f - ph) * 0.5f);
    pushRect(dl, {px, py, pw, ph}, kPanelBg, kAccentGold);
    pushText(dl, {px + 24.0f, py + 18.0f, pw - 48.0f, 30.0f}, "PAUSED", kAccentGold, 22.0f, "pause_title");

    const auto items = buildNavItemsForCurrentView();
    const float rowStep = items.empty()
        ? 48.0f
        : std::min(48.0f, (ph - 76.0f) / static_cast<float>(items.size()));
    const float rowH = std::max(24.0f, rowStep - 8.0f);
    auto pauseTooltip = [](std::string_view id) -> std::string_view {
        if (id == "resume") return "Return to the active hunt.";
        if (id == "settings") return "Adjust field of view, audio, and gameplay settings.";
        if (id == "restart_hunt") return "Reload the current mission from the start.";
        if (id == "main_menu") return "Leave the current hunt and return to the main menu.";
        if (id == "exit") return "Quit Primal Prey.";
        return {};
    };
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const UiRect r{px + 24.0f, py + 62.0f + static_cast<float>(i) * rowStep, pw - 48.0f, rowH};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !items[i].enabled),
                 resolveItemBorder(focused, hovered, !items[i].enabled),
                 focused, hovered, false, !items[i].enabled, items[i].id, idx);
        pushText(dl, {r.x + 14.0f, r.y + std::max(0.0f, (rowH - 20.0f) * 0.5f), r.w - 28.0f, std::min(20.0f, rowH)},
                 items[i].label, kTextPrimary, 15.0f, items[i].id, idx);
        pushHitRegion(dl, r, items[i].id, idx, items[i].enabled);
        if (focused) {
            const std::string_view tip = pauseTooltip(items[i].id);
            if (!tip.empty()) dl.activeTooltip = std::string(tip);
        }
    }
}

void LiveMenuIntegration::emitPostHuntSummaryPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float pw = std::min(720.0f, dl.viewportW - 120.0f);
    const float px = (dl.viewportW - pw) * 0.5f;
    const float py = 96.0f;
    const float estContentH = 24.0f + static_cast<float>(vm.summaryLines.size()) * 26.0f +
                              static_cast<float>(vm.rows.size()) * 46.0f + 78.0f;
    const float maxPh = std::max(180.0f, dl.viewportH - py - 68.0f);
    const float ph = std::min(std::max(400.0f, estContentH), maxPh);
    pushRect(dl, {px, py, pw, ph}, kPanelBg, kAccentGold);

    float bx = px + 24.0f;
    const float by = py + ph - 66.0f;
    float ly = py + 24.0f;
    for (const auto& line : vm.summaryLines) {
        if (ly + 22.0f > by - 10.0f) break;
        pushText(dl, {px + 24.0f, ly, pw - 48.0f, 22.0f}, line, kTextPrimary, 15.0f);
        ly += 26.0f;
    }

    int navIdx = 0;
    for (const auto& row : vm.rows) {
        if (ly + 40.0f > by - 10.0f) break;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{px + 24.0f, ly, pw - 48.0f, 40.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 resolveItemBorder(focused, hovered, row.locked),
                 focused, hovered, row.selected, row.locked, row.id, navIdx);
        const float textW = row.badge.empty() ? (r.w - 24.0f) : (r.w - 154.0f);
        const std::string rowLabel =
            row.subtitle.empty() ? row.title : (row.title + " - " + row.subtitle);
        pushText(dl, {r.x + 12.0f, r.y + 10.0f, textW, 20.0f},
                 rowLabel, kAccentGold, 13.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + r.w - 134.0f, r.y + 8.0f, 122.0f, 24.0f},
                      row.badge, UiColor{46, 52, 42, 240}, kTextPrimary, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
        ly += 46.0f;
        ++navIdx;
    }

    navIdx = static_cast<int>(vm.rows.size());
    const float btnGap = 12.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), pw - 48.0f, btnGap, 110.0f, 180.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 42.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 12.0f, r.y + 11.0f, r.w - 24.0f, 20.0f},
                 a.label, kTextPrimary, 14.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitTrophyRoomPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float startX = 40.0f;
    const float startY = 88.0f + emitSummaryBar(dl, vm.summaryLines, startX, 64.0f, dl.viewportW - 220.0f);
    const float gap = 16.0f;
    const float detailW = inspectedTrophy_.has_value()
        ? std::min(292.0f, std::max(210.0f, dl.viewportW * 0.36f))
        : 0.0f;
    const float gridW = inspectedTrophy_.has_value()
        ? std::max(200.0f, dl.viewportW - detailW - 96.0f)
        : std::max(200.0f, dl.viewportW - 80.0f);
    const float plaqueW = std::min(360.0f, gridW);
    const float plaqueH = 112.0f;
    const int cols = std::max(1, static_cast<int>((gridW + gap) / (plaqueW + gap)));
    const float availH = std::max(plaqueH, dl.viewportH - 112.0f - startY);
    const int maxRows = std::max(1, static_cast<int>((availH + gap) / (plaqueH + gap)));
    const std::size_t maxPlaques = static_cast<std::size_t>(cols * maxRows);
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxPlaques,
                                           static_cast<std::size_t>(cols));
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t vis = i - win.first;
        const int col = static_cast<int>(vis) % cols;
        const int rIdx = static_cast<int>(vis) / cols;
        const UiRect r{startX + static_cast<float>(col) * (plaqueW + gap),
                       startY + static_cast<float>(rIdx) * (plaqueH + gap),
                       plaqueW, plaqueH};
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 kAccentGold, focused, hovered, row.selected, row.locked, row.id, navIdx);
        pushBorder(dl, {r.x + 4.0f, r.y + 4.0f, r.w - 8.0f, r.h - 8.0f}, kPanelBorder,
                   focused, hovered, row.id, navIdx);
        if (!row.previewAssetKey.empty()) {
            pushImage(dl, {r.x + 10.0f, r.y + 10.0f, 92.0f, 92.0f}, row.previewAssetKey, row.id);
        }
        pushText(dl, {r.x + 114.0f, r.y + 14.0f, r.w - 128.0f, 22.0f},
                 row.title, kAccentGold, 15.0f, row.id, navIdx);
        pushText(dl, {r.x + 114.0f, r.y + 42.0f, r.w - 128.0f, 18.0f},
                 row.subtitle, kTextSecondary, 12.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + 114.0f, r.y + 72.0f, 130.0f, 24.0f},
                      row.badge, UiColor{46, 52, 42, 240}, kTextPrimary, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (vm.rows.empty()) {
        pushText(dl, {startX, startY + 24.0f, gridW, 24.0f},
                 "No trophies recorded yet.", kTextSecondary, 15.0f, "trophy_empty_hint");
    }

    if (inspectedTrophy_.has_value()) {
        const float thumbH = inspectedTrophy_->signAssetKey.empty() ? 0.0f : 84.0f;
        const float maxDetailH = std::max(160.0f, dl.viewportH - startY - 112.0f);
        const float desiredDetailH =
            std::max(240.0f, 56.0f + thumbH + static_cast<float>(inspectedTrophy_->detailLines.size()) * 22.0f + 16.0f);
        const float detailH = std::min(desiredDetailH, maxDetailH);
        const UiRect detail{dl.viewportW - detailW - 40.0f, startY, detailW, detailH};
        pushRect(dl, detail, kPanelBg, kAccentGold, false, false, false, false, "trophy_detail");
        pushText(dl, {detail.x + 16.0f, detail.y + 14.0f, detail.w - 32.0f, 24.0f},
                 inspectedTrophy_->title, kAccentGold, 16.0f, "trophy_detail_title");
        float dy = detail.y + 46.0f;
        if (!inspectedTrophy_->signAssetKey.empty()) {
            pushImage(dl, {detail.x + 16.0f, dy, 76.0f, 76.0f},
                      inspectedTrophy_->signAssetKey, "trophy_detail_image");
            dy += thumbH;
        }
        for (const auto& line : inspectedTrophy_->detailLines) {
            if (dy + 18.0f > detail.y + detail.h - 10.0f) break;
            pushText(dl, {detail.x + 16.0f, dy, detail.w - 32.0f, 18.0f},
                     line, kTextPrimary, 13.0f);
            dy += 22.0f;
        }
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float bx = 40.0f;
    const float by = dl.viewportH - 96.0f;
    const float btnGap = 8.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), dl.viewportW - 80.0f, btnGap, 96.0f, 142.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 38.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 10.0f, r.y + 9.0f, r.w - 20.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 13.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitDinopediaPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float startX = 40.0f;
    const float startY = 86.0f + emitSummaryBar(dl, vm.summaryLines, startX, 64.0f, dl.viewportW - 220.0f);
    const float gap = 16.0f;
    const float detailW = inspectedSpecies_.has_value()
        ? std::min(292.0f, std::max(210.0f, dl.viewportW * 0.36f))
        : 0.0f;
    const float gridW = inspectedSpecies_.has_value()
        ? std::max(200.0f, dl.viewportW - detailW - 96.0f)
        : std::max(200.0f, dl.viewportW - 80.0f);
    const float cardW = std::min(360.0f, gridW);
    const float cardH = 112.0f;
    const int cols = std::max(1, static_cast<int>((gridW + gap) / (cardW + gap)));
    const float availH = std::max(cardH, dl.viewportH - 112.0f - startY);
    const int maxRows = std::max(1, static_cast<int>((availH + gap) / (cardH + gap)));
    const std::size_t maxCards = static_cast<std::size_t>(cols * maxRows);
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxCards,
                                           static_cast<std::size_t>(cols));
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t vis = i - win.first;
        const int col = static_cast<int>(vis) % cols;
        const int rIdx = static_cast<int>(vis) / cols;
        const UiRect r{startX + static_cast<float>(col) * (cardW + gap),
                       startY + static_cast<float>(rIdx) * (cardH + gap),
                       cardW, cardH};
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        pushRect(dl, r, resolveItemFill(focused, hovered, row.selected, row.locked),
                 resolveItemBorder(focused, hovered, row.locked),
                 focused, hovered, row.selected, row.locked, row.id, navIdx);
        if (!row.previewAssetKey.empty()) {
            pushImage(dl, {r.x + 10.0f, r.y + 10.0f, 92.0f, 92.0f}, row.previewAssetKey, row.id);
        }
        pushText(dl, {r.x + 114.0f, r.y + 12.0f, r.w - 128.0f, 22.0f},
                 row.title, kTextPrimary, 15.0f, row.id, navIdx);
        pushText(dl, {r.x + 114.0f, r.y + 38.0f, r.w - 128.0f, 18.0f},
                 row.subtitle, kTextSecondary, 12.0f, row.id, navIdx);
        if (!row.badge.empty()) {
            pushBadge(dl, {r.x + 114.0f, r.y + 72.0f, 118.0f, 24.0f},
                      row.badge, UiColor{54, 46, 40, 240}, kAccentAmber, row.id);
        }
        pushHitRegion(dl, r, row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (vm.rows.empty()) {
        pushText(dl, {startX, startY + 24.0f, gridW, 24.0f},
                 "No matching species found.", kTextSecondary, 15.0f, "dino_empty_hint");
    }

    if (inspectedSpecies_.has_value()) {
        const std::string previewKey = dinopediaPreviewAssetKey(inspectedSpecies_->speciesName);
        const float thumbH = previewKey.empty() ? 0.0f : 84.0f;
        const float maxDetailH = std::max(160.0f, dl.viewportH - startY - 112.0f);
        const float desiredDetailH = std::max(260.0f, 204.0f + thumbH);
        const float detailH = std::min(desiredDetailH, maxDetailH);
        const UiRect detail{dl.viewportW - detailW - 40.0f, startY, detailW, detailH};
        pushRect(dl, detail, kPanelBg, kAccentAmber, false, false, false, false, "dino_detail");
        pushText(dl, {detail.x + 16.0f, detail.y + 14.0f, detail.w - 32.0f, 24.0f},
                 inspectedSpecies_->speciesName, kAccentGold, 16.0f, "dino_detail_title");
        pushBadge(dl, {detail.x + 16.0f, detail.y + 44.0f, 120.0f, 22.0f},
                  inspectedSpecies_->isCarnivore ? "Carnivore" : "Herbivore",
                  UiColor{54, 46, 40, 240}, kAccentAmber, "dino_detail_diet");
        float dy = detail.y + 74.0f;
        if (!previewKey.empty() && dy + 76.0f <= detail.y + detail.h - 10.0f) {
            pushImage(dl, {detail.x + 16.0f, dy, 76.0f, 76.0f}, previewKey, "dino_detail_image");
            dy += thumbH;
        }
        if (!inspectedSpecies_->description.empty() && dy + 18.0f <= detail.y + detail.h - 10.0f) {
            const auto descLines =
                wrapTextToWidth(inspectedSpecies_->description, detail.w - 32.0f, 12.0f);
            for (const auto& dlLine : descLines) {
                if (dy + 16.0f > detail.y + detail.h - 46.0f) break;
                pushText(dl, {detail.x + 16.0f, dy, detail.w - 32.0f, 16.0f},
                         dlLine, kTextPrimary, 12.0f);
                dy += 18.0f;
            }
            dy += 6.0f;
        }
        if (dy + 18.0f <= detail.y + detail.h - 10.0f) {
            pushText(dl, {detail.x + 16.0f, dy, detail.w - 32.0f, 18.0f},
                     "Legs: " + std::to_string(inspectedSpecies_->numLegs), kTextSecondary, 12.0f);
            dy += 22.0f;
        }
        if (dy + 18.0f <= detail.y + detail.h - 10.0f) {
            pushText(dl, {detail.x + 16.0f, dy, detail.w - 32.0f, 18.0f},
                     "Run speed: " + std::to_string(inspectedSpecies_->runSpeed), kTextSecondary, 12.0f);
        }
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float bx = 40.0f;
    const float by = dl.viewportH - 96.0f;
    const float btnGap = 11.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), dl.viewportW - 80.0f, btnGap, 110.0f, 175.0f);
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const UiRect r{bx, by, btnW, 38.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, navIdx);
        pushText(dl, {r.x + 12.0f, r.y + 9.0f, r.w - 24.0f, 20.0f},
                 a.label, a.enabled ? kTextPrimary : kTextMuted, 13.0f, a.id, navIdx);
        pushHitRegion(dl, r, a.id, navIdx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitSettingsPrimitives(UiDrawList& dl) const {
    const float w = dl.viewportW;
    const float h = dl.viewportH;
    pushRect(dl, {0.0f, 0.0f, w, h}, kBgOverlay, kBgOverlay);

    const float pw = std::min(560.0f, std::max(280.0f, w - 48.0f));
    const float ph = std::min(620.0f, std::max(260.0f, h - 76.0f));
    const float px = (w - pw) * 0.5f;
    const float py = std::max(12.0f, (h - 58.0f - ph) * 0.5f);
    pushRect(dl, {px, py, pw, ph}, kPanelBg, kAccentGold);
    pushText(dl, {px + 24.0f, py + 18.0f, pw - 48.0f, 28.0f}, "SETTINGS", kAccentGold, 22.0f, "settings_title");

    const auto items = buildNavItemsForCurrentView();
    const float rowStep = items.empty()
        ? 40.0f
        : std::min(40.0f, (ph - 72.0f) / static_cast<float>(items.size()));
    const float rowH = std::max(20.0f, rowStep - 5.0f);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const UiRect r{px + 24.0f, py + 58.0f + static_cast<float>(i) * rowStep, pw - 48.0f, rowH};
        if (items[i].id == "fov_slider") {
            const float fovNorm = clampFloat(static_cast<float>(workingSettings_.fov - 60) / 60.0f, 0.0f, 1.0f);
            pushSlider(dl, r, fovNorm, kAccentGreen, buildSettingsRowText(items[i].id),
                       focused, hovered, items[i].id, idx);
            pushHitRegion(dl, r, items[i].id, idx, true, true);
        } else if (items[i].id == "volume_slider") {
            const float volNorm = clampFloat(static_cast<float>(workingSettings_.masterVolume) / 100.0f, 0.0f, 1.0f);
            pushSlider(dl, r, volNorm, kAccentGold, buildSettingsRowText(items[i].id),
                       focused, hovered, items[i].id, idx);
            pushHitRegion(dl, r, items[i].id, idx, true, true);
        } else if (items[i].id == "sensitivity_slider") {
            const float sensNorm = clampFloat(static_cast<float>(workingSettings_.mouseSensitivity - 20) / 280.0f, 0.0f, 1.0f);
            pushSlider(dl, r, sensNorm, kAccentGreen, buildSettingsRowText(items[i].id),
                       focused, hovered, items[i].id, idx);
            pushHitRegion(dl, r, items[i].id, idx, true, true);
        } else {
            pushRect(dl, r, resolveItemFill(focused, hovered, false, !items[i].enabled),
                     resolveItemBorder(focused, hovered, !items[i].enabled),
                     focused, hovered, false, !items[i].enabled, items[i].id, idx);
            pushText(dl, {r.x + 12.0f, r.y + std::max(0.0f, (rowH - 20.0f) * 0.5f), r.w - 24.0f, std::min(20.0f, rowH)},
                     buildSettingsRowText(items[i].id), kTextPrimary, 14.0f, items[i].id, idx);
            pushHitRegion(dl, r, items[i].id, idx, items[i].enabled);
        }
        if (focused) {
            dl.activeTooltip = buildSettingsRowTooltip(items[i].id);
        }
    }
}

void LiveMenuIntegration::emitCreditsPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    emitChrome(dl, vm.title, vm.backgroundAssetKey);

    const float pw = std::min(680.0f, dl.viewportW - 120.0f);
    const float px = (dl.viewportW - pw) * 0.5f;
    const float py = 100.0f;
    const float ph = std::min(360.0f, std::max(180.0f, dl.viewportH - py - 68.0f));
    const float by = py + ph - 58.0f;
    pushRect(dl, {px, py, pw, ph}, kPanelBg, kPanelBorder);
    float ly = py + 24.0f;
    for (const auto& line : vm.summaryLines) {
        if (ly + 22.0f > by - 10.0f) break;
        pushText(dl, {px + 24.0f, ly, pw - 48.0f, 22.0f}, line, kTextPrimary, 15.0f);
        ly += 26.0f;
    }

    const int baseIdx = static_cast<int>(vm.rows.size());
    float bx = px + 24.0f;
    const float btnGap = 12.0f;
    const float btnW = computeButtonWidth(vm.actions.size(), pw - 48.0f, btnGap, 96.0f, 160.0f);
    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = baseIdx + static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const UiRect r{bx, by, btnW, 40.0f};
        pushRect(dl, r, resolveItemFill(focused, hovered, false, !a.enabled),
                 resolveItemBorder(focused, hovered, !a.enabled),
                 focused, hovered, false, !a.enabled, a.id, idx);
        pushText(dl, {r.x + 12.0f, r.y + 10.0f, r.w - 24.0f, 20.0f},
                 a.label, kTextPrimary, 14.0f, a.id, idx);
        pushHitRegion(dl, r, a.id, idx, a.enabled);
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        bx += btnW + btnGap;
    }
}

UiDrawList LiveMenuIntegration::buildDrawList(float viewportW, float viewportH) const {
    UiDrawList dl;
    dl.viewportW = (std::isfinite(viewportW) && viewportW > 64.0f) ? viewportW : 1280.0f;
    dl.viewportH = (std::isfinite(viewportH) && viewportH > 64.0f) ? viewportH : 720.0f;
    dl.screenId = menu_.currentScreen();
    dl.appState = shell_->router().state();
    dl.pauseMenuOpen = pauseMenuOpen_;
    dl.settingsOpen = settingsOpen_;
    dl.statusLine = !lastStatus_.empty() ? lastStatus_ : menu_.lastStatusMessage();

    if (menu_.flow().activeProfile().has_value()) {
        dl.creditsBadge = formatCreditsBadge(menu_.flow().activeProfile()->credits);
    }

    auto emitTooltipOverlay = [&]() {
        if (dl.activeTooltip.empty()) return;
        const UiRect tipRect{24.0f, dl.viewportH - 57.0f,
                             std::max(120.0f, dl.viewportW - 48.0f), 17.0f};
        pushRect(dl, tipRect, UiColor{22, 28, 30, 232}, kPanelBorder,
                 false, false, false, false, "active_tooltip");
        pushText(dl, {tipRect.x + 8.0f, tipRect.y + 1.0f, tipRect.w - 16.0f, 15.0f},
                 dl.activeTooltip, kAccentGold, 11.0f, "active_tooltip_text");
    };

    if (pauseMenuOpen_) {
        dl.title = "Paused";
        emitPauseMenuPrimitives(dl);
        emitTooltipOverlay();
        return dl;
    }
    if (settingsOpen_) {
        dl.title = "Settings";
        emitSettingsPrimitives(dl);
        emitTooltipOverlay();
        return dl;
    }

    switch (menu_.currentScreen()) {
        case ScreenId::MainMenu:
            dl.title = "Primal Prey";
            emitMainMenuPrimitives(dl);
            break;
        case ScreenId::ProfileSelect:
            dl.title = "Select Hunter";
            emitProfileSelectPrimitives(dl);
            break;
        case ScreenId::ContractSelect:
            dl.title = "Choose Mission";
            emitContractSelectPrimitives(dl);
            break;
        case ScreenId::LoadoutStore:
            dl.title = "Loadout & Shop";
            emitLoadoutStorePrimitives(dl);
            break;
        case ScreenId::HuntBriefing:
            dl.title = "Hunt Briefing";
            emitHuntBriefingPrimitives(dl);
            break;
        case ScreenId::Loading:
            dl.title = "Loading...";
            emitLoadingPrimitives(dl);
            break;
        case ScreenId::InHunt:
            dl.title = "Live Hunt";
            emitInHuntPrimitives(dl);
            break;
        case ScreenId::PostHuntSummary:
            dl.title = "Hunt Summary";
            emitPostHuntSummaryPrimitives(dl);
            break;
        case ScreenId::TrophyRoom:
            dl.title = "Trophy Room";
            emitTrophyRoomPrimitives(dl);
            break;
        case ScreenId::Dinopedia:
            dl.title = "Dinopedia";
            emitDinopediaPrimitives(dl);
            break;
        case ScreenId::Credits:
            dl.title = "Credits";
            emitCreditsPrimitives(dl);
            break;
    }

    emitTooltipOverlay();
    return dl;
}

} // namespace pp::ui
