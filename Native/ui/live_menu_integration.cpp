#include "ui/live_menu_integration.hpp"
#include "ui/authentic_menu_assets.hpp"
#include "renderer/modern_graphics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    pushBadge(dl, {t.toScreenX(490.0f), t.toScreenY(82.0f), t.toScreenW(114.0f), t.toScreenH(18.0f)},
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

bool LiveMenuIntegration::isLoadoutRowOnActiveTab(std::string_view itemId) const noexcept {
    if (loadoutTab_ == LoadoutTab::Weapons) {
        return catalog_.findWeapon(itemId) != nullptr;
    }
    return catalog_.findEquipment(itemId) != nullptr;
}

std::vector<ScreenRow> LiveMenuIntegration::filterLoadoutRows(
    const std::vector<ScreenRow>& rows) const {
    std::vector<ScreenRow> filtered;
    filtered.reserve(rows.size());
    for (const auto& r : rows) {
        if (isLoadoutRowOnActiveTab(r.id)) {
            filtered.push_back(r);
        }
    }
    return filtered;
}

int LiveMenuIntegration::settingsTabForItem(std::string_view id) noexcept {
    // -1: shown on every tab (footer). 0 GRAPHICS, 1 AUDIO, 2 CONTROLS, 3 KEYS (read-only list).
    if (id == "apply_settings" || id == "apply" || id == "save_settings" ||
        id == "back" || id == "cancel") return -1;
    if (id == "volume_slider" || id == "toggle_sound3d" || id == "toggle_music" ||
        id == "toggle_ambient" || id == "toggle_interfacemusic") return 1;
    if (id == "sensitivity_slider" || id == "toggle_inverty" || id == "toggle_autoreload" ||
        id == "toggle_fastscopes") return 2;
    return 0;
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
        std::vector<pp::app::MenuNavItem> all = {
            {"display_mode", "Display Mode", true},
            {"resolution", "Resolution", true},
            {"toggle_vsync", "VSync", true},
            {"fps_cap", "FPS Cap", true},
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
            {"fog_mode", "Fog", true},
            {"toggle_menucrt", "Menu CRT Filter", true},
            {"msaa_mode", "Anti-Aliasing (MSAA)", true},
            {"aniso_mode", "Anisotropic Filtering", true},
            {"draw_distance", "Draw Distance", true},
            {"shadow_mode", "Dynamic Shadows", true},
            {"toggle_reflections", "Reflections (Water & Gun)", true},
            {"apply_settings", "Apply Settings", true},
            {"back", "Back", true},
        };
        std::vector<pp::app::MenuNavItem> shown;
        const int tab = static_cast<int>(settingsTab_);
        for (auto& it : all) {
            const int t = settingsTabForItem(it.id);
            if (t < 0 || t == tab) shown.push_back(std::move(it));
        }
        return shown;
    }

    const ScreenViewModel vm = menu_.buildCurrentView();
    std::vector<pp::app::MenuNavItem> items;
    if (vm.screenId == ScreenId::LoadoutStore) {
        const auto filtered = filterLoadoutRows(vm.rows);
        items.reserve(filtered.size() + vm.actions.size());
        for (const auto& r : filtered) {
            // Keep locked weapons/equipment focusable so Up/Down walks every row
            // and the INFORMATION panel updates for unaffordable/at-cap items.
            items.push_back({r.id, r.title, r.selectable});
        }
    } else {
        items.reserve(vm.rows.size() + vm.actions.size());
        for (const auto& r : vm.rows) {
            items.push_back({r.id, r.title, r.selectable && !r.locked});
        }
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
    const auto res = menu_.flow().transitionTo(ScreenId::ProfileSelect);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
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
    const auto res = menu_.flow().transitionTo(ScreenId::ContractSelect);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    // Ensure a default unlocked mission is selected when entering Mission Select so
    // clicking NEXT -> Equipment -> HUNT always has a valid contract.
    if (!menu_.flow().selectedContract().has_value()) {
        for (const auto& c : catalog_.contracts) {
            if (!c.isRandom && !c.isTrophyHunt && c.requiredBaseEpisode == selectedEpisodeTab_) {
                if (menu_.selectContract(c.objectName).ok) break;
            }
        }
        if (!menu_.flow().selectedContract().has_value()) {
            for (const auto& c : catalog_.contracts) {
                if (menu_.selectContract(c.objectName).ok) break;
            }
        }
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
    if (const ContractEntry* ce = catalog_.findContract(contractObjectName); ce != nullptr) {
        if (!ce->isRandom && !ce->isTrophyHunt) {
            selectedEpisodeTab_ = clampInt(ce->requiredBaseEpisode, 1, 4);
        }
    }
    syncNavigation(true);
    return true;
}

bool LiveMenuIntegration::setSelectedEpisodeTab(int episode) {
    const int clamped = clampInt(episode, 1, 4);
    const bool changed = (selectedEpisodeTab_ != clamped);
    selectedEpisodeTab_ = clamped;
    // Select the first story mission belonging to the chosen episode so the mission
    // briefing/preview and active contract immediately reflect the newly chosen episode.
    for (const auto& ce : catalog_.contracts) {
        if (!ce.isRandom && !ce.isTrophyHunt && ce.requiredBaseEpisode == clamped && !ce.objectName.empty()) {
            if (selectContract(ce.objectName)) {
                return true;
            }
            break;
        }
    }
    syncNavigation(true);
    return changed || true;
}

bool LiveMenuIntegration::openLoadoutStore() {
    const auto res = menu_.flow().transitionTo(ScreenId::LoadoutStore);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    syncRouterToScreen(menu_.currentScreen());
    lastStatus_ = "Loadout / Shop";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openHuntBriefing() {
    const auto res = menu_.flow().enterHuntBriefing();
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    pendingLaunch_ = menu_.buildLaunchDescriptor();
    syncRouterToScreen(ScreenId::HuntBriefing);
    lastStatus_ = "Hunt Briefing";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::beginHuntLoad() {
    // Ensure a contract is selected if the player clicked straight through Mission Select -> Loadout -> HUNT.
    if (!menu_.flow().selectedContract().has_value()) {
        for (const auto& c : catalog_.contracts) {
            if (!c.isRandom && !c.isTrophyHunt && c.requiredBaseEpisode == selectedEpisodeTab_) {
                if (menu_.selectContract(c.objectName).ok) break;
            }
        }
        if (!menu_.flow().selectedContract().has_value()) {
            for (const auto& c : catalog_.contracts) {
                if (menu_.selectContract(c.objectName).ok) break;
            }
        }
    }
    // Original Primal Prey: a hunt cannot start without a weapon equipped in Loadout.
    if (menu_.flow().activeProfile().has_value()) {
        const auto& prof = *menu_.flow().activeProfile();
        const bool hasWeapon = !std::string(trimAscii(prof.equippedWeaponId)).empty() ||
                               !prof.equippedWeaponIds.empty();
        if (!hasWeapon) {
            lastStatus_ = "Equip or buy a weapon in Loadout before starting the hunt.";
            return false;
        }
    }
    // Prepare launch briefing data in-place without ever showing an intermediate Mission Briefing screen.
    if (menu_.currentScreen() == ScreenId::LoadoutStore ||
        menu_.currentScreen() == ScreenId::ContractSelect) {
        const auto prep = menu_.flow().prepareHuntBriefing();
        if (!prep.ok) {
            lastStatus_ = prep.error;
            return false;
        }
    }
    const auto res = menu_.flow().transitionTo(ScreenId::Loading);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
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
    if (menu_.currentScreen() == ScreenId::Loading) {
        const auto res = menu_.flow().transitionTo(ScreenId::InHunt);
        if (!res.ok) {
            lastStatus_ = res.error;
            return false;
        }
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    if (shell_->router().state() == pp::app::AppState::Loading) {
        shell_->router().completeLoad();
    }
    ++huntStartCount_;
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
    settingsTab_ = SettingsTab::Graphics;
    lastStatus_ = "Settings";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::closeSettings(bool applyChanges) {
    if (!settingsOpen_) return false;
    bool applied = false;
    if (applyChanges) {
        applied = applyWorkingSettings();
        if (!applied) {
            return false;
        }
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

// Modern 16:9 and 21:9 ultrawide resolutions (+ classic 640x480).
constexpr std::array<ResolutionPreset, 10> kResolutionPresets{{
    {640, 480},
    {1280, 720},   // 16:9
    {1600, 900},   // 16:9
    {1920, 1080},  // 16:9
    {2560, 1080},  // 21:9 Ultrawide
    {2560, 1440},  // 16:9
    {3440, 1440},  // 21:9 Ultrawide
    {3840, 1600},  // 21:9 Ultrawide
    {3840, 2160},  // 16:9 4K
    {5120, 2160},  // 21:9 5K2K Ultrawide
}};

constexpr std::array<int, 6> kFpsCapPresets{{0, 60, 120, 144, 165, 240}};

std::string resolutionAspectTag(int w, int h) {
    if (w <= 0 || h <= 0) return {};
    const double ar = static_cast<double>(w) / static_cast<double>(h);
    if (ar >= 2.2) return " (21:9)";
    if (ar >= 1.7) return " (16:9)";
    if (ar >= 1.55) return " (16:10)";
    return " (4:3)";
}
} // namespace

bool LiveMenuIntegration::adjustFov(int deltaDegrees) {
    workingSettings_.fov = clampInt(workingSettings_.fov + deltaDegrees, 60, 120);
    lastStatus_ = "FOV: " + std::to_string(workingSettings_.fov);
    return true;
}

bool LiveMenuIntegration::cycleDisplayMode(int /*delta*/) {
    workingSettings_.borderlessFullscreen = !workingSettings_.borderlessFullscreen;
    lastStatus_ = std::string("Display Mode: ") +
                  (workingSettings_.borderlessFullscreen ? "Borderless Fullscreen" : "Windowed");
    return true;
}

bool LiveMenuIntegration::cycleResolution(int delta) {
    int currentIdx = 3; // default 1920x1080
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
                  std::to_string(workingSettings_.resolutionHeight) +
                  resolutionAspectTag(workingSettings_.resolutionWidth, workingSettings_.resolutionHeight);
    return true;
}

bool LiveMenuIntegration::cycleFpsCap(int delta) {
    int currentIdx = 0;
    for (std::size_t i = 0; i < kFpsCapPresets.size(); ++i) {
        if (kFpsCapPresets[i] == workingSettings_.fpsCap) {
            currentIdx = static_cast<int>(i);
            break;
        }
    }
    const int n = static_cast<int>(kFpsCapPresets.size());
    const int nextIdx = ((currentIdx + delta) % n + n) % n;
    workingSettings_.fpsCap = kFpsCapPresets[static_cast<std::size_t>(nextIdx)];
    lastStatus_ = "FPS Cap: " +
                  (workingSettings_.fpsCap <= 0 ? std::string("Uncapped")
                                                : std::to_string(workingSettings_.fpsCap) + " FPS");
    return true;
}

void LiveMenuIntegration::setNativeDesktopResolution(int width, int height) noexcept {
    if (width < 320 || height < 200) return;
    if (workingSettings_.resolutionWidth == 1920 && workingSettings_.resolutionHeight == 1080) {
        workingSettings_.resolutionWidth = width;
        workingSettings_.resolutionHeight = height;
    }
    applySettingsToShell(workingSettings_);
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
    if (settingKey == "toggle_vsync") {
        workingSettings_.vsyncEnabled = !workingSettings_.vsyncEnabled;
        lastStatus_ = std::string("VSync: ") + (workingSettings_.vsyncEnabled ? "ON" : "OFF");
        return true;
    }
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
    disp.mode = s.borderlessFullscreen
                    ? pp::app::DisplayMode::BorderlessFullscreen
                    : pp::app::DisplayMode::Windowed;
    disp.vsync = s.vsyncEnabled;
    if (s.fpsCap > 0) {
        disp.refreshHz = static_cast<int>(s.fpsCap);
    }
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
        if (menu_.lastStatusMessage() != "Saved settings") {
            lastStatus_ = menu_.lastStatusMessage().empty()
                              ? "Failed to save settings"
                              : menu_.lastStatusMessage();
            return false;
        }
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
    const auto res = menu_.flow().transitionTo(ScreenId::TrophyRoom);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    syncRouterToScreen(ScreenId::TrophyRoom);
    lastStatus_ = "Trophy Room";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openDinopedia() {
    const auto res = menu_.flow().transitionTo(ScreenId::Dinopedia);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    syncRouterToScreen(ScreenId::Dinopedia);
    lastStatus_ = "Dinopedia";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::openCredits() {
    const auto res = menu_.flow().transitionTo(ScreenId::Credits);
    if (!res.ok) {
        lastStatus_ = res.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    syncRouterToScreen(ScreenId::Credits);
    lastStatus_ = "Credits";
    syncNavigation();
    return true;
}

bool LiveMenuIntegration::returnToMainMenu() {
    if (menu_.currentScreen() == ScreenId::Loading ||
        menu_.currentScreen() == ScreenId::HuntBriefing) {
        (void)menu_.flow().transitionTo(ScreenId::ContractSelect);
    }
    const auto tr = menu_.flow().transitionTo(ScreenId::MainMenu);
    if (!tr.ok) {
        lastStatus_ = tr.error;
        return false;
    }
    pauseMenuOpen_ = false;
    settingsOpen_ = false;
    settingsReturnToPause_ = false;
    inspectedTrophy_.reset();
    inspectedSpecies_.reset();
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
    cfg.autoSelectWeaponPayloadFromMission = false;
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

std::optional<TrophyRecord> LiveMenuIntegration::buildTrophyRecordFromFieldRuntime(
    const pp::FieldRuntime& runtime,
    std::string_view fallbackMapName) {
    if (!runtime.hasSession()) {
        return std::nullopt;
    }
    const pp::HuntSummary sum = runtime.summary();
    const pp::FieldMissionSnapshot& snap = runtime.missionSnapshot();
    const bool succeeded = (snap.status == pp::MissionStatus::Succeeded) ||
                           (sum.status == pp::MissionStatus::Succeeded);
    if (!succeeded) {
        return std::nullopt;
    }

    auto resolveMap = [&]() -> std::string {
        if (!snap.mapName.empty()) {
            return snap.mapName;
        }
        if (!sum.mapName.empty()) {
            return sum.mapName;
        }
        return std::string(fallbackMapName);
    };
    auto resolveMission = [&]() -> std::string {
        return !snap.missionName.empty() ? snap.missionName : sum.missionName;
    };
    auto clampWeight = [](double raw) -> std::int32_t {
        if (!std::isfinite(raw) || raw <= 0.0) {
            return 0;
        }
        const double floored = std::floor(raw);
        if (floored >= static_cast<double>(std::numeric_limits<std::int32_t>::max())) {
            return std::numeric_limits<std::int32_t>::max();
        }
        return static_cast<std::int32_t>(floored);
    };

    // Prefer a valid (non-violated) credited take, then heaviest recorded target take
    // with a non-empty species tag.
    auto isBetterTake = [](const pp::RecordedTargetTake& candidate,
                           const pp::RecordedTargetTake& current) noexcept -> bool {
        const bool candValid = candidate.violatedObjectiveIndices.empty();
        const bool currValid = current.violatedObjectiveIndices.empty();
        if (candValid != currValid) {
            return candValid;
        }
        const bool candCredited = !candidate.creditedObjectiveIndices.empty();
        const bool currCredited = !current.creditedObjectiveIndices.empty();
        if (candCredited != currCredited) {
            return candCredited;
        }
        return candidate.weight > current.weight;
    };
    const pp::RecordedTargetTake* bestTake = nullptr;
    for (const pp::RecordedTargetTake& take : sum.recordedTakes) {
        if (take.speciesTag.empty()) {
            continue;
        }
        if (bestTake == nullptr || isBetterTake(take, *bestTake)) {
            bestTake = &take;
        }
    }
    if (bestTake != nullptr) {
        TrophyRecord rec{};
        rec.species = bestTake->speciesTag;
        switch (bestTake->sex) {
            case pp::TargetSex::Male:
                rec.sex = "male";
                break;
            case pp::TargetSex::Female:
                rec.sex = "female";
                break;
            case pp::TargetSex::Unknown:
            default:
                rec.sex = "unknown";
                break;
        }
        rec.weight = clampWeight(bestTake->weight);
        rec.mapName = resolveMap();
        rec.missionName = resolveMission();
        return rec;
    }

    if (runtime.session().config().requireClaimAndExtract) return std::nullopt;
    // Fall back to a defeated actor first, otherwise the first incapacitated / non-awake actor.
    const pp::FieldActorSyncState* taken = nullptr;
    for (const pp::FieldActorSyncState& fa : runtime.actors()) {
        if (fa.speciesName.empty()) {
            continue;
        }
        if (fa.vitalStatus == pp::ActorVitalStatus::Defeated) {
            taken = &fa;
            break;
        }
        if (taken == nullptr &&
            (fa.incapacitated || fa.vitalStatus != pp::ActorVitalStatus::Awake)) {
            taken = &fa;
        }
    }
    if (taken == nullptr) {
        return std::nullopt;
    }
    TrophyRecord rec{};
    rec.species = taken->speciesName;
    rec.sex = "unknown";
    rec.weight = clampWeight(snap.totalWeightTaken);
    rec.mapName = resolveMap();
    rec.missionName = resolveMission();
    return rec;
}

LiveMenuStepResult LiveMenuIntegration::completeHuntFromFieldRuntime(
    const pp::FieldRuntime& runtime,
    std::optional<TrophyRecord> trophy,
    bool persistEpisodeMarker,
    std::string_view episodeToken) {
    LiveMenuStepResult out;
    // Hosts may call completeHuntFromFieldRuntime() after MenusSavesGameLoopHook::onAfterStep()
    // already finalized the active hunt into PostHuntSummary in the same frame; treat that
    // second call as an idempotent no-op instead of overwriting status with an error.
    if (menu_.currentScreen() == ScreenId::PostHuntSummary &&
        menu_.flow().lastOutcome().has_value()) {
        out.handled = true;
        out.stateChanged = false;
        out.message = lastStatus_;
        return out;
    }
    const pp::HuntSummary sum = runtime.summary();
    const bool succeeded = (runtime.missionStatus() == pp::MissionStatus::Succeeded) ||
                           (sum.status == pp::MissionStatus::Succeeded);

    const auto contract = menu_.flow().selectedContract();
    if (!trophy.has_value() && succeeded) {
        const std::string_view fallbackMap = contract.has_value()
            ? std::string_view(contract->mapName)
            : std::string_view{};
        trophy = buildTrophyRecordFromFieldRuntime(runtime, fallbackMap);
    }

    PostHuntOutcome outcome;
    outcome.succeeded = succeeded;
    if (contract.has_value()) {
        outcome.missionObjectName = contract->objectName;
    }
    if (succeeded) {
        if (sum.earnedReward > 0) {
            outcome.prizeMoney = (sum.earnedReward > static_cast<std::int64_t>(
                                                          std::numeric_limits<std::int32_t>::max()))
                ? std::numeric_limits<std::int32_t>::max()
                : static_cast<std::int32_t>(sum.earnedReward);
        } else if (contract.has_value()) {
            outcome.prizeMoney = contract->rewardCredits;
        }
    }
    outcome.elapsedSeconds = static_cast<std::int32_t>(
        sum.elapsedSeconds > 0.0 ? std::max(1.0, sum.elapsedSeconds) : 0.0);
    std::int32_t scoredLbs = 0;
    if (std::isfinite(sum.totalWeightTaken) && sum.totalWeightTaken > 0.0) {
        scoredLbs = static_cast<std::int32_t>(std::lround(sum.totalWeightTaken));
    }
    if (scoredLbs <= 0 && trophy.has_value() && trophy->weight > 0) {
        scoredLbs = trophy->weight;
    }
    outcome.scoredWeight = scoredLbs;
    outcome.trophy = std::move(trophy);
    outcome.hunterDied = !succeeded &&
                         runtime.missionFailureReason() == pp::MissionFailureReason::HunterDowned;
    outcome.weaponUsedId = std::string(weaponUsedInHunt_);

    const auto tr = menu_.completeHuntAndSave(std::move(outcome), persistEpisodeMarker, episodeToken);
    out.handled = tr.ok;
    out.stateChanged = tr.ok;
    out.message = tr.ok ? menu_.lastStatusMessage() : tr.error;
    lastStatus_ = out.message;

    if (tr.ok) {
        pauseMenuOpen_ = false;
        settingsOpen_ = false;
        settingsReturnToPause_ = false;
        if (shell_->router().state() == pp::app::AppState::PauseMenu) {
            shell_->router().resume();
        }
        if (shell_->router().state() == pp::app::AppState::LiveHunt ||
            shell_->router().state() == pp::app::AppState::PauseMenu) {
            shell_->router().completeHunt(sum);
        }
        syncNavigation();
    }
    return out;
}

LiveMenuStepResult LiveMenuIntegration::activateItem(std::string_view itemId) {
    struct PersistSettingsOnExit {
        LiveMenuIntegration* self;
        bool active;
        ~PersistSettingsOnExit() {
            if (!active) return;
            // Graphics/options changes apply live and persist immediately to config.cfg.
            self->applySettingsToShell(self->workingSettings_);
            try {
                self->menu_.saveSettings(self->workingSettings_);
            } catch (...) {
            }
        }
    } persistGuard{this, settingsOpen_ && itemId != "back" && itemId != "cancel" &&
                              itemId != "apply_settings" && itemId != "apply"};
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
        if (itemId == "display_mode") {
            out.handled = cycleDisplayMode(1);
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "resolution") {
            out.handled = cycleResolution(1);
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "fps_cap") {
            out.handled = cycleFpsCap(1);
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
        if (itemId == "fog_mode") {
            workingSettings_.fogMode = (workingSettings_.fogMode + 1) % 3;
            lastStatus_ = buildSettingsRowText("fog_mode");
            out.handled = true;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "msaa_mode" || itemId == "aniso_mode" || itemId == "draw_distance" ||
            itemId == "shadow_mode" || itemId == "toggle_reflections") {
            if (itemId == "msaa_mode") workingSettings_.msaaSamples = pp::modern::cycleMsaa(workingSettings_.msaaSamples, 1);
            else if (itemId == "aniso_mode") workingSettings_.anisoLevel = pp::modern::cycleAniso(workingSettings_.anisoLevel, 1);
            else if (itemId == "draw_distance") workingSettings_.drawDistance = pp::modern::cycleDrawDistance(workingSettings_.drawDistance, 1);
            else if (itemId == "shadow_mode") workingSettings_.shadowMode = pp::modern::cycleShadows(workingSettings_.shadowMode, 1);
            else workingSettings_.reflectionsEnabled = !workingSettings_.reflectionsEnabled;
            lastStatus_ = buildSettingsRowText(itemId);
            out.handled = true;
            out.message = lastStatus_;
            return out;
        }
        if (itemId == "toggle_menucrt") {
            workingSettings_.menuCrtFilterEnabled = !workingSettings_.menuCrtFilterEnabled;
            lastStatus_ = buildSettingsRowText("toggle_menucrt");
            out.handled = true;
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
    if (screen == ScreenId::LoadoutStore &&
        (itemId == "tab_weapons" || itemId == "tab_equipment")) {
        const LoadoutTab nextTab =
            (itemId == "tab_weapons") ? LoadoutTab::Weapons : LoadoutTab::Equipment;
        const bool changed = (loadoutTab_ != nextTab);
        loadoutTab_ = nextTab;
        syncNavigation(false);
        lastStatus_ = (nextTab == LoadoutTab::Weapons) ? "Weapons" : "Equipment";
        out.handled = true;
        out.stateChanged = changed;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::ContractSelect &&
        (itemId == "next" || itemId == "briefing" ||
         itemId == "loadout" || itemId == "select_contract")) {
        // Strict original flow: Select Episode/Mission -> Select Guns & Equipment (never Mission Briefing).
        out.handled = openLoadoutStore();
        out.stateChanged = out.handled;
        out.message = lastStatus_;
        return out;
    }
    if (screen == ScreenId::LoadoutStore &&
        (itemId == "hunt" || itemId == "briefing" ||
         itemId == "launch_hunt" || itemId == "start_hunt")) {
        // screens.scr:chooseequipment HUNT launches the hunt directly without entering Mission Briefing.
        out.handled = beginHuntLoad();
        out.stateChanged = out.handled;
        out.launchedHunt = out.handled;
        out.message = lastStatus_;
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
            if (selectContract(itemId)) {
                (void)openLoadoutStore();
                out.handled = true;
                out.stateChanged = true;
            }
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
                            // LoadoutStore displays all Ep1-Ep4 weapons & equipment with an active BUY
                            // button (matching Select Mission's non-episode-gated selection), so allow
                            // purchasing any displayed store item when the hunter has enough credits.
                            return menu_.purchaseItemAndSave(kind, item.id, true, false);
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
                    out.handled = true;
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
    const SettingsSnapshot settingsBefore = workingSettings_;
    LiveMenuStepResult out = handleInputImpl(ev, viewportW, viewportH);
    // Any Graphics/options change (row clicks, slider clicks/drags, arrow keys) applies live and persists.
    if (settingsBefore != workingSettings_) {
        applySettingsToShell(workingSettings_);
        try {
            menu_.saveSettings(workingSettings_);
        } catch (...) {
        }
    }
    return out;
}

LiveMenuStepResult LiveMenuIntegration::handleInputImpl(const LiveMenuInputEvent& ev,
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

    // Modern graphics rows: Left/Right step backwards/forwards through the choices.
    if (settingsOpen_) {
        const auto* selModern = nav_.selectedItem();
        if (selModern != nullptr && (ev.moveLeft || ev.moveRight) &&
            (selModern->id == "msaa_mode" || selModern->id == "aniso_mode" ||
             selModern->id == "draw_distance" || selModern->id == "shadow_mode" ||
             selModern->id == "toggle_reflections" || selModern->id == "fog_mode")) {
            const int dir = ev.moveRight ? 1 : -1;
            const std::string id = selModern->id;
            if (id == "msaa_mode") workingSettings_.msaaSamples = pp::modern::cycleMsaa(workingSettings_.msaaSamples, dir);
            else if (id == "aniso_mode") workingSettings_.anisoLevel = pp::modern::cycleAniso(workingSettings_.anisoLevel, dir);
            else if (id == "draw_distance") workingSettings_.drawDistance = pp::modern::cycleDrawDistance(workingSettings_.drawDistance, dir);
            else if (id == "shadow_mode") workingSettings_.shadowMode = pp::modern::cycleShadows(workingSettings_.shadowMode, dir);
            else if (id == "toggle_reflections") workingSettings_.reflectionsEnabled = !workingSettings_.reflectionsEnabled;
            else workingSettings_.fogMode = (workingSettings_.fogMode + (dir > 0 ? 1 : 2)) % 3;
            lastStatus_ = buildSettingsRowText(id);
            out.handled = true;
            out.stateChanged = true;
            out.message = lastStatus_;
            return out;
        }
    }

    // Allow keyboard and controller Left/Right to switch LoadoutStore tabs.
    if (!settingsOpen_ && !pauseMenuOpen_ && menu_.currentScreen() == ScreenId::LoadoutStore) {
        if (ev.moveLeft && !ev.moveRight && loadoutTab_ != LoadoutTab::Weapons) {
            return activateItem("tab_weapons");
        }
        if (ev.moveRight && !ev.moveLeft && loadoutTab_ != LoadoutTab::Equipment) {
            return activateItem("tab_equipment");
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
        if (ev.mouseClick && hit != nullptr && hit->enabled &&
            (hit->itemId == "tab_weapons" || hit->itemId == "tab_equipment")) {
            return activateItem(hit->itemId);
        }
        if (ev.mouseClick && settingsOpen_ && hit != nullptr &&
            hit->itemId.rfind("settings_tab_", 0) == 0) {
            if (hit->itemId == "settings_tab_graphics") setSettingsTab(SettingsTab::Graphics);
            else if (hit->itemId == "settings_tab_audio") setSettingsTab(SettingsTab::Audio);
            else if (hit->itemId == "settings_tab_controls") setSettingsTab(SettingsTab::Controls);
            else if (hit->itemId == "settings_tab_keys") setSettingsTab(SettingsTab::Keys);
            out.handled = true;
            out.stateChanged = true;
            return out;
        }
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
        if (menu_.currentScreen() == ScreenId::TrophyRoom) {
            inspectedTrophy_.reset();
        } else if (menu_.currentScreen() == ScreenId::Dinopedia) {
            inspectedSpecies_.reset();
        }
        if (const auto* item = nav_.selectedItem()) {
            out.message = item->label;
        }
    }
    return out;
}

LiveMenuStepResult LiveMenuIntegration::activateSettingsVisibleRow(int visibleRow, float sliderNormalized) {
    LiveMenuStepResult out{};
    if (!settingsOpen_ || visibleRow < 0) {
        return out;
    }
    const auto& items = nav_.items();
    int row = 0;
    for (std::size_t i = 0u; i < items.size(); ++i) {
        const auto& item = items[i];
        if (!item.enabled) continue;
        if (item.id == "apply_settings" || item.id == "apply" ||
            item.id == "save_settings" || item.id == "back" || item.id == "cancel") {
            continue;
        }
        if (row == visibleRow) {
            nav_.selectIndex(static_cast<int>(i));
            hoveredIndex_ = static_cast<int>(i);
            if (sliderNormalized >= 0.0f && sliderNormalized <= 1.0f) {
                const float t = clampFloat(sliderNormalized, 0.0f, 1.0f);
                if (item.id == "fov_slider") {
                    workingSettings_.fov =
                        clampInt(static_cast<int>(std::lround(60.0f + t * 60.0f)), 60, 120);
                    out.handled = true;
                    out.stateChanged = true;
                    out.activatedId = item.id;
                    out.message = "FOV: " + std::to_string(workingSettings_.fov);
                    lastStatus_ = out.message;
                    return out;
                }
                if (item.id == "volume_slider") {
                    workingSettings_.masterVolume =
                        clampInt(static_cast<int>(std::lround(t * 100.0f)), 0, 100);
                    out.handled = true;
                    out.stateChanged = true;
                    out.activatedId = item.id;
                    out.message = "Master Volume: " +
                                  std::to_string(workingSettings_.masterVolume) + "%";
                    lastStatus_ = out.message;
                    return out;
                }
                if (item.id == "sensitivity_slider") {
                    workingSettings_.mouseSensitivity =
                        clampInt(static_cast<int>(std::lround(20.0f + t * 280.0f)), 20, 300);
                    out.handled = true;
                    out.stateChanged = true;
                    out.activatedId = item.id;
                    out.message = "Mouse Sensitivity: " +
                                  std::to_string(workingSettings_.mouseSensitivity) + "%";
                    lastStatus_ = out.message;
                    return out;
                }
            }
            return activateItem(item.id);
        }
        ++row;
    }
    return out;
}

std::string LiveMenuIntegration::buildSettingsRowText(std::string_view id) const {
    if (id == "display_mode") {
        return std::string("Display Mode: ") +
               (workingSettings_.borderlessFullscreen ? "Borderless Fullscreen" : "Windowed");
    }
    if (id == "resolution") {
        return "Resolution: " + std::to_string(workingSettings_.resolutionWidth) + "x" +
               std::to_string(workingSettings_.resolutionHeight) +
               resolutionAspectTag(workingSettings_.resolutionWidth, workingSettings_.resolutionHeight);
    }
    if (id == "toggle_vsync") {
        return std::string("VSync: ") + (workingSettings_.vsyncEnabled ? "ON" : "OFF");
    }
    if (id == "fps_cap") {
        return std::string("FPS Cap: ") +
               (workingSettings_.fpsCap <= 0 ? std::string("Uncapped")
                                             : std::to_string(workingSettings_.fpsCap) + " FPS");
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
    if (id == "fog_mode") {
        const char* label = workingSettings_.fogMode == 2 ? "Off" : (workingSettings_.fogMode == 1 ? "Reduced" : "Original");
        return std::string("Fog: ") + label;
    }
    if (id == "toggle_menucrt") return std::string("Menu CRT Filter: ") + (workingSettings_.menuCrtFilterEnabled ? "ON" : "OFF");
    if (id == "msaa_mode") return std::string("Anti-Aliasing (MSAA): ") + pp::modern::msaaLabel(workingSettings_.msaaSamples);
    if (id == "aniso_mode") return std::string("Anisotropic Filtering: ") + pp::modern::anisoLabel(workingSettings_.anisoLevel);
    if (id == "draw_distance") return std::string("Draw Distance: ") + pp::modern::drawDistanceLabel(workingSettings_.drawDistance);
    if (id == "shadow_mode") return std::string("Dynamic Shadows: ") + pp::modern::shadowsLabel(workingSettings_.shadowMode);
    if (id == "toggle_reflections") return std::string("Reflections (Water & Gun): ") + (workingSettings_.reflectionsEnabled ? "ON" : "OFF");
    if (id == "apply_settings") return "Apply Settings";
    if (id == "back") return "Back";
    return std::string(id);
}

std::string LiveMenuIntegration::buildSettingsRowTooltip(std::string_view id) const {
    if (id == "display_mode") {
        return workingSettings_.borderlessFullscreen
            ? "Borderless Fullscreen (fills monitor without borders)."
            : "Windowed mode at selected resolution.";
    }
    if (id == "resolution") return "Cycle 16:9 and 21:9 ultrawide display resolution presets (Left/Right or click).";
    if (id == "toggle_vsync") {
        return workingSettings_.vsyncEnabled ? "VSync enabled." : "VSync disabled.";
    }
    if (id == "fps_cap") return "Cycle frame rate limit (Uncapped, 60, 120, 144, 165, 240 FPS).";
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

namespace {

UiRect rect640(const ScreenTransform640& t, float x, float y, float w, float h) noexcept {
    return {t.toScreenX(x), t.toScreenY(y), t.toScreenW(w), t.toScreenH(h)};
}

void pushAuthImage(UiDrawList& dl,
                   const ScreenTransform640& t,
                   float x, float y, float w, float h,
                   std::string_view assetKey,
                   std::string_view itemId = {},
                   int itemIndex = -1) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::ImageQuad;
    p.rect = rect640(t, x, y, w, h);
    p.color = UiColor{255, 255, 255, 255};
    p.assetKey = std::string(assetKey);
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

void pushAuthImageCropped(UiDrawList& dl,
                          const ScreenTransform640& t,
                          float x, float y, float w, float h,
                          float u1, float v1,
                          std::string_view assetKey,
                          std::string_view itemId = {}) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::ImageQuad;
    p.rect = rect640(t, x, y, w, h);
    p.color = UiColor{255, 255, 255, 255};
    p.u0 = 0.0f;
    p.v0 = 0.0f;
    p.u1 = u1;
    p.v1 = v1;
    p.assetKey = std::string(assetKey);
    p.itemId = std::string(itemId);
    dl.primitives.push_back(std::move(p));
}

void pushAuthText(UiDrawList& dl,
                  const ScreenTransform640& t,
                  float x, float y, float w, float h,
                  std::string_view text,
                  std::string_view fontAlias,
                  UiColor color = UiColor{255, 255, 255, 255},
                  bool centerHoriz = false,
                  bool centerVert = false,
                  std::string_view itemId = {},
                  int itemIndex = -1,
                  float fallbackFontSize = 14.0f) {
    UiDrawPrimitive p;
    p.kind = UiPrimitiveKind::Text;
    p.rect = rect640(t, x, y, w, h);
    p.color = color;
    p.text = std::string(text);
    p.fontAlias = std::string(fontAlias);
    p.fontSize = fallbackFontSize * t.scale;
    p.centerHoriz = centerHoriz;
    p.centerVert = centerVert;
    p.itemId = std::string(itemId);
    p.itemIndex = itemIndex;
    dl.primitives.push_back(std::move(p));
}

// screens.scr:BasicTextButton ("dialogs:button_bg_lo/over/down" 78x21 + "font:f_info_14")
void pushAuthTextButton(UiDrawList& dl,
                        const ScreenTransform640& t,
                        float x, float y, float w, float h,
                        std::string_view label,
                        std::string_view itemId,
                        int itemIndex,
                        bool focused,
                        bool hovered,
                        bool enabled) {
    const std::string_view tex = !enabled
        ? "dialogs:button_bg_lo"
        : (focused ? "dialogs:button_bg_down"
                   : (hovered ? "dialogs:button_bg_over" : "dialogs:button_bg_lo"));
    pushAuthImage(dl, t, x, y, w, h, tex, itemId, itemIndex);
    const UiColor txtColor = enabled
        ? (focused || hovered ? UiColor{255, 240, 175, 255} : UiColor{236, 236, 224, 255})
        : UiColor{150, 150, 145, 255};
    pushAuthText(dl, t, x + 2.0f, y, w - 4.0f, h, label, "font:f_info_14",
                 txtColor, true, true, itemId, itemIndex, 13.0f);
    pushHitRegion(dl, rect640(t, x, y, w, h), itemId, itemIndex, enabled);
}

std::string_view compactBottomRailLabel(std::string_view actionId,
                                        std::string_view fullLabel) noexcept {
    if (actionId == "sort_slot") return "Slot";
    if (actionId == "sort_weight") return "Weight";
    if (actionId == "sort_species") return "Species";
    if (actionId == "clear_filter") return "Clear";
    return fullLabel;
}

void emitAuthBottomRail(UiDrawList& dl,
                        const ScreenTransform640& t,
                        const std::vector<ScreenAction>& actions,
                        int startNavIdx,
                        int selectedIndex,
                        int hoveredIndex,
                        float y = 425.0f,
                        float h = 21.0f) {
    if (actions.empty()) {
        return;
    }
    const float railLeft = 33.0f;
    const float railWidth = 572.0f;
    const std::size_t n = actions.size();
    const float gap = (n > 6u) ? 4.0f : 8.0f;
    const float totalGap = gap * static_cast<float>(n > 1u ? n - 1u : 0u);
    const float availWidth = std::max(1.0f, railWidth - totalGap);

    std::vector<std::string_view> labels;
    std::vector<float> widths;
    labels.reserve(n);
    widths.reserve(n);
    float totalDesired = 0.0f;
    for (const auto& a : actions) {
        const std::string_view label = compactBottomRailLabel(a.id, a.label);
        labels.push_back(label);
        const float desired =
            std::max(54.0f, std::min(148.0f, static_cast<float>(label.size()) * 7.2f + 16.0f));
        widths.push_back(desired);
        totalDesired += desired;
    }
    if (totalDesired > availWidth && totalDesired > 0.0f) {
        const float scale = availWidth / totalDesired;
        for (float& w : widths) {
            w = std::max(40.0f, w * scale);
        }
    }

    float bx = railLeft;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& a = actions[i];
        const int navIdx = startNavIdx + static_cast<int>(i);
        const bool focused = (selectedIndex == navIdx);
        const bool hovered = (hoveredIndex == navIdx);
        pushAuthTextButton(dl, t, bx, y, widths[i], h, labels[i], a.id, navIdx, focused, hovered, a.enabled);
        if (focused && !a.tooltip.empty()) {
            dl.activeTooltip = a.tooltip;
        }
        bx += widths[i] + gap;
    }
}

// screens.scr:group(xc - 320, yc - 240, xc + 320, yc + 240)
//   img("main_menu:pp_background", 0, 0)
//   img("main_menu:pp_screen_01", 33, 106)
//   img(bodyAsset, 33, bodyY)
//   img("main_menu:pp_screen_03", 33, 448)
void emitAuthShell640(UiDrawList& dl,
                      const ScreenTransform640& t,
                      std::string_view bodyAsset,
                      std::string_view headerTitle,
                      float bodyY = 152.0f,
                      float bodyH = 296.0f) {
    // Letterbox/pillarbox matte outside the centered 640x480 screen.
    pushRect(dl, {0.0f, 0.0f, dl.viewportW, dl.viewportH},
             UiColor{0, 0, 0, 255}, UiColor{0, 0, 0, 255},
             false, false, false, false, "letterbox_bg");
    pushAuthImage(dl, t, 0.0f, 0.0f, 640.0f, 480.0f, "main_menu:pp_background", "backdrop");
    pushAuthImage(dl, t, 33.0f, 106.0f, 572.0f, 47.0f, "main_menu:pp_screen_01", "screen_top");
    pushAuthImage(dl, t, 33.0f, bodyY, 572.0f, bodyH, bodyAsset, "screen_body");
    pushAuthImage(dl, t, 33.0f, 448.0f, 572.0f, 9.0f, "main_menu:pp_screen_03", "screen_bottom");

    if (!headerTitle.empty()) {
        pushAuthText(dl, t, 40.0f, 110.0f, 560.0f, 38.0f,
                     headerTitle, "font:f_25",
                     UiColor{235, 225, 190, 255}, true, true, "header_title", -1, 22.0f);
    }
    if (!dl.creditsBadge.empty()) {
        pushAuthText(dl, t, 420.0f, 155.0f, 178.0f, 18.0f,
                     dl.creditsBadge, "font:f_info_14",
                     UiColor{245, 232, 160, 255}, true, true, "credits_badge", -1, 12.0f);
    }
}

std::string mainMenuButtonTexture(std::string_view actionId,
                                  bool focused,
                                  bool hovered,
                                  float& outX,
                                  float& outY) {
    // Exact screens.scr:main coordinates (all 263x32).
    std::string_view stem;
    if (actionId == "hunt" || actionId == "contracts" || actionId == "choose_mission") {
        stem = "main_menu:hunt_";
        outX = 189.0f;
        outY = 190.0f;
    } else if (actionId == "profiles" || actionId == "new_hunter" || actionId == "create_hunter") {
        stem = "main_menu:newhunter_";
        outX = 181.0f;
        outY = 235.0f;
    } else if (actionId == "trophy_room") {
        stem = "main_menu:trophy_room_";
        outX = 189.0f;
        outY = 280.0f;
    } else if (actionId == "settings" || actionId == "options") {
        stem = "main_menu:options_";
        outX = 189.0f;
        outY = 325.0f;
    } else if (actionId == "quit" || actionId == "exit") {
        stem = "main_menu:quit_";
        outX = 189.0f;
        outY = 370.0f;
    } else {
        return {};
    }
    std::string key(stem);
    key += focused ? "down" : (hovered ? "over" : "up");
    return key;
}

} // namespace

void LiveMenuIntegration::emitChrome(UiDrawList& dl,
                                     std::string_view headerTitle,
                                     std::string_view backgroundAssetKey) const {
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    const std::string_view bodyAsset = backgroundAssetKey.empty()
        ? std::string_view("main_menu:pp_screen_02")
        : backgroundAssetKey;
    emitAuthShell640(dl, t, bodyAsset, headerTitle);
}

void LiveMenuIntegration::emitMainMenuPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:main layout
    emitAuthShell640(dl, t, "main_menu:pp_screen_02", "Welcome To Primal Prey", 152.0f, 296.0f);

    float extraX = 33.0f;
    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        float bx = 0.0f;
        float by = 0.0f;
        const std::string tex = mainMenuButtonTexture(a.id, focused, hovered, bx, by);
        if (!tex.empty()) {
            pushAuthImage(dl, t, bx, by, 263.0f, 32.0f, tex, a.id, idx);
            if (!a.enabled) {
                auto& img = dl.primitives.back();
                img.color = UiColor{135, 135, 135, 220};
                img.disabled = true;
            }
            pushHitRegion(dl, rect640(t, bx, by, 263.0f, 32.0f), a.id, idx, a.enabled);
        } else {
            // Secondary actions (e.g. Dinopedia, Credits, Loadout) placed along the bottom rail
            // using authentic dialogs:button_bg_* art.
            const float btnW = std::max(78.0f, std::min(148.0f,
                static_cast<float>(a.label.size()) * 7.2f + 16.0f));
            const float ey = 425.0f;
            pushAuthTextButton(dl, t, extraX, ey, btnW, 21.0f, a.label, a.id, idx, focused, hovered, a.enabled);
            extraX += btnW + 8.0f;
        }
        if (focused && !a.tooltip.empty()) {
            dl.activeTooltip = a.tooltip;
        }
    }
}

void LiveMenuIntegration::emitProfileSelectPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:createhunter layout
    emitAuthShell640(dl, t, "create_hunter:pp_02_newhunter", vm.title, 152.0f, 296.0f);

    const std::size_t maxRows = 8u;
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t slot = i - win.first;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const float ry = 180.0f + static_cast<float>(slot) * 30.0f;
        if (focused || hovered || row.selected) {
            pushAuthImage(dl, t, 33.0f, ry, 212.0f, 28.0f,
                          "create_hunter:selected_hunter", row.id, navIdx);
        }
        pushAuthText(dl, t, 46.0f, ry + 2.0f, 360.0f, 22.0f,
                     row.title, "font:f_info_14",
                     (focused || row.selected) ? UiColor{255, 240, 175, 255}
                                               : UiColor{230, 230, 220, 255},
                     false, true, row.id, navIdx, 13.0f);
        pushHitRegion(dl, rect640(t, 33.0f, ry, 400.0f, 28.0f), row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (vm.rows.empty()) {
        pushAuthText(dl, t, 48.0f, 210.0f, 360.0f, 40.0f,
                     "No hunter profiles yet.", "font:f_12",
                     UiColor{220, 220, 210, 255}, false, true, "profiles_empty_hint", -1, 12.0f);
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float extraX = 119.0f;
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        if (a.id == "back" || a.id == "main_menu") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", a.id, navIdx, focused, hovered, a.enabled);
        } else if (a.id == "ok" || a.id == "continue" || a.id == "select_hunter") {
            pushAuthTextButton(dl, t, 527.0f, 425.0f, 78.0f, 21.0f, "OK", a.id, navIdx, focused, hovered, a.enabled);
        } else if (a.id == "delete" || a.id == "delete_hunter" || a.id == "confirm_delete") {
            const std::string_view tex = focused ? "create_hunter:delete_hunter_down"
                : (hovered ? "create_hunter:delete_hunter_over" : "create_hunter:delete_hunter_up");
            pushAuthImage(dl, t, 453.0f, 396.0f, 138.0f, 21.0f, tex, a.id, navIdx);
            pushAuthText(dl, t, 455.0f, 396.0f, 134.0f, 21.0f, a.label, "font:f_12",
                         UiColor{240, 232, 220, 255}, true, true, a.id, navIdx, 11.0f);
            pushHitRegion(dl, rect640(t, 453.0f, 396.0f, 138.0f, 21.0f), a.id, navIdx, a.enabled);
        } else {
            const float btnW = (a.id == "create" || a.id == "cancel_delete") ? 132.0f : 116.0f;
            pushAuthTextButton(dl, t, extraX, 425.0f, btnW, 21.0f, a.label, a.id, navIdx, focused, hovered, a.enabled);
            extraX += btnW + 8.0f;
        }
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitContractSelectPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:choosemission layout
    emitAuthShell640(dl, t, "choose_mission:mission_bg", vm.title, 152.0f, 294.0f);

    // Episode tabs e1..e4 per screens.scr:choosemission (112, 132, 151, 172 at y=154).
    const int activeEp = clampInt(selectedEpisodeTab_, 1, 4);
    static constexpr float kEpX[4] = {112.0f, 132.0f, 151.0f, 172.0f};
    static constexpr std::string_view kEpTex[4] = {
        "choose_mission:e1", "choose_mission:e2", "choose_mission:e3", "choose_mission:e4"
    };
    pushAuthImage(dl, t, 33.0f, 154.0f, 79.0f, 19.0f, "choose_mission:episode_hi", "episode_label");
    pushAuthImage(dl, t, kEpX[activeEp - 1], 154.0f, 22.0f, 21.0f, kEpTex[activeEp - 1], "episode_active");

    // Filter vm.rows to the active episode's 6 story missions + Random Hunt + Trophy Hunt
    // so Episode 1..4 tabs display and select that episode's missions instead of Episode 1.
    std::vector<std::size_t> epRowIndices;
    epRowIndices.reserve(8u);
    std::optional<std::size_t> randomRowIdx;
    std::optional<std::size_t> trophyRowIdx;
    const auto& cat = catalog_;
    for (std::size_t i = 0; i < vm.rows.size(); ++i) {
        const ContractEntry* ce = cat.findContract(vm.rows[i].id);
        if (!ce) continue;
        // Mission18/28/38/48 inherit RandomMission in Missions.sss (both isRandom and isTrophyHunt are true).
        // Check isTrophyHunt BEFORE isRandom, and prefer the active episode's Trophy/Random mission.
        if (ce->isTrophyHunt) {
            if (ce->requiredBaseEpisode == activeEp || !trophyRowIdx.has_value()) {
                trophyRowIdx = i;
            }
        } else if (ce->isRandom) {
            if (ce->requiredBaseEpisode == activeEp || !randomRowIdx.has_value()) {
                randomRowIdx = i;
            }
        } else if (ce->requiredBaseEpisode == activeEp) {
            if (epRowIndices.size() < 6u) epRowIndices.push_back(i);
        }
    }
    if (randomRowIdx.has_value()) epRowIndices.push_back(*randomRowIdx);
    if (trophyRowIdx.has_value()) epRowIndices.push_back(*trophyRowIdx);
    if (epRowIndices.empty()) {
        const RowWindow fallbackWin = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), 8u);
        for (std::size_t i = fallbackWin.first; i < fallbackWin.first + fallbackWin.count; ++i) {
            epRowIndices.push_back(i);
        }
    }

    const std::size_t maxRows = 8u;
    const std::size_t emitCount = std::min(epRowIndices.size(), maxRows);

    const ScreenRow* focusedPreview = nullptr;
    const ScreenRow* selectedPreview = nullptr;
    for (std::size_t slot = 0; slot < emitCount; ++slot) {
        const std::size_t i = epRowIndices[slot];
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const float ry = 180.0f + static_cast<float>(slot) * 30.0f;

        if (focused || hovered || row.selected) {
            pushAuthImage(dl, t, 39.0f, ry, 154.0f, 28.0f,
                          "choose_mission:mission_select", row.id, navIdx);
        }
        if (focused || hovered) {
            focusedPreview = &row;
        }
        if (row.selected) {
            selectedPreview = &row;
        }
        pushAuthText(dl, t, 46.0f, ry + 3.0f, row.starAssetKey.empty() ? 138.0f : 128.0f, 22.0f,
                     row.title, "font:f_12",
                     row.locked ? UiColor{150, 145, 140, 255}
                                : (focused || row.selected ? UiColor{255, 240, 175, 255}
                                                           : UiColor{232, 232, 220, 255}),
                     false, true, row.id, navIdx, 11.0f);
        if (!dl.primitives.empty()) {
            dl.primitives.back().selected = row.selected;
            dl.primitives.back().focused = focused;
            dl.primitives.back().hovered = hovered;
        }
        if (!row.starAssetKey.empty()) {
            pushAuthImage(dl, t, 178.0f, ry + 6.0f, 16.0f, 16.0f, row.starAssetKey, row.id, navIdx);
        }
        pushHitRegion(dl, rect640(t, 39.0f, ry, 154.0f, 28.0f), row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    const ScreenRow* previewRow = focusedPreview ? focusedPreview
                                                 : (selectedPreview ? selectedPreview : nullptr);
    if (!previewRow && !epRowIndices.empty()) {
        previewRow = &vm.rows[epRowIndices.front()];
    }
    if (previewRow) {
        // Authentic mission preview frame (155x104 JPG from choose_mission\mission_previews\)
        if (!previewRow->previewAssetKey.empty()) {
            pushAuthImage(dl, t, 235.0f, 190.0f, 155.0f, 104.0f,
                          previewRow->previewAssetKey, "mission_preview");
        }
        pushAuthText(dl, t, 235.0f, 300.0f, 360.0f, 20.0f,
                     previewRow->title, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "mission_preview_title", -1, 13.0f);
        const std::string subLine = !previewRow->subtitle.empty()
            ? ("Zone: " + previewRow->subtitle)
            : std::string("Zone: Cretaceous");
        pushAuthText(dl, t, 235.0f, 322.0f, 360.0f, 16.0f,
                     subLine, "font:f_12",
                     UiColor{225, 225, 215, 255}, false, true, "mission_preview_sub", -1, 11.0f);
        if (!previewRow->value.empty()) {
            pushAuthText(dl, t, 235.0f, 340.0f, 360.0f, 16.0f,
                         "Reward: " + previewRow->value, "font:f_12",
                         UiColor{195, 230, 170, 255}, false, true, "mission_preview_val", -1, 11.0f);
        }
        std::string objText;
        for (const auto& c : catalog_.contracts) {
            if (pp::detail::hunt::iequalsAscii(c.objectName, previewRow->id)) {
                if (!c.description.empty()) {
                    objText = c.description;
                }
                break;
            }
        }
        if (objText.empty() && !previewRow->tooltip.empty()) {
            objText = previewRow->tooltip;
        }
        if (!objText.empty()) {
            const auto wrapped = wrapTextToWidth(objText, 355.0f, 8.0f);
            float oy = 360.0f;
            for (std::size_t li = 0; li < wrapped.size() && li < 3u; ++li) {
                pushAuthText(dl, t, 235.0f, oy, 360.0f, 14.0f,
                             wrapped[li], "font:f_11",
                             UiColor{220, 225, 210, 255}, false, true, "mission_preview_desc", -1, 10.0f);
                oy += 13.0f;
            }
        }
        pushAuthText(dl, t, 235.0f, 404.0f, 360.0f, 14.0f,
                     "Click to choose a mission.", "font:f_11",
                     UiColor{190, 215, 165, 255}, false, true, "mission_click_hint", -1, 10.0f);
    } else {
        pushAuthText(dl, t, 235.0f, 210.0f, 340.0f, 24.0f,
                     "No contracts available.", "font:f_12",
                     UiColor{225, 225, 215, 255}, false, true, "contracts_empty_hint", -1, 12.0f);
    }

    int navIdx = static_cast<int>(vm.rows.size());
    float extraX = 120.0f;
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        if (a.id == "back" || a.id == "main_menu") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", a.id, navIdx, focused, hovered, a.enabled);
        } else if (a.id == "next" || a.id == "briefing" || a.id == "select_contract") {
            pushAuthTextButton(dl, t, 527.0f, 425.0f, 78.0f, 21.0f, "NEXT", a.id, navIdx, focused, hovered, a.enabled);
        } else {
            const float btnW = (a.id == "loadout") ? 138.0f
                : ((a.id == "trophy_room") ? 116.0f : 96.0f);
            pushAuthTextButton(dl, t, extraX, 425.0f, btnW, 21.0f, a.label, a.id, navIdx, focused, hovered, a.enabled);
            extraX += btnW + 8.0f;
        }
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitLoadoutStorePrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:chooseequipment layout
    emitAuthShell640(dl, t, "choose_equipment:pp_02_choose_bg",
                     (loadoutTab_ == LoadoutTab::Weapons) ? vm.title : std::string("Choose Equipment"),
                     152.0f, 294.0f);

    // Weapon / Items tab headers per screens.scr:chooseequipment (38, 154) and (105, 154).
    const bool weaponsActive = (loadoutTab_ == LoadoutTab::Weapons);
    pushAuthImage(dl, t, 38.0f, 154.0f, 67.0f, 21.0f, "choose_equipment:wep_weap_hi", "tab_weapons");
    if (!weaponsActive && !dl.primitives.empty()) {
        dl.primitives.back().color = UiColor{155, 155, 155, 145};
    }
    pushAuthImage(dl, t, 105.0f, 154.0f, 99.0f, 21.0f, "choose_equipment:wep_equip_hi", "tab_equipment");
    if (weaponsActive && !dl.primitives.empty()) {
        dl.primitives.back().color = UiColor{155, 155, 155, 145};
    }
    pushAuthText(dl, t, 38.0f, 155.0f, 67.0f, 19.0f, "WEAPONS", "font:f_11",
                 weaponsActive ? UiColor{255, 245, 185, 255} : UiColor{175, 185, 170, 255},
                 true, true, "tab_weapons", -1, 10.0f);
    pushHitRegion(dl, rect640(t, 38.0f, 154.0f, 67.0f, 21.0f), "tab_weapons", -1, true);
    pushAuthText(dl, t, 105.0f, 155.0f, 99.0f, 19.0f, "EQUIPMENT", "font:f_11",
                 !weaponsActive ? UiColor{255, 245, 185, 255} : UiColor{175, 185, 170, 255},
                 true, true, "tab_equipment", -1, 10.0f);
    pushHitRegion(dl, rect640(t, 105.0f, 154.0f, 99.0f, 21.0f), "tab_equipment", -1, true);
    pushRect(dl,
             weaponsActive ? rect640(t, 38.0f, 174.0f, 67.0f, 2.0f)
                           : rect640(t, 105.0f, 174.0f, 99.0f, 2.0f),
             kAccentGold, kAccentGold, false, false, false, false, "loadout_tab_underline");

    const std::vector<ScreenRow> visibleRows = filterLoadoutRows(vm.rows);
    const std::size_t maxRows = 10u; // screens.scr checkbutton:300..309
    const RowWindow win = computeRowWindow(visibleRows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, visibleRows.size());

    const ScreenRow* focusedRow = nullptr;
    const ScreenRow* selectedRow = nullptr;
    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = visibleRows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t slot = i - win.first;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const float ry = 180.0f + static_cast<float>(slot) * 24.0f;
        const std::string_view barTex = (focused || hovered) ? "choose_equipment:equip_focused"
            : (row.selected ? "choose_equipment:equip_select" : "choose_equipment:equip_bars_bg");
        pushAuthImage(dl, t, 33.0f, ry, 219.0f, 22.0f, barTex, row.id, navIdx);
        pushAuthText(dl, t, 42.0f, ry + 1.0f, 202.0f, 20.0f,
                     row.title, "font:f_12",
                     row.locked ? UiColor{150, 145, 140, 255}
                                : (focused || hovered || row.selected ? UiColor{255, 240, 175, 255}
                                                                      : UiColor{230, 232, 220, 255}),
                     false, true, row.id, navIdx, 11.0f);
        if (focused) {
            focusedRow = &row;
        }
        if (!selectedRow && row.selected) {
            selectedRow = &row;
        }
        // Keep row hit regions enabled so clicking a locked item focuses it for inspection.
        pushHitRegion(dl, rect640(t, 33.0f, ry, 219.0f, 22.0f), row.id, navIdx, row.selectable);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (visibleRows.empty()) {
        pushAuthText(dl, t, 42.0f, 198.0f, 210.0f, 24.0f,
                     weaponsActive ? "No weapons available." : "No equipment available.",
                     "font:f_12", UiColor{215, 215, 205, 255},
                     false, true, "loadout_empty_hint", -1, 11.0f);
    }

    if (!focusedRow) {
        focusedRow = selectedRow ? selectedRow : (!visibleRows.empty() ? &visibleRows[win.first] : nullptr);
    }
    if (focusedRow) {
        const StoreItem* storeItem = nullptr;
        for (const auto& w : catalog_.weapons) {
            if (pp::detail::hunt::iequalsAscii(w.id, focusedRow->id)) {
                storeItem = &w;
                break;
            }
        }
        if (!storeItem) {
            for (const auto& eq : catalog_.equipment) {
                if (pp::detail::hunt::iequalsAscii(eq.id, focusedRow->id)) {
                    storeItem = &eq;
                    break;
                }
            }
        }

        if (!focusedRow->previewAssetKey.empty()) {
            pushAuthImage(dl, t, 268.0f, 178.0f, 320.0f, 108.0f,
                          focusedRow->previewAssetKey, "equip_detail_image");
        }

        pushAuthText(dl, t, 268.0f, 294.0f, 320.0f, 18.0f,
                     focusedRow->title, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "equip_detail_title", -1, 13.0f);

        const std::string detailBody =
            (storeItem && hasNonWhitespace(storeItem->description))
                ? storeItem->description
                : focusedRow->subtitle;
        const auto wrappedBody = wrapTextToWidth(detailBody, 316.0f, 8.0f);
        float bodyY = 314.0f;
        for (std::size_t li = 0; li < wrappedBody.size() && li < 3u; ++li) {
            pushAuthText(dl, t, 268.0f, bodyY, 320.0f, 14.0f,
                         wrappedBody[li], "font:f_12",
                         UiColor{225, 225, 215, 255}, false, true,
                         "equip_detail_sub", -1, 11.0f);
            bodyY += 13.0f;
        }

        std::string statusLine = focusedRow->badge;
        if (focusedRow->locked && !focusedRow->lockReason.empty()) {
            statusLine = statusLine.empty()
                ? focusedRow->lockReason
                : (statusLine + "  -  " + focusedRow->lockReason);
        } else if (!focusedRow->value.empty() && focusedRow->value != focusedRow->badge) {
            statusLine = statusLine.empty()
                ? focusedRow->value
                : (statusLine + "  -  " + focusedRow->value);
        }
        if (!statusLine.empty()) {
            pushAuthText(dl, t, 268.0f, 355.0f, 320.0f, 16.0f,
                         statusLine, "font:f_12",
                         focusedRow->locked ? UiColor{235, 180, 140, 255}
                                            : UiColor{195, 220, 170, 255},
                         false, true, "equip_detail_badge", -1, 11.0f);
        }

        // Authentic green stat bars (green_bar_bg 132x10 + green_bar 124x10).
        auto normBar = [](std::int64_t raw) -> float {
            if (raw <= 0) return 0.0f;
            if (raw <= 10) return static_cast<float>(raw) / 10.0f;
            return std::min(1.0f, static_cast<float>(raw) / 100.0f);
        };
        if (storeItem && storeItem->kind == StoreItem::Kind::Weapon &&
            (storeItem->uiRangeBar > 0 || storeItem->uiStunBar > 0 || storeItem->uiAmmoBar > 0)) {
            struct StatBarSpec {
                const char* label;
                std::int64_t raw;
            };
            const StatBarSpec bars[3] = {
                {"RANGE", storeItem->uiRangeBar},
                {"POWER", storeItem->uiStunBar},
                {"AMMO", storeItem->uiAmmoBar},
            };
            float barY = 374.0f;
            for (const auto& bar : bars) {
                const float fill = normBar(bar.raw);
                pushAuthText(dl, t, 268.0f, barY - 1.0f, 52.0f, 12.0f,
                             bar.label, "font:f_11",
                             UiColor{205, 220, 185, 255}, false, true,
                             "equip_bar_label", -1, 10.0f);
                pushAuthImage(dl, t, 322.0f, barY, 132.0f, 10.0f,
                              "choose_equipment:green_bar_bg", "equip_bar_bg");
                if (fill > 0.0f) {
                    pushAuthImageCropped(dl, t, 326.0f, barY, 124.0f * fill, 10.0f,
                                         fill, 1.0f,
                                         "choose_equipment:green_bar", "equip_bar_fill");
                }
                barY += 13.0f;
            }
        }
    }

    int navIdx = static_cast<int>(visibleRows.size());
    float extraX = 119.0f;
    for (const auto& a : vm.actions) {
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        if (a.id == "back" || a.id == "contracts") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", a.id, navIdx, focused, hovered, a.enabled);
        } else if (a.id == "hunt" || a.id == "briefing" || a.id == "continue" || a.id == "launch_hunt") {
            pushAuthTextButton(dl, t, 495.0f, 425.0f, 110.0f, 21.0f, "HUNT", a.id, navIdx, focused, hovered, a.enabled);
        } else if (a.id == "buy" || a.id == "buy_weapon" || a.id == "buy_equipment") {
            pushAuthTextButton(dl, t, 508.0f, 387.0f, 78.0f, 21.0f, a.label, a.id, navIdx, focused, hovered, a.enabled);
        } else {
            const float btnW = std::max(78.0f, std::min(148.0f,
                static_cast<float>(a.label.size()) * 7.2f + 16.0f));
            pushAuthTextButton(dl, t, extraX, 425.0f, btnW, 21.0f, a.label, a.id, navIdx, focused, hovered, a.enabled);
            extraX += btnW + 8.0f;
        }
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
        ++navIdx;
    }
}

void LiveMenuIntegration::emitHuntBriefingPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    emitAuthShell640(dl, t, "choose_mission:mission_bg", vm.title, 152.0f, 294.0f);

    float ly = 178.0f;
    for (const auto& rawLine : vm.summaryLines) {
        const auto wrapped = wrapTextToWidth(rawLine, 540.0f, 10.0f);
        for (const auto& line : wrapped) {
            if (ly + 18.0f > 410.0f) break;
            pushAuthText(dl, t, 48.0f, ly, 540.0f, 18.0f, line, "font:f_12",
                         UiColor{235, 232, 218, 255}, false, true, "briefing_line", -1, 12.0f);
            ly += 20.0f;
        }
    }
    for (const auto& row : vm.rows) {
        if (ly + 18.0f > 410.0f) break;
        const std::string line = row.subtitle.empty() ? row.title : (row.subtitle + ": " + row.title);
        pushAuthText(dl, t, 48.0f, ly, 540.0f, 18.0f, line, "font:f_12",
                     UiColor{215, 230, 195, 255}, false, true, "briefing_loadout_line", -1, 11.0f);
        ly += 18.0f;
    }

    const int baseIdx = static_cast<int>(vm.rows.size());
    float extraX = 119.0f;
    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = baseIdx + static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        if (a.id == "back") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", a.id, idx, focused, hovered, a.enabled);
        } else if (a.id == "loadout") {
            pushAuthTextButton(dl, t, extraX, 425.0f, 136.0f, 21.0f, a.label, a.id, idx, focused, hovered, a.enabled);
            extraX += 144.0f;
        } else if (a.id == "contracts") {
            pushAuthTextButton(dl, t, extraX, 425.0f, 96.0f, 21.0f, a.label, a.id, idx, focused, hovered, a.enabled);
            extraX += 104.0f;
        } else if (a.id == "launch" || a.id == "launch_hunt" || a.id == "start_hunt" || a.id == "hunt") {
            pushAuthTextButton(dl, t, 527.0f, 425.0f, 78.0f, 21.0f, "HUNT", a.id, idx, focused, hovered, a.enabled);
        } else {
            pushAuthTextButton(dl, t, extraX, 425.0f, 78.0f, 21.0f, a.label, a.id, idx, focused, hovered, a.enabled);
            extraX += 86.0f;
        }
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
    }
}

void LiveMenuIntegration::emitLoadingPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:loadingscreen layout
    const std::string_view loadBg = (vm.backgroundAssetKey.find("trophy") != std::string::npos)
        ? std::string_view("loading_screen:trophy_bg")
        : std::string_view("loading_screen:pp_loading_bg");
    emitAuthShell640(dl, t, loadBg, "Opening Time Portal", 153.0f, 296.0f);

    // Progress bar at (39, 369), full width 560x54 per screens.scr:loadingscreen.
    const float prog = clampFloat(shell_->router().loadProgress(), 0.0f, 1.0f);
    if (prog > 0.005f) {
        pushAuthImageCropped(dl, t, 39.0f, 369.0f, 560.0f * prog, 54.0f,
                             prog, 1.0f, "loading_screen:bar", "load_progress");
    }

    float ly = 190.0f;
    for (std::size_t i = 0; i < std::min<std::size_t>(vm.summaryLines.size(), 4u); ++i) {
        pushAuthText(dl, t, 48.0f, ly, 540.0f, 18.0f, vm.summaryLines[i], "font:f_12",
                     UiColor{235, 232, 218, 255}, false, true, "load_summary_line", -1, 12.0f);
        ly += 20.0f;
    }

    const int baseIdx = static_cast<int>(vm.rows.size());
    for (std::size_t i = 0; i < vm.actions.size(); ++i) {
        const auto& a = vm.actions[i];
        const int idx = baseIdx + static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        if (a.id == "cancel" || a.id == "back") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", a.id, idx, focused, hovered, a.enabled);
        } else {
            const float btnW = std::max(78.0f, std::min(148.0f, static_cast<float>(a.label.size()) * 7.2f + 16.0f));
            pushAuthTextButton(dl, t, 605.0f - btnW, 425.0f, btnW, 21.0f, a.label, a.id, idx, focused, hovered, a.enabled);
        }
        if (focused && !a.tooltip.empty()) dl.activeTooltip = a.tooltip;
    }
}

void LiveMenuIntegration::emitInHuntPrimitives(UiDrawList& dl) const {
    // Minimal non-intrusive hint during live hunt; full authentic HUD is rendered by Native/hud.
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    pushAuthText(dl, t, 460.0f, 8.0f, 172.0f, 18.0f,
                 "ESC: Menu", "font:f_12", UiColor{230, 230, 210, 200}, true, true, "pause_hint", -1, 12.0f);
}

void LiveMenuIntegration::emitPauseMenuPrimitives(UiDrawList& dl) const {
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:quickquitdialog centered in-game dialog (243x118 at xc-121, yc-57).
    pushRect(dl, {0.0f, 0.0f, dl.viewportW, dl.viewportH},
             UiColor{0, 0, 0, 110}, UiColor{0, 0, 0, 0}, false, false, false, false, "pause_dim");
    pushAuthImage(dl, t, 320.0f - 121.0f, 240.0f - 57.0f, 243.0f, 118.0f,
                  "in_game:dialog_bg", "pause_dialog_bg");
    pushAuthText(dl, t, 320.0f - 115.0f, 240.0f - 55.0f, 230.0f, 20.0f,
                 "PAUSED", "font:f_aliased_12", UiColor{255, 245, 210, 255}, true, true, "pause_title", -1, 12.0f);

    const auto items = buildNavItemsForCurrentView();
    const float btnW = 104.0f;
    const float btnH = 20.0f;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const float col = static_cast<float>(i % 2u);
        const float row = static_cast<float>(i / 2u);
        const float bx = 320.0f - 108.0f + col * 112.0f;
        const float by = 240.0f - 22.0f + row * 28.0f;
        const std::string_view tex = (focused || hovered) ? "in_game:button_down" : "in_game:button_up";
        pushAuthImage(dl, t, bx, by, btnW, btnH, tex, items[i].id, idx);
        pushAuthText(dl, t, bx + 2.0f, by, btnW - 4.0f, btnH,
                     items[i].label, "font:f_aliased_12",
                     focused ? UiColor{255, 240, 170, 255} : UiColor{235, 235, 225, 255},
                     true, true, items[i].id, idx, 11.0f);
        pushHitRegion(dl, rect640(t, bx, by, btnW, btnH), items[i].id, idx, items[i].enabled);
        if (focused) {
            dl.activeTooltip = items[i].label;
        }
    }
}

void LiveMenuIntegration::emitPostHuntSummaryPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    emitAuthShell640(dl, t, "main_menu:pp_screen_02", vm.title, 152.0f, 296.0f);

    float ly = 178.0f;
    for (const auto& line : vm.summaryLines) {
        if (ly + 18.0f > 395.0f) break;
        pushAuthText(dl, t, 48.0f, ly, 540.0f, 18.0f, line, "font:f_12",
                     UiColor{235, 232, 218, 255}, false, true, "summary_line", -1, 12.0f);
        ly += 20.0f;
    }

    int navIdx = 0;
    for (const auto& row : vm.rows) {
        if (ly + 24.0f > 410.0f) break;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        if (focused || hovered || row.selected) {
            pushAuthImage(dl, t, 44.0f, ly, 520.0f, 22.0f, "choose_equipment:equip_focused", row.id, navIdx);
        }
        const std::string rowLabel = row.subtitle.empty() ? row.title : (row.title + " - " + row.subtitle);
        pushAuthText(dl, t, 50.0f, ly + 1.0f, 520.0f, 20.0f, rowLabel, "font:f_12",
                     UiColor{255, 235, 170, 255}, false, true, row.id, navIdx, 11.0f);
        pushHitRegion(dl, rect640(t, 44.0f, ly, 520.0f, 22.0f), row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
        ly += 24.0f;
        ++navIdx;
    }

    emitAuthBottomRail(dl, t, vm.actions, static_cast<int>(vm.rows.size()),
                       nav_.selectedIndex(), hoveredIndex_);
}

void LiveMenuIntegration::emitTrophyRoomPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    emitAuthShell640(dl, t, "loading_screen:trophy_bg", vm.title, 152.0f, 296.0f);

    const std::size_t maxRows = 8u;
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    const ScreenRow* previewRow = nullptr;
    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t slot = i - win.first;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const float ry = 180.0f + static_cast<float>(slot) * 28.0f;
        if (focused || hovered || row.selected) {
            pushAuthImage(dl, t, 39.0f, ry, 219.0f, 22.0f, "choose_equipment:equip_focused", row.id, navIdx);
            previewRow = &row;
        }
        pushAuthText(dl, t, 46.0f, ry + 1.0f, 210.0f, 20.0f,
                     row.title, "font:f_12",
                     focused ? UiColor{255, 240, 175, 255} : UiColor{232, 232, 220, 255},
                     false, true, row.id, navIdx, 11.0f);
        pushHitRegion(dl, rect640(t, 39.0f, ry, 219.0f, 22.0f), row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (vm.rows.empty()) {
        pushAuthText(dl, t, 46.0f, 210.0f, 220.0f, 24.0f,
                     "No trophies recorded yet.", "font:f_12",
                     UiColor{225, 225, 215, 255}, false, true, "trophy_empty_hint", -1, 11.0f);
    }

    if (!previewRow && !vm.rows.empty()) {
        previewRow = &vm.rows[win.first];
    }
    if (inspectedTrophy_.has_value()) {
        float dy = 180.0f;
        if (!inspectedTrophy_->signAssetKey.empty()) {
            pushAuthImage(dl, t, 290.0f, 178.0f, 291.0f, 110.0f,
                          inspectedTrophy_->signAssetKey, "trophy_detail_image");
            dy = 294.0f;
        }
        pushAuthText(dl, t, 290.0f, dy, 291.0f, 20.0f,
                     inspectedTrophy_->title, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "trophy_detail_title", -1, 13.0f);
        dy += 24.0f;
        for (const auto& line : inspectedTrophy_->detailLines) {
            if (dy + 16.0f > 416.0f) break;
            pushAuthText(dl, t, 290.0f, dy, 291.0f, 16.0f,
                         line, "font:f_12", UiColor{230, 230, 218, 255}, false, true, {}, -1, 11.0f);
            dy += 16.0f;
        }
    } else if (previewRow) {
        float dy = 180.0f;
        if (!previewRow->previewAssetKey.empty()) {
            pushAuthImage(dl, t, 290.0f, 178.0f, 291.0f, 110.0f,
                          previewRow->previewAssetKey, "trophy_preview_image");
            dy = 294.0f;
        }
        pushAuthText(dl, t, 290.0f, dy, 291.0f, 20.0f,
                     previewRow->title, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "trophy_preview_title", -1, 13.0f);
        dy += 24.0f;
        if (!previewRow->subtitle.empty()) {
            pushAuthText(dl, t, 290.0f, dy, 291.0f, 18.0f,
                         previewRow->subtitle, "font:f_12",
                         UiColor{225, 225, 215, 255}, false, true, "trophy_preview_sub", -1, 11.0f);
            dy += 18.0f;
        }
        if (!previewRow->value.empty() && dy + 16.0f <= 416.0f) {
            pushAuthText(dl, t, 290.0f, dy, 291.0f, 16.0f,
                         previewRow->value, "font:f_12",
                         UiColor{195, 220, 170, 255}, false, true, "trophy_preview_val", -1, 11.0f);
        }
    }

    emitAuthBottomRail(dl, t, vm.actions, static_cast<int>(vm.rows.size()),
                       nav_.selectedIndex(), hoveredIndex_);
}

void LiveMenuIntegration::emitDinopediaPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:dinopedia layout ("dinopedia_screen:info_bg" 572x296 at 33,153).
    emitAuthShell640(dl, t, "dinopedia_screen:info_bg", vm.title, 153.0f, 296.0f);

    const std::size_t maxRows = 8u;
    const RowWindow win = computeRowWindow(vm.rows.size(), nav_.selectedIndex(), maxRows);
    emitScrollIndicatorBadge(dl, win, vm.rows.size());

    const ScreenRow* previewRow = nullptr;
    for (std::size_t i = win.first; i < win.first + win.count; ++i) {
        const auto& row = vm.rows[i];
        const int navIdx = static_cast<int>(i);
        const std::size_t slot = i - win.first;
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        const float ry = 180.0f + static_cast<float>(slot) * 28.0f;
        if (focused || hovered || row.selected) {
            pushAuthImage(dl, t, 39.0f, ry, 219.0f, 22.0f, "choose_equipment:equip_focused", row.id, navIdx);
            previewRow = &row;
        }
        pushAuthText(dl, t, 46.0f, ry + 1.0f, 210.0f, 20.0f,
                     row.title, "font:f_12",
                     focused ? UiColor{255, 240, 175, 255} : UiColor{232, 232, 220, 255},
                     false, true, row.id, navIdx, 11.0f);
        pushHitRegion(dl, rect640(t, 39.0f, ry, 219.0f, 22.0f), row.id, navIdx, row.selectable && !row.locked);
        if (focused && !row.tooltip.empty()) dl.activeTooltip = row.tooltip;
    }

    if (!previewRow && !vm.rows.empty()) {
        previewRow = &vm.rows[win.first];
    }
    if (inspectedSpecies_.has_value()) {
        const std::string previewKey = dinopediaPreviewAssetKey(inspectedSpecies_->speciesName);
        float dy = 180.0f;
        if (!previewKey.empty()) {
            pushAuthImage(dl, t, 290.0f, 178.0f, 291.0f, 138.0f,
                          previewKey, "dino_detail_image");
            dy = 322.0f;
        }
        pushAuthText(dl, t, 290.0f, dy, 291.0f, 20.0f,
                     inspectedSpecies_->speciesName, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "dino_detail_title", -1, 13.0f);
        dy += 22.0f;
        pushAuthText(dl, t, 290.0f, dy, 291.0f, 16.0f,
                     inspectedSpecies_->isCarnivore ? "Diet: Carnivore" : "Diet: Herbivore",
                     "font:f_11", UiColor{228, 228, 216, 255}, false, true, "dino_detail_diet", -1, 10.0f);
        dy += 16.0f;
        if (!inspectedSpecies_->description.empty()) {
            const auto descLines =
                wrapTextToWidth(inspectedSpecies_->description, 291.0f, 11.0f);
            for (const auto& descLine : descLines) {
                if (dy + 16.0f > 400.0f) break;
                pushAuthText(dl, t, 290.0f, dy, 291.0f, 16.0f,
                             descLine, "font:f_11", UiColor{228, 228, 216, 255}, false, true, {}, -1, 10.0f);
                dy += 16.0f;
            }
        }
        if (dy + 16.0f <= 416.0f) {
            pushAuthText(dl, t, 290.0f, dy, 291.0f, 16.0f,
                         "Legs: " + std::to_string(inspectedSpecies_->numLegs) +
                             "  Run: " + std::to_string(static_cast<int>(inspectedSpecies_->runSpeed)),
                         "font:f_11", UiColor{200, 220, 180, 255}, false, true, {}, -1, 10.0f);
        }
    } else if (previewRow) {
        float dy = 180.0f;
        if (!previewRow->previewAssetKey.empty()) {
            pushAuthImage(dl, t, 290.0f, 178.0f, 291.0f, 138.0f,
                          previewRow->previewAssetKey, "dino_preview_image");
            dy = 322.0f;
        }
        pushAuthText(dl, t, 290.0f, dy, 291.0f, 20.0f,
                     previewRow->title, "font:f_info_14",
                     UiColor{255, 235, 170, 255}, false, true, "dino_preview_title", -1, 13.0f);
        dy += 22.0f;
        if (!previewRow->subtitle.empty()) {
            pushAuthText(dl, t, 290.0f, dy, 291.0f, 18.0f,
                         previewRow->subtitle, "font:f_12",
                         UiColor{225, 225, 215, 255}, false, true, "dino_preview_sub", -1, 11.0f);
        }
    }

    emitAuthBottomRail(dl, t, vm.actions, static_cast<int>(vm.rows.size()),
                       nav_.selectedIndex(), hoveredIndex_);
}

// Tabbed Options layout in 640x480 units (shared with AuthenticUiRenderer + hit tests).
static constexpr float kSettingsTabX0 = 44.0f;
static constexpr float kSettingsTabY = 152.0f;
static constexpr float kSettingsTabW = 138.0f;
static constexpr float kSettingsTabH = 20.0f;
static constexpr float kSettingsTabRowsTop = 186.0f;
static constexpr float kSettingsTabRowStep = 22.0f;
static constexpr float kSettingsTabSliderX = 330.0f;

void LiveMenuIntegration::emitSettingsPrimitives(UiDrawList& dl) const {
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:options layout ("options_screen:Options_bg" 572x296 at 33,152).
    emitAuthShell640(dl, t, "options_screen:Options_bg", "OPTIONS", 152.0f, 296.0f);

    const auto items = buildNavItemsForCurrentView();
    std::size_t rowCount = 0u;
    for (const auto& item : items) {
        if (item.id != "apply_settings" && item.id != "apply" && item.id != "save_settings" &&
            item.id != "back" && item.id != "cancel") {
            ++rowCount;
        }
    }
    // Tabbed Options: fixed airy spacing, compacted when a tab lists more than 10 rows
    // (Graphics with the modern options) so every row stays above BACK / APPLY.
    const float rowStep = (rowCount > 10u)
        ? std::min(kSettingsTabRowStep, 236.0f / static_cast<float>(rowCount))
        : kSettingsTabRowStep;
    std::size_t visualRow = 0u;
    // Tab strip hit regions (GRAPHICS / AUDIO / CONTROLS / KEYS).
    for (int tb = 0; tb < 4; ++tb) {
        static constexpr const char* kTabIds[4] = {"settings_tab_graphics", "settings_tab_audio",
                                                  "settings_tab_controls", "settings_tab_keys"};
        pushHitRegion(dl, rect640(t, kSettingsTabX0 + static_cast<float>(tb) * kSettingsTabW, kSettingsTabY,
                                 kSettingsTabW - 4.0f, kSettingsTabH),
                      kTabIds[tb], -1, true);
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool focused = (nav_.selectedIndex() == idx);
        const bool hovered = (hoveredIndex_ == idx);
        const bool isSlider = (items[i].id == "fov_slider" ||
                               items[i].id == "volume_slider" ||
                               items[i].id == "sensitivity_slider");
        if (items[i].id == "apply_settings" || items[i].id == "apply" || items[i].id == "save_settings") {
            pushAuthTextButton(dl, t, 527.0f, 425.0f, 78.0f, 21.0f, "APPLY", items[i].id, idx, focused, hovered, items[i].enabled);
        } else if (items[i].id == "back" || items[i].id == "cancel") {
            pushAuthTextButton(dl, t, 33.0f, 425.0f, 78.0f, 21.0f, "BACK", items[i].id, idx, focused, hovered, items[i].enabled);
        } else {
            const float ry = kSettingsTabRowsTop + static_cast<float>(visualRow++) * rowStep;
            if (focused || hovered) {
                const float barY = ry + std::max(0.0f, (rowStep - 11.0f) * 0.5f);
                pushAuthImage(dl, t, 48.0f, barY, 245.0f, 11.0f, "options_screen:Keys_focused", items[i].id, idx);
            }
            pushAuthText(dl, t, 52.0f, ry, isSlider ? 260.0f : 520.0f, rowStep,
                         buildSettingsRowText(items[i].id), "font:f_11",
                         focused ? UiColor{255, 240, 175, 255} : UiColor{230, 232, 220, 255},
                         false, true, items[i].id, idx, 11.0f);
            if (isSlider) {
                float frac = 0.0f;
                if (items[i].id == "fov_slider") {
                    frac = clampFloat((static_cast<float>(workingSettings_.fov) - 60.0f) / 60.0f, 0.0f, 1.0f);
                } else if (items[i].id == "volume_slider") {
                    frac = clampFloat(static_cast<float>(workingSettings_.masterVolume) / 100.0f, 0.0f, 1.0f);
                } else if (items[i].id == "sensitivity_slider") {
                    frac = clampFloat((static_cast<float>(workingSettings_.mouseSensitivity) - 20.0f) / 280.0f, 0.0f, 1.0f);
                }
                UiDrawPrimitive sb;
                sb.kind = UiPrimitiveKind::SliderBar;
                sb.rect = rect640(t, kSettingsTabSliderX, ry + 4.0f, 240.0f, std::max(8.0f, rowStep - 8.0f));
                sb.color = focused ? UiColor{230, 196, 98, 255} : UiColor{140, 185, 110, 255};
                sb.borderColor = UiColor{185, 180, 155, 230};
                sb.progress = frac;
                sb.focused = focused;
                sb.hovered = hovered;
                sb.disabled = !items[i].enabled;
                sb.itemId = items[i].id;
                sb.itemIndex = idx;
                dl.primitives.push_back(std::move(sb));
                pushHitRegion(dl, rect640(t, kSettingsTabSliderX, ry, 240.0f, rowStep), items[i].id, idx, items[i].enabled, true);
                pushHitRegion(dl, rect640(t, 48.0f, ry, 272.0f, rowStep), items[i].id, idx, items[i].enabled, false);
            } else {
                pushHitRegion(dl, rect640(t, 48.0f, ry, 520.0f, rowStep), items[i].id, idx, items[i].enabled, false);
            }
        }
        if (focused) {
            dl.activeTooltip = buildSettingsRowTooltip(items[i].id);
        }
    }
}

void LiveMenuIntegration::emitCreditsPrimitives(UiDrawList& dl) const {
    const ScreenViewModel vm = menu_.buildCurrentView();
    const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
    // Exact screens.scr:credits layout ("credits:credits_bg" 572x296 at 33,152).
    // credits:credits_bg already contains the baked-in credits text, so do not
    // overlay vm.summaryLines on top of it, and right-align BACK clear of the
    // bottom-left producer name on the baked bitmap.
    emitAuthShell640(dl, t, "credits:credits_bg", vm.title, 152.0f, 296.0f);

    const float btnW = 78.0f;
    const float btnH = 21.0f;
    float bx = 33.0f + 572.0f - btnW;
    for (std::size_t i = vm.actions.size(); i > 0; --i) {
        const auto& a = vm.actions[i - 1u];
        const int navIdx = static_cast<int>(vm.rows.size() + i - 1u);
        const bool focused = (nav_.selectedIndex() == navIdx);
        const bool hovered = (hoveredIndex_ == navIdx);
        pushAuthTextButton(dl, t, bx, 425.0f, btnW, btnH,
                           compactBottomRailLabel(a.id, a.label),
                           a.id, navIdx, focused, hovered, a.enabled);
        if (focused && !a.tooltip.empty()) {
            dl.activeTooltip = a.tooltip;
        }
        bx -= (btnW + 8.0f);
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

    if (menu_.currentScreen() != ScreenId::Credits &&
        menu_.flow().activeProfile().has_value()) {
        dl.creditsBadge = formatCreditsBadge(menu_.flow().activeProfile()->credits);
    }

    auto emitTooltipOverlay = [&]() {
        if (dl.activeTooltip.empty()) return;
        const ScreenTransform640 t = computeScreenTransform640(dl.viewportW, dl.viewportH);
        pushAuthText(dl, t, 33.0f, 458.0f, 572.0f, 20.0f,
                     dl.activeTooltip, "font:f_11",
                     UiColor{235, 225, 175, 255}, true, true, "active_tooltip_text", -1, 11.0f);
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
            dl.title = "New Hunter";
            emitProfileSelectPrimitives(dl);
            break;
        case ScreenId::ContractSelect:
            dl.title = std::string(kChooseMissionTitle);
            emitContractSelectPrimitives(dl);
            break;
        case ScreenId::LoadoutStore:
            dl.title = std::string(kChooseWeaponsTitle);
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
