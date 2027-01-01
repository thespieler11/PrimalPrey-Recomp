#pragma once

// Authentic original Primal Prey 2D UI layout, uniform 640x480 scaling,
// screens.scr button hit-testing, and Interface\cursors\c_menu.bmp cursor
// loading for W5 (lane/native-app-shell).
//
// All coordinates come verbatim from H:\PP-playtest-unified\screens.scr
// (centered group(xc - 320, yc - 240, xc + 320, yc + 240)) and bitmap
// dimensions from H:\PP-scratch\native\authentic-ui-asset-inventory.txt.
// No copyrighted assets are embedded in the repository.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace pp::app {

inline constexpr float kAuthenticCanvasWidth = 640.0f;
inline constexpr float kAuthenticCanvasHeight = 480.0f;
inline constexpr std::int32_t kAuthenticCursorWidth = 11;
inline constexpr std::int32_t kAuthenticCursorHeight = 19;

struct CanvasPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct CanvasRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    constexpr bool valid() const noexcept { return w > 0.0f && h > 0.0f; }

    constexpr bool contains(float px, float py) const noexcept {
        return valid() && px >= x && px < (x + w) && py >= y && py < (y + h);
    }
};

// Uniformly scaled, centered 640x480 virtual viewport inside a client area.
// scale is always identical on X and Y so 2D Interface art is never stretched
// or squished; wide displays get pillarbox margins, tall displays get letterbox.
struct CanvasViewport640x480 {
    float clientWidth = kAuthenticCanvasWidth;
    float clientHeight = kAuthenticCanvasHeight;
    float scale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float scaledWidth = kAuthenticCanvasWidth;
    float scaledHeight = kAuthenticCanvasHeight;

    bool isPillarboxed() const noexcept { return offsetX > 0.5f; }
    bool isLetterboxed() const noexcept { return offsetY > 0.5f; }

    CanvasPoint virtualToClient(float vx, float vy) const noexcept {
        return {offsetX + vx * scale, offsetY + vy * scale};
    }

    CanvasPoint clientToVirtual(float cx, float cy) const noexcept {
        if (!(scale > 0.0f) || !std::isfinite(scale)) {
            return {0.0f, 0.0f};
        }
        return {(cx - offsetX) / scale, (cy - offsetY) / scale};
    }

    CanvasRect virtualRectToClient(const CanvasRect& r) const noexcept {
        return {offsetX + r.x * scale, offsetY + r.y * scale, r.w * scale, r.h * scale};
    }

    bool isInsideCanvas(float cx, float cy) const noexcept {
        return cx >= offsetX && cx < (offsetX + scaledWidth) &&
               cy >= offsetY && cy < (offsetY + scaledHeight);
    }
};

inline CanvasViewport640x480 computeCanvasViewport640x480(float clientWidth,
                                                          float clientHeight) noexcept {
    CanvasViewport640x480 vp{};
    if (!std::isfinite(clientWidth) || !std::isfinite(clientHeight) ||
        clientWidth <= 0.0f || clientHeight <= 0.0f) {
        return vp;
    }
    vp.clientWidth = clientWidth;
    vp.clientHeight = clientHeight;
    vp.scale = std::min(clientWidth / kAuthenticCanvasWidth,
                        clientHeight / kAuthenticCanvasHeight);
    vp.scaledWidth = kAuthenticCanvasWidth * vp.scale;
    vp.scaledHeight = kAuthenticCanvasHeight * vp.scale;
    vp.offsetX = (clientWidth - vp.scaledWidth) * 0.5f;
    vp.offsetY = (clientHeight - vp.scaledHeight) * 0.5f;
    return vp;
}

inline CanvasViewport640x480 computeCanvasViewport640x480(std::int32_t clientWidth,
                                                          std::int32_t clientHeight) noexcept {
    return computeCanvasViewport640x480(static_cast<float>(clientWidth),
                                        static_cast<float>(clientHeight));
}

// Uniform HUD scaling transform anchored to the full client viewport's
// bottom-center (for the compact compass + left health strip + right ammo strip)
// and screen center (for the reticle). Always uses a uniform scale derived from
// the 640x480 authored layout so HUD art is never stretched or left tiny at
// high resolutions (e.g. 1280x720 -> 1.5x, 1280x960 -> 2.0x, 1920x1080 -> 2.25x).
struct HudScaleTransform {
    float clientWidth = kAuthenticCanvasWidth;
    float clientHeight = kAuthenticCanvasHeight;
    float scale = 1.0f;
    float centerX = kAuthenticCanvasWidth * 0.5f;
    float centerY = kAuthenticCanvasHeight * 0.5f;
    float bottomY = kAuthenticCanvasHeight;

    // Offsets in authored 640x480 units relative to bottom-center (320, 480).
    // Negative dy moves upward from the bottom screen edge.
    CanvasPoint bottomCenterToClient(float dx, float dy) const noexcept {
        return {centerX + dx * scale, bottomY + dy * scale};
    }

    CanvasRect bottomCenterRectToClient(float dx, float dy, float w, float h) const noexcept {
        return {centerX + dx * scale, bottomY + dy * scale, w * scale, h * scale};
    }

    // Offsets in authored 640x480 units relative to screen center.
    CanvasPoint centerToClient(float dx, float dy) const noexcept {
        return {centerX + dx * scale, centerY + dy * scale};
    }

    CanvasRect centerRectToClient(float w, float h) const noexcept {
        const float sw = w * scale;
        const float sh = h * scale;
        return {centerX - sw * 0.5f, centerY - sh * 0.5f, sw, sh};
    }
};

inline HudScaleTransform computeHudScaleTransform(float clientWidth,
                                                  float clientHeight) noexcept {
    HudScaleTransform t{};
    if (!std::isfinite(clientWidth) || !std::isfinite(clientHeight) ||
        clientWidth <= 0.0f || clientHeight <= 0.0f) {
        return t;
    }
    t.clientWidth = clientWidth;
    t.clientHeight = clientHeight;
    t.scale = std::min(clientWidth / kAuthenticCanvasWidth,
                       clientHeight / kAuthenticCanvasHeight);
    t.centerX = clientWidth * 0.5f;
    t.centerY = clientHeight * 0.5f;
    t.bottomY = clientHeight;
    return t;
}

inline HudScaleTransform computeHudScaleTransform(std::int32_t clientWidth,
                                                  std::int32_t clientHeight) noexcept {
    return computeHudScaleTransform(static_cast<float>(clientWidth),
                                    static_cast<float>(clientHeight));
}

// --- screens.scr authentic button rectangles ---

enum class AuthenticScreen : std::uint8_t {
    MainMenu = 0,
    ChooseMission = 1,
    ChooseEquipment = 2,
    CreateHunter = 3,
    Options = 4,
    QuickQuitDialog = 5,
    QuickExitDialog = 6,
    ConfirmDeleteHunter = 7,
};

struct ScreenButtonRect {
    std::int32_t id = 0;       // screens.scr item id (0 when unnamed)
    std::string_view name;     // logical button name
    CanvasRect rect{};         // virtual 640x480 rectangle
};

struct ScreenButtonSpan {
    const ScreenButtonRect* data = nullptr;
    std::size_t count = 0;

    constexpr const ScreenButtonRect* begin() const noexcept { return data; }
    constexpr const ScreenButtonRect* end() const noexcept { return data + count; }
    constexpr bool empty() const noexcept { return count == 0; }
};

namespace authentic_layout_detail {

// screens.scr:main — hunt_/newhunter_/trophy_room_/options_/quit_ (263x32)
inline constexpr ScreenButtonRect kMainMenuButtons[] = {
    {500, "hunt",        {189.0f, 190.0f, 263.0f, 32.0f}},
    {501, "new_hunter",  {181.0f, 235.0f, 263.0f, 32.0f}},
    {502, "trophy_room", {189.0f, 280.0f, 263.0f, 32.0f}},
    {503, "options",     {189.0f, 325.0f, 263.0f, 32.0f}},
    {504, "quit",        {189.0f, 370.0f, 263.0f, 32.0f}},
};

// Small "C" Credits logo hotspot baked into main_menu:pp_screen_01 (33, 106).
// Verified against original PrimalPrey.exe live capture (click at virtual 46, 118 opens Credits).
inline constexpr ScreenButtonRect kMainMenuCreditsButton = {
    505, "credits", {35.0f, 107.0f, 24.0f, 26.0f}
};

// Exact PrimalPrey.exe SLayoutMainScreen hover hint strings (sub_00497020, 0x005F89C4..0x005F8A64)
// rendered in font:f_dark_12 centered in rect (112, 426, 522, 426) via sub_00497C0C.
inline constexpr const char* mainMenuHintForAction(std::string_view actionId) noexcept {
    if (actionId == "hunt") {
        return "Begin hunting.";
    }
    if (actionId == "newhunter" || actionId == "new_hunter") {
        return "Add, remove, or change a hunter.";
    }
    if (actionId == "trophy_room") {
        return "View trophy dinos.";
    }
    if (actionId == "options") {
        return "Configure your keys and game options.";
    }
    if (actionId == "quit") {
        return "Exit the game.";
    }
    return "";
}

// Canonical species name for a trophy_gallery.ZON STrophyRoomSign model or trophy actor stem.
// Matches Home\models\world models	rophy signs	rophy_sign_*.SSM and *_m_troph / *_f_troph.
inline constexpr const char* trophySpeciesFromAssetStem(std::string_view modelOrStem) noexcept {
    auto containsI = [](std::string_view hay, std::string_view needle) noexcept -> bool {
        if (needle.empty() || hay.size() < needle.size()) return false;
        for (std::size_t i = 0u; i + needle.size() <= hay.size(); ++i) {
            bool ok = true;
            for (std::size_t j = 0u; j < needle.size(); ++j) {
                char a = hay[i + j];
                char b = needle[j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) { ok = false; break; }
            }
            if (ok) return true;
        }
        return false;
    };
    if (containsI(modelOrStem, "sign_gas") || containsI(modelOrStem, "gastonia")) return "Gastonia";
    if (containsI(modelOrStem, "sign_igu") || containsI(modelOrStem, "iguan")) return "Iguanodon";
    if (containsI(modelOrStem, "sign_lam") || containsI(modelOrStem, "lambe")) return "Lambeosaurus";
    if (containsI(modelOrStem, "sign_que") || containsI(modelOrStem, "quetz")) return "Quetzalcoatlus";
    if (containsI(modelOrStem, "sign_sty") || containsI(modelOrStem, "styr")) return "Styracosaurus";
    if (containsI(modelOrStem, "sign_trex") || containsI(modelOrStem, "t_rex") ||
        containsI(modelOrStem, "t-rex") || containsI(modelOrStem, "trex") ||
        containsI(modelOrStem, "tyrann")) return "T-Rex";
    if (containsI(modelOrStem, "sign_tri") || containsI(modelOrStem, "tricer")) return "Triceratops";
    if (containsI(modelOrStem, "sign_tro") || containsI(modelOrStem, "trood")) return "Troodon";
    if (containsI(modelOrStem, "sign_uta") || containsI(modelOrStem, "utah") ||
        containsI(modelOrStem, "raptor")) return "Utahraptor";
    return "";
}

// Returns 1 for male trophy model (*_m_troph*), 2 for female (*_f_troph*), 0 if not a trophy pedestal model.
inline constexpr int trophyPedestalSexFromModel(std::string_view modelName) noexcept {
    auto containsI = [](std::string_view hay, std::string_view needle) noexcept -> bool {
        if (needle.empty() || hay.size() < needle.size()) return false;
        for (std::size_t i = 0u; i + needle.size() <= hay.size(); ++i) {
            bool ok = true;
            for (std::size_t j = 0u; j < needle.size(); ++j) {
                char a = hay[i + j];
                char b = needle[j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
                if (a != b) { ok = false; break; }
            }
            if (ok) return true;
        }
        return false;
    };
    if (containsI(modelName, "_m_troph")) return 1;
    if (containsI(modelName, "_f_troph")) return 2;
    return 0;
}

// screens.scr:choosemission — button_bg_lo (78x21), mission_select (154x28), e1..e4 (22x21)
inline constexpr ScreenButtonRect kChooseMissionButtons[] = {
    {150, "next",      {527.0f, 425.0f, 78.0f, 21.0f}},
    {151, "back",      { 33.0f, 425.0f, 78.0f, 21.0f}},
    {100, "mission_0", { 39.0f, 180.0f, 154.0f, 28.0f}},
    {101, "mission_1", { 39.0f, 210.0f, 154.0f, 28.0f}},
    {102, "mission_2", { 39.0f, 240.0f, 154.0f, 28.0f}},
    {103, "mission_3", { 39.0f, 270.0f, 154.0f, 28.0f}},
    {104, "mission_4", { 39.0f, 300.0f, 154.0f, 28.0f}},
    {105, "mission_5", { 39.0f, 330.0f, 154.0f, 28.0f}},
    {106, "mission_6", { 39.0f, 360.0f, 154.0f, 28.0f}},
    {107, "mission_7", { 39.0f, 390.0f, 154.0f, 28.0f}},
    {200, "episode_1", {112.0f, 154.0f, 22.0f, 21.0f}},
    {201, "episode_2", {132.0f, 154.0f, 22.0f, 21.0f}},
    {202, "episode_3", {151.0f, 154.0f, 22.0f, 21.0f}},
    {203, "episode_4", {172.0f, 154.0f, 22.0f, 21.0f}},
};

// screens.scr:chooseequipment — button_bg_lo (78x21), equip_bars_bg (219x22),
// wep_weap_hi (88x21), wep_equip_hi (99x21)
inline constexpr ScreenButtonRect kChooseEquipmentButtons[] = {
    {175, "hunt",        {527.0f, 425.0f, 78.0f, 21.0f}},
    {176, "back",        { 33.0f, 425.0f, 78.0f, 21.0f}},
    {300, "item_0",      { 33.0f, 180.0f, 219.0f, 22.0f}},
    {301, "item_1",      { 33.0f, 204.0f, 219.0f, 22.0f}},
    {302, "item_2",      { 33.0f, 228.0f, 219.0f, 22.0f}},
    {303, "item_3",      { 33.0f, 252.0f, 219.0f, 22.0f}},
    {304, "item_4",      { 33.0f, 276.0f, 219.0f, 22.0f}},
    {305, "item_5",      { 33.0f, 300.0f, 219.0f, 22.0f}},
    {306, "item_6",      { 33.0f, 324.0f, 219.0f, 22.0f}},
    {307, "item_7",      { 33.0f, 348.0f, 219.0f, 22.0f}},
    {308, "item_8",      { 33.0f, 372.0f, 219.0f, 22.0f}},
    {309, "item_9",      { 33.0f, 396.0f, 219.0f, 22.0f}},
    {350, "tab_weapons", { 38.0f, 154.0f, 88.0f, 21.0f}},
    {351, "tab_equip",   {105.0f, 154.0f, 99.0f, 21.0f}},
    {380, "buy",         {508.0f, 387.0f, 78.0f, 21.0f}},
};

// screens.scr:createhunter — button_bg_lo (78x21), selected_hunter (212x28),
// delete_hunter_up (138x21)
inline constexpr ScreenButtonRect kCreateHunterButtons[] = {
    {185, "ok",            {527.0f, 425.0f, 78.0f, 21.0f}},
    {400, "hunter_0",      { 33.0f, 180.0f, 212.0f, 28.0f}},
    {401, "hunter_1",      { 33.0f, 210.0f, 212.0f, 28.0f}},
    {402, "hunter_2",      { 33.0f, 240.0f, 212.0f, 28.0f}},
    {403, "hunter_3",      { 33.0f, 270.0f, 212.0f, 28.0f}},
    {404, "hunter_4",      { 33.0f, 300.0f, 212.0f, 28.0f}},
    {405, "hunter_5",      { 33.0f, 330.0f, 212.0f, 28.0f}},
    {406, "hunter_6",      { 33.0f, 360.0f, 212.0f, 28.0f}},
    {407, "hunter_7",      { 33.0f, 390.0f, 212.0f, 28.0f}},
    {450, "delete_hunter", {453.0f, 396.0f, 138.0f, 21.0f}},
};

// screens.scr:options — button_bg_lo (78x21)
inline constexpr ScreenButtonRect kOptionsButtons[] = {
    {150, "apply",    {527.0f, 425.0f, 78.0f, 21.0f}},
    {151, "back",     { 33.0f, 425.0f, 78.0f, 21.0f}},
    {  0, "settings", {281.0f, 425.0f, 78.0f, 21.0f}},
};

// screens.scr:quickquitdialog — centered on (xc=320, yc=240), in_game:button_up (76x20)
inline constexpr ScreenButtonRect kQuickQuitDialogButtons[] = {
    {0, "yes",     {220.0f, 272.0f, 76.0f, 20.0f}},
    {0, "no",      {345.0f, 272.0f, 76.0f, 20.0f}},
    {0, "options", {282.0f, 306.0f, 76.0f, 20.0f}},
};

// screens.scr:quickexitdialog — centered on (xc=320, yc=240), in_game:button_up (76x20)
inline constexpr ScreenButtonRect kQuickExitDialogButtons[] = {
    {600, "yes", {220.0f, 272.0f, 76.0f, 20.0f}},
    {601, "no",  {345.0f, 272.0f, 76.0f, 20.0f}},
};

// screens.scr:confirmdeletehunter — centered on (xc=320, yc=240), in_game:button_up (76x20)
inline constexpr ScreenButtonRect kConfirmDeleteHunterButtons[] = {
    {700, "yes", {220.0f, 272.0f, 76.0f, 20.0f}},
    {701, "no",  {345.0f, 272.0f, 76.0f, 20.0f}},
};

} // namespace authentic_layout_detail

inline ScreenButtonSpan buttonsForScreen(AuthenticScreen screen) noexcept {
    switch (screen) {
        case AuthenticScreen::MainMenu:
            return {authentic_layout_detail::kMainMenuButtons,
                    sizeof(authentic_layout_detail::kMainMenuButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::ChooseMission:
            return {authentic_layout_detail::kChooseMissionButtons,
                    sizeof(authentic_layout_detail::kChooseMissionButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::ChooseEquipment:
            return {authentic_layout_detail::kChooseEquipmentButtons,
                    sizeof(authentic_layout_detail::kChooseEquipmentButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::CreateHunter:
            return {authentic_layout_detail::kCreateHunterButtons,
                    sizeof(authentic_layout_detail::kCreateHunterButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::Options:
            return {authentic_layout_detail::kOptionsButtons,
                    sizeof(authentic_layout_detail::kOptionsButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::QuickQuitDialog:
            return {authentic_layout_detail::kQuickQuitDialogButtons,
                    sizeof(authentic_layout_detail::kQuickQuitDialogButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::QuickExitDialog:
            return {authentic_layout_detail::kQuickExitDialogButtons,
                    sizeof(authentic_layout_detail::kQuickExitDialogButtons) / sizeof(ScreenButtonRect)};
        case AuthenticScreen::ConfirmDeleteHunter:
            return {authentic_layout_detail::kConfirmDeleteHunterButtons,
                    sizeof(authentic_layout_detail::kConfirmDeleteHunterButtons) / sizeof(ScreenButtonRect)};
    }
    return {};
}

inline const ScreenButtonRect* findButtonById(AuthenticScreen screen, std::int32_t id) noexcept {
    for (const ScreenButtonRect& btn : buttonsForScreen(screen)) {
        if (btn.id == id) {
            return &btn;
        }
    }
    return nullptr;
}

inline const ScreenButtonRect* findButtonByName(AuthenticScreen screen,
                                                std::string_view name) noexcept {
    if (name.empty()) {
        return nullptr;
    }
    for (const ScreenButtonRect& btn : buttonsForScreen(screen)) {
        if (btn.name == name) {
            return &btn;
        }
    }
    return nullptr;
}

// Hit-tests a client-space pixel coordinate against the screen's authentic
// screens.scr rectangles after applying the uniform centered 640x480 transform.
// Clicks inside pillarbox/letterbox margins always return nullptr.
inline const ScreenButtonRect* hitTestScreenButtons(AuthenticScreen screen,
                                                    float clientX,
                                                    float clientY,
                                                    const CanvasViewport640x480& vp) noexcept {
    if (!std::isfinite(clientX) || !std::isfinite(clientY) || !vp.isInsideCanvas(clientX, clientY)) {
        return nullptr;
    }
    const CanvasPoint p = vp.clientToVirtual(clientX, clientY);
    for (const ScreenButtonRect& btn : buttonsForScreen(screen)) {
        if (btn.rect.contains(p.x, p.y)) {
            return &btn;
        }
    }
    return nullptr;
}

inline const ScreenButtonRect* hitTestScreenButtons(AuthenticScreen screen,
                                                    std::int32_t clientX,
                                                    std::int32_t clientY,
                                                    std::int32_t clientWidth,
                                                    std::int32_t clientHeight) noexcept {
    const CanvasViewport640x480 vp = computeCanvasViewport640x480(clientWidth, clientHeight);
    return hitTestScreenButtons(screen, static_cast<float>(clientX), static_cast<float>(clientY), vp);
}

// --- Portable uncompressed BMP parser for Interface\cursors\c_menu.bmp ---

struct RgbaBitmap {
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::vector<std::uint8_t> rgba; // top-down, 4 bytes per pixel (R, G, B, A)

    bool valid() const noexcept {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<std::size_t>(width) *
                                  static_cast<std::size_t>(height) * 4u;
    }
};

namespace authentic_bmp_detail {

inline std::uint16_t readU16Le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}

inline std::uint32_t readU32Le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline std::int32_t readI32Le(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(readU32Le(p));
}

} // namespace authentic_bmp_detail

enum class BmpColorKey : std::uint8_t {
    None = 0,
    Magenta = 1, // RGB(255, 0, 255) — used by Interface\cursors\c_menu.bmp
    Black = 2,   // RGB(0, 0, 0)
};

// Parses an uncompressed 8-bit paletted, 24-bit BGR, or 32-bit BGRA BMP buffer
// into top-down RGBA8. Defaults to magenta (255,0,255) color-key transparency,
// matching Interface\cursors\c_menu.bmp (whose black outline must stay opaque).
inline bool parseUncompressedBmpToRgba(const std::uint8_t* data,
                                       std::size_t size,
                                       RgbaBitmap& out,
                                       BmpColorKey colorKey = BmpColorKey::Magenta) {
    out = RgbaBitmap{};
    if (data == nullptr || size < 54u) {
        return false;
    }
    if (data[0] != 'B' || data[1] != 'M') {
        return false;
    }
    const std::uint32_t pixelOffset = authentic_bmp_detail::readU32Le(data + 10);
    const std::uint32_t dibSize = authentic_bmp_detail::readU32Le(data + 14);
    if (dibSize < 40u || 14u + static_cast<std::size_t>(dibSize) > size) {
        return false;
    }
    const std::int32_t width = authentic_bmp_detail::readI32Le(data + 18);
    const std::int32_t rawHeight = authentic_bmp_detail::readI32Le(data + 22);
    const std::uint16_t planes = authentic_bmp_detail::readU16Le(data + 26);
    const std::uint16_t bpp = authentic_bmp_detail::readU16Le(data + 28);
    const std::uint32_t compression = authentic_bmp_detail::readU32Le(data + 30);

    if (planes != 1u || compression != 0u || width <= 0 || rawHeight == 0 ||
        rawHeight == (std::numeric_limits<std::int32_t>::min)()) {
        return false;
    }
    const bool topDown = rawHeight < 0;
    const std::int32_t height = topDown ? -rawHeight : rawHeight;
    if (width > 1024 || height > 1024) {
        return false;
    }
    if (bpp != 8u && bpp != 24u && bpp != 32u) {
        return false;
    }

    const std::size_t headerEnd = 14u + static_cast<std::size_t>(dibSize);
    const std::size_t bytesPerPixel = static_cast<std::size_t>(bpp) / 8u;
    const std::size_t rowBytes = static_cast<std::size_t>(width) * bytesPerPixel;
    const std::size_t stride = (rowBytes + 3u) & ~static_cast<std::size_t>(3u);
    const std::size_t pixelBytes = stride * static_cast<std::size_t>(height);
    if (pixelOffset < headerEnd || pixelOffset > size || pixelBytes > (size - pixelOffset)) {
        return false;
    }

    const std::uint8_t* palette = data + headerEnd;
    std::size_t paletteEntries = 0u;
    if (bpp == 8u) {
        const std::uint32_t colorsUsed = authentic_bmp_detail::readU32Le(data + 46);
        if (colorsUsed > 256u) {
            return false;
        }
        paletteEntries = (colorsUsed > 0u) ? static_cast<std::size_t>(colorsUsed) : 256u;
        if (paletteEntries * 4u > (pixelOffset - headerEnd)) {
            return false;
        }
    }

    out.width = width;
    out.height = height;
    out.rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);

    for (std::int32_t y = 0; y < height; ++y) {
        const std::int32_t srcY = topDown ? y : (height - 1 - y);
        const std::uint8_t* srcRow = data + pixelOffset + static_cast<std::size_t>(srcY) * stride;
        std::uint8_t* dstRow = out.rgba.data() + static_cast<std::size_t>(y) *
                                                     static_cast<std::size_t>(width) * 4u;
        for (std::int32_t x = 0; x < width; ++x) {
            std::uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 8u) {
                const std::size_t idx = srcRow[x];
                if (idx >= paletteEntries) {
                    out = RgbaBitmap{};
                    return false;
                }
                b = palette[idx * 4u + 0u];
                g = palette[idx * 4u + 1u];
                r = palette[idx * 4u + 2u];
            } else if (bpp == 24u) {
                b = srcRow[static_cast<std::size_t>(x) * 3u + 0u];
                g = srcRow[static_cast<std::size_t>(x) * 3u + 1u];
                r = srcRow[static_cast<std::size_t>(x) * 3u + 2u];
            } else {
                b = srcRow[static_cast<std::size_t>(x) * 4u + 0u];
                g = srcRow[static_cast<std::size_t>(x) * 4u + 1u];
                r = srcRow[static_cast<std::size_t>(x) * 4u + 2u];
                a = srcRow[static_cast<std::size_t>(x) * 4u + 3u];
            }
            if ((colorKey == BmpColorKey::Magenta && r == 255u && g == 0u && b == 255u) ||
                (colorKey == BmpColorKey::Black && r == 0u && g == 0u && b == 0u)) {
                a = 0u;
            }
            dstRow[static_cast<std::size_t>(x) * 4u + 0u] = r;
            dstRow[static_cast<std::size_t>(x) * 4u + 1u] = g;
            dstRow[static_cast<std::size_t>(x) * 4u + 2u] = b;
            dstRow[static_cast<std::size_t>(x) * 4u + 3u] = a;
        }
    }
    return true;
}

inline bool loadUncompressedBmpFileToRgba(const std::filesystem::path& path,
                                          RgbaBitmap& out,
                                          BmpColorKey colorKey = BmpColorKey::Magenta) {
    out = RgbaBitmap{};
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return false;
    }
    const std::streamoff endPos = in.tellg();
    if (endPos <= 0 || endPos > 4 * 1024 * 1024) {
        return false;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(endPos));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), endPos)) {
        return false;
    }
    return parseUncompressedBmpToRgba(bytes.data(), bytes.size(), out, colorKey);
}

inline std::filesystem::path authenticMenuCursorPath(const std::filesystem::path& homeRoot) {
    return homeRoot / "2d art" / "Interface" / "cursors" / "c_menu.bmp";
}

// Resolves Interface\cursors\c_menu.bmp under either <homeRoot>/2d art/Interface/cursors/
// (installed/extracted layout) or <homeRoot>/Interface/cursors/ (2d art root).
inline std::filesystem::path resolveAuthenticMenuCursorPath(const std::filesystem::path& homeRoot) {
    if (homeRoot.empty()) {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path primary = authenticMenuCursorPath(homeRoot);
    if (std::filesystem::is_regular_file(primary, ec)) {
        return primary;
    }
    ec.clear();
    const std::filesystem::path fallback = homeRoot / "Interface" / "cursors" / "c_menu.bmp";
    if (std::filesystem::is_regular_file(fallback, ec)) {
        return fallback;
    }
    return primary;
}

// Nearest-neighbor scaler for pixel-art RGBA bitmaps (e.g. c_menu.bmp).
// Preserves crisp magenta-keyed transparency and black outlines with zero color bleed.
inline RgbaBitmap scaleRgbaBitmapNearest(const RgbaBitmap& src, float scale) {
    if (!src.valid()) {
        return RgbaBitmap{};
    }
    const float clampedScale =
        std::isfinite(scale) ? std::clamp(scale, 1.0f, 8.0f) : 1.0f;
    if (clampedScale <= 1.001f) {
        return src;
    }
    const std::int32_t dstW = std::max<std::int32_t>(
        1, static_cast<std::int32_t>(std::lround(static_cast<float>(src.width) * clampedScale)));
    const std::int32_t dstH = std::max<std::int32_t>(
        1, static_cast<std::int32_t>(std::lround(static_cast<float>(src.height) * clampedScale)));

    RgbaBitmap dst{};
    dst.width = dstW;
    dst.height = dstH;
    dst.rgba.resize(static_cast<std::size_t>(dstW) * static_cast<std::size_t>(dstH) * 4u);

    for (std::int32_t y = 0; y < dstH; ++y) {
        const std::int32_t srcY = std::min(
            src.height - 1,
            static_cast<std::int32_t>((static_cast<std::int64_t>(y) * src.height) / dstH));
        for (std::int32_t x = 0; x < dstW; ++x) {
            const std::int32_t srcX = std::min(
                src.width - 1,
                static_cast<std::int32_t>((static_cast<std::int64_t>(x) * src.width) / dstW));
            const std::size_t si =
                (static_cast<std::size_t>(srcY) * static_cast<std::size_t>(src.width) +
                 static_cast<std::size_t>(srcX)) * 4u;
            const std::size_t di =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(dstW) +
                 static_cast<std::size_t>(x)) * 4u;
            dst.rgba[di + 0u] = src.rgba[si + 0u];
            dst.rgba[di + 1u] = src.rgba[si + 1u];
            dst.rgba[di + 2u] = src.rgba[si + 2u];
            dst.rgba[di + 3u] = src.rgba[si + 3u];
        }
    }
    return dst;
}

namespace authentic_cursor_detail {

// Converts top-down RGBA8 into Windows premultiplied BGRA8 and a top-down 1bpp
// AND mask (1 = transparent where alpha == 0, 0 = opaque). Zeroing RGB on
// keyed-out pixels prevents magenta (255,0,255,0) halos/boxes under Windows
// cursor compositors while the matching AND mask preserves GDI fallback paths.
inline void toPremultipliedBgraAndMask(const RgbaBitmap& bmp,
                                       std::uint8_t* dstBgra,
                                       std::vector<std::uint8_t>& outMaskBits) {
    const std::size_t w = static_cast<std::size_t>(bmp.width);
    const std::size_t h = static_cast<std::size_t>(bmp.height);
    const std::size_t maskStride = ((w + 15u) / 16u) * 2u;
    outMaskBits.assign(maskStride * h, 0u);

    for (std::size_t y = 0; y < h; ++y) {
        std::uint8_t* maskRow = outMaskBits.data() + y * maskStride;
        for (std::size_t x = 0; x < w; ++x) {
            const std::size_t i = y * w + x;
            const std::uint8_t r = bmp.rgba[i * 4u + 0u];
            const std::uint8_t g = bmp.rgba[i * 4u + 1u];
            const std::uint8_t b = bmp.rgba[i * 4u + 2u];
            const std::uint8_t a = bmp.rgba[i * 4u + 3u];
            if (a == 0u) {
                dstBgra[i * 4u + 0u] = 0u;
                dstBgra[i * 4u + 1u] = 0u;
                dstBgra[i * 4u + 2u] = 0u;
                dstBgra[i * 4u + 3u] = 0u;
                maskRow[x >> 3] |= static_cast<std::uint8_t>(0x80u >> (x & 7u));
            } else if (a == 255u) {
                dstBgra[i * 4u + 0u] = b;
                dstBgra[i * 4u + 1u] = g;
                dstBgra[i * 4u + 2u] = r;
                dstBgra[i * 4u + 3u] = 255u;
            } else {
                const std::uint32_t alpha = a;
                dstBgra[i * 4u + 0u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(b) * alpha + 127u) / 255u);
                dstBgra[i * 4u + 1u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(g) * alpha + 127u) / 255u);
                dstBgra[i * 4u + 2u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(r) * alpha + 127u) / 255u);
                dstBgra[i * 4u + 3u] = a;
            }
        }
    }
}

} // namespace authentic_cursor_detail

#ifdef _WIN32
inline HCURSOR createWin32CursorFromRgba(const RgbaBitmap& bmp,
                                         std::uint32_t hotspotX = 0u,
                                         std::uint32_t hotspotY = 0u) noexcept {
    if (!bmp.valid()) {
        return nullptr;
    }
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = bmp.width;
    bi.bV5Height = -bmp.height; // top-down DIB
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi),
                                        DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (colorBmp == nullptr || bits == nullptr) {
        if (colorBmp != nullptr) {
            DeleteObject(colorBmp);
        }
        return nullptr;
    }

    auto* dst = static_cast<std::uint8_t*>(bits);
    std::vector<std::uint8_t> maskBits;
    try {
        authentic_cursor_detail::toPremultipliedBgraAndMask(bmp, dst, maskBits);
    } catch (...) {
        DeleteObject(colorBmp);
        return nullptr;
    }

    HBITMAP maskBmp = CreateBitmap(bmp.width, bmp.height, 1, 1, maskBits.data());
    if (maskBmp == nullptr) {
        DeleteObject(colorBmp);
        return nullptr;
    }

    ICONINFO ii{};
    ii.fIcon = FALSE;
    ii.xHotspot = (hotspotX < static_cast<std::uint32_t>(bmp.width)) ? hotspotX : 0u;
    ii.yHotspot = (hotspotY < static_cast<std::uint32_t>(bmp.height)) ? hotspotY : 0u;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HCURSOR cursor = reinterpret_cast<HCURSOR>(CreateIconIndirect(&ii));
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return cursor;
}

inline HCURSOR loadAuthenticMenuCursor(const std::filesystem::path& homeRoot,
                                       float scale = 1.0f) noexcept {
    if (homeRoot.empty()) {
        return nullptr;
    }
    try {
        RgbaBitmap bmp{};
        if (!loadUncompressedBmpFileToRgba(resolveAuthenticMenuCursorPath(homeRoot), bmp, BmpColorKey::Magenta)) {
            return nullptr;
        }
        if (scale > 1.001f) {
            bmp = scaleRgbaBitmapNearest(bmp, scale);
        }
        return createWin32CursorFromRgba(bmp, 0u, 0u);
    } catch (...) {
        return nullptr;
    }
}

inline void destroyWin32Cursor(HCURSOR& cursor) noexcept {
    if (cursor != nullptr) {
        if (GetCursor() == cursor) {
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)));
        }
        DestroyCursor(cursor);
        cursor = nullptr;
    }
}
#endif

} // namespace pp::app
