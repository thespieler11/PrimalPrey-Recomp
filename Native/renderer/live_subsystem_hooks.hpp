#pragma once
#if defined(_WIN32)
#include <windows.h>
#endif
#include <cstdlib>
#include <string>

// Concrete IGameLoopHooks adapters wiring all four merged live subsystems into
// GameLoopHookRegistry without modifying any W2-W5 adapter internals:
//
//   - hooks.appShell   (W5): pp::app::LiveGameHost + pp::app::Win32WindowAdapter
//   - hooks.menusSaves (W3): pp::ui::LiveMenuIntegration + SandboxProfileStore
//   - hooks.visuals    (W4): pp::visuals::LiveVisualsPipeline + D3D11VisualFrameBinding
//   - hooks.audioHud   (W2): pp::audio::LiveAudioHudIntegration + HudD3D11Overlay (x64 D3D11)
//
// Safe to include and step headlessly on both Win32 and x64 targets (no OS window
// is created or shown unless explicitly created by the interactive host).

#ifdef DrawState
#undef DrawState
#endif

#include "app/live_app_host.hpp"
#include "app/win32_window_adapter.hpp"
#include "audio/live_audio_hud_integration.hpp"
#include "hud/hud_d3d11_overlay.hpp"
#include "profile/sandbox_io.hpp"
#include "renderer/authentic_ui_hud.hpp"
#include "renderer/game_loop.hpp"
#include "ui/live_menu_integration.hpp"
#ifdef DrawState
#undef DrawState
#endif
#include "visuals/live_visuals_pipeline.hpp"

#include <iostream>

#ifdef DrawState
#undef DrawState
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>


namespace pp_live_save_detail {
// True for headless / smoke / diagnostic runs, which must not touch the player's real saves.
inline bool liveMenusUseScratchSaves() noexcept {
#if defined(_WIN32)
    const wchar_t* cmd = GetCommandLineW();
    if (cmd != nullptr) {
        const std::wstring c(cmd);
        for (const wchar_t* flag : {L"--smoke", L"--headless", L"--offscreen", L"--hidden"}) {
            if (c.find(flag) != std::wstring::npos) return true;
        }
    }
#endif
    return false;
}

inline std::filesystem::path liveMenusDurableSaveDir() {
    namespace fs = std::filesystem;
    std::error_code ec;
#if defined(_WIN32)
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (n > 0 && n < 32768) {
        const fs::path dir = fs::path(buf).parent_path() / "Saves";
        fs::create_directories(dir, ec);
        if (!ec) return dir;
    }
#else
    const fs::path dir = fs::current_path(ec) / "Saves";
    if (!ec) {
        fs::create_directories(dir, ec);
        if (!ec) return dir;
    }
#endif
    // Fallback: per-user data dir, still durable.
#if defined(_WIN32)
    if (const wchar_t* appdata = _wgetenv(L"APPDATA")) {
        return fs::path(appdata) / "PrimalPreyRecomp" / "Saves";
    }
#endif
    return fs::temp_directory_path() / "PrimalPreyRecompSaves";
}
} // namespace pp_live_save_detail

namespace pp {

// ============================================================================
// W5 — AppShellHook (LiveGameHost + Win32WindowAdapter)
// ============================================================================
class AppShellHook final : public IGameLoopHooks {
public:
    AppShellHook() = default;
    ~AppShellHook() override { onShutdown(); }

    AppShellHook(const AppShellHook&) = delete;
    AppShellHook& operator=(const AppShellHook&) = delete;

    void setHeadless(bool headless) noexcept { headless_ = headless; }
    void setEnableXInput(bool enable) noexcept { enableXInput_ = enable; }
    void setMergeLiveXInput(bool merge) noexcept { mergeLiveXInput_ = merge; }
    void setEnableRawMouse(bool enable) noexcept { enableRawMouse_ = enable; }
    void setAllowSprint(bool allow) noexcept {
        allowSprint_ = allow;
        if (hostInitialized_) {
            host_.setAllowSprint(allow);
        }
    }
    void setAllowScopeAim(bool allow) noexcept {
        allowScopeAim_ = allow;
        if (hostInitialized_) {
            host_.setAllowScopeAim(allow);
        }
    }

    bool onInit(const GameLoopFrameContext& ctx) override {
        pp::app::LiveGameHostConfig cfg{};
        cfg.headless = headless_;
        cfg.persistSettingsOnShutdown = false;
        cfg.enableRawMouse = enableRawMouse_ && !headless_;
        cfg.enableXInput = enableXInput_;
        cfg.enableCursorClip = !headless_;
        cfg.attachDefaultFlatField = true;
        cfg.enableDpiAwareness = !headless_;
        std::string err;
        hostInitialized_ = host_.startup(cfg, &err);
        if (!hostInitialized_) {
            lastError_ = err;
            return false;
        }
        windowAdapter_.attachHost(host_);
        if (ctx.viewportWidth > 0u && ctx.viewportHeight > 0u) {
            pp::app::DisplayConfig disp = host_.host().driver().controller().shell().display();
            disp.width = static_cast<std::int32_t>(ctx.viewportWidth);
            disp.height = static_cast<std::int32_t>(ctx.viewportHeight);
            (void)windowAdapter_.syncDisplayIfChanged(disp, false);
        }
        framesStepped_ = 0u;
        controllerConnectedCount_ = 0u;
        inputMergedFrames_ = 0u;
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (!hostInitialized_ || width == 0u || height == 0u) {
            return;
        }
        pp::app::DisplayConfig disp = host_.host().driver().controller().shell().display();
        disp.width = static_cast<std::int32_t>(width);
        disp.height = static_cast<std::int32_t>(height);
        (void)windowAdapter_.syncDisplayIfChanged(disp, false);
    }

    void onBeforeStep(GameLoopFrameContext& ctx, FieldTickInput& input) override {
        if (!hostInitialized_) {
            return;
        }
        const double dt = (std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
            ? ctx.rawDtSeconds
            : (1.0 / 60.0);
        lastFrame_ = host_.stepFrame(dt, 0.0);
        ++framesStepped_;
        if (lastFrame_.controllerConnected) {
            ++controllerConnectedCount_;
        }
        if (ctx.phase == GameLoopPhase::Playing) {
            // Forward injected or live XInput controller movement and actions.
            if (hasInjectedPad_ && injectedPad_.padConnected) {
                applyPadInputToFieldTick(injectedPad_, input);
                if (!allowSprint_) {
                    input.walk.sprint = false;
                    if (input.walk.stance == pp::input::WalkStance::Sprint) {
                        input.walk.stance = pp::input::WalkStance::Normal;
                    }
                }
                if (!allowScopeAim_) {
                    input.weapon.aimHeld = false;
                }
                ++inputMergedFrames_;
            } else if (lastFrame_.controllerConnected) {
#ifdef _WIN32
                if (enableXInput_ && mergeLiveXInput_ && !headless_) {
                    const pp::app::RawFrameInput livePad =
                        pp::app::LiveGameHost::pollWin32XInputSlot(0);
                    if (livePad.padConnected) {
                        applyPadInputToFieldTick(livePad, input);
                        if (!allowSprint_) {
                            input.walk.sprint = false;
                            if (input.walk.stance == pp::input::WalkStance::Sprint) {
                                input.walk.stance = pp::input::WalkStance::Normal;
                            }
                        }
                        if (!allowScopeAim_) {
                            input.weapon.aimHeld = false;
                        }
                    }
                }
#endif
                ++inputMergedFrames_;
            }
        }
    }

    void onShutdown() override {
        if (hostInitialized_) {
            windowAdapter_.destroy();
            (void)host_.shutdown(false);
            hostInitialized_ = false;
        }
    }

    void setExternalControllerInput(const pp::app::RawFrameInput& pad) noexcept {
        injectedPad_ = pad;
        hasInjectedPad_ = true;
        host_.setExternalControllerInput(pad);
    }

    void clearExternalControllerInput() noexcept {
        injectedPad_ = pp::app::RawFrameInput{};
        hasInjectedPad_ = false;
        host_.clearExternalControllerInput();
    }

    pp::app::LiveGameHost& host() noexcept { return host_; }
    const pp::app::LiveGameHost& host() const noexcept { return host_; }
    pp::app::Win32WindowAdapter& windowAdapter() noexcept { return windowAdapter_; }
    const pp::app::Win32WindowAdapter& windowAdapter() const noexcept { return windowAdapter_; }
    const pp::app::LiveGameHostFrameResult& lastFrame() const noexcept { return lastFrame_; }
    bool isInitialized() const noexcept { return hostInitialized_; }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t controllerConnectedCount() const noexcept { return controllerConnectedCount_; }
    std::uint64_t inputMergedFrames() const noexcept { return inputMergedFrames_; }
    const std::string& lastError() const noexcept { return lastError_; }

private:
    static void applyPadInputToFieldTick(const pp::app::RawFrameInput& pad,
                                         FieldTickInput& input) noexcept {
        input.walk.forward = std::clamp(input.walk.forward + pad.moveStickY, -1.0f, 1.0f);
        input.walk.right = std::clamp(input.walk.right + pad.moveStickX, -1.0f, 1.0f);
        input.walk.lookRight = std::clamp(input.walk.lookRight + pad.lookStickX, -1.0f, 1.0f);
        input.walk.lookUp = std::clamp(input.walk.lookUp + pad.lookStickY, -1.0f, 1.0f);
        input.walk.lookYawDeltaRad += pad.lookStickX * 0.05f;
        input.walk.lookPitchDeltaRad += pad.lookStickY * 0.04f;
        if (pad.hasPad(pp::app::AppPadBtn::East)) {
            input.walk.crouch = true;
        }
        if (pad.hasPad(pp::app::AppPadBtn::L3) && !input.walk.crouch) {
            input.walk.sprint = true;
        }
        if (pad.hasPad(pp::app::AppPadBtn::RT)) {
            input.weapon.fireHeld = true;
        }
        if (pad.hasPad(pp::app::AppPadBtn::LT)) {
            input.weapon.aimHeld = true;
        }
        if (pad.hasPad(pp::app::AppPadBtn::West)) {
            input.weapon.reloadHeld = true;
        }
    }

    pp::app::LiveGameHost host_{};
    pp::app::Win32WindowAdapter windowAdapter_{};
    pp::app::LiveGameHostFrameResult lastFrame_{};
    pp::app::RawFrameInput injectedPad_{};
    bool hasInjectedPad_ = false;
    bool headless_ = true;
    bool enableXInput_ = true;
    bool mergeLiveXInput_ = true;
    bool enableRawMouse_ = true;
    bool hostInitialized_ = false;
    bool allowSprint_ = true;
    bool allowScopeAim_ = true;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t controllerConnectedCount_ = 0u;
    std::uint64_t inputMergedFrames_ = 0u;
    std::string lastError_;
};

// ============================================================================
// W3 — MenusSavesHook (LiveMenuIntegration + SandboxProfileStore + D3D11 menu rasterizer)
// ============================================================================
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
namespace detail {

inline pp::hud::HudOverlayColor uiColorToHud(const pp::ui::UiColor& c) noexcept {
    return pp::hud::HudOverlayColor{
        static_cast<float>(c.r) / 255.0f,
        static_cast<float>(c.g) / 255.0f,
        static_cast<float>(c.b) / 255.0f,
        static_cast<float>(c.a) / 255.0f,
    };
}

inline void pushUiQuad(pp::hud::HudOverlayDrawList& out,
                       float x, float y, float w, float h,
                       const pp::hud::HudOverlayColor& color,
                       std::int32_t layer,
                       std::string label = {}) {
    if (w <= 0.0f || h <= 0.0f || color.a <= 0.0f) {
        return;
    }
    const float vw = (out.viewportWidth > 0.0f) ? out.viewportWidth : 1280.0f;
    const float vh = (out.viewportHeight > 0.0f) ? out.viewportHeight : 720.0f;
    pp::hud::HudOverlayQuad q{};
    q.x = x;
    q.y = y;
    q.width = w;
    q.height = h;
    q.ndcMinX = x * (2.0f / vw) - 1.0f;
    q.ndcMaxX = (x + w) * (2.0f / vw) - 1.0f;
    q.ndcMaxY = 1.0f - y * (2.0f / vh);
    q.ndcMinY = 1.0f - (y + h) * (2.0f / vh);
    q.layer = layer;
    q.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
    q.category = label.empty() ? pp::hud::HudOverlayCategory::Other
                               : pp::hud::HudOverlayCategory::HudText;
    q.color = color;
    q.spriteTint = color;
    q.label = std::move(label);
    if (q.category == pp::hud::HudOverlayCategory::HudText) {
        ++out.textQuadCount;
    }
    out.quads.push_back(std::move(q));
}

inline void pushUiBorder(pp::hud::HudOverlayDrawList& out,
                         float x, float y, float w, float h,
                         float thickness,
                         const pp::hud::HudOverlayColor& color,
                         std::int32_t layer) {
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f || color.a <= 0.0f) {
        return;
    }
    pushUiQuad(out, x, y, w, thickness, color, layer);
    pushUiQuad(out, x, y + h - thickness, w, thickness, color, layer);
    pushUiQuad(out, x, y + thickness, thickness, std::max(0.0f, h - 2.0f * thickness), color, layer);
    pushUiQuad(out, x + w - thickness, y + thickness, thickness, std::max(0.0f, h - 2.0f * thickness), color, layer);
}

inline void pushUiTextTight(pp::hud::HudOverlayDrawList& out,
                            const pp::ui::UiRect& rect,
                            const std::string& text,
                            float fontSize,
                            const pp::hud::HudOverlayColor& color,
                            std::int32_t layer,
                            bool centerHorizontally = false) {
    if (text.empty() || color.a <= 0.0f) {
        return;
    }
    std::size_t maxCols = 0u;
    std::size_t lines = 0u;
    std::size_t start = 0u;
    for (std::size_t i = 0u; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            std::size_t len = i - start;
            if (len > 0u && text[i - 1u] == '\r') {
                --len;
            }
            maxCols = std::max(maxCols, len);
            ++lines;
            start = i + 1u;
        }
    }
    if (maxCols == 0u || lines == 0u) {
        return;
    }
    const float fs = (fontSize > 0.0f) ? fontSize : 14.0f;
    const float charW = std::max(6.0f, fs * 0.56f);
    const float lineH = std::max(10.0f, fs * 1.05f);
    const float desiredW = static_cast<float>(maxCols) * charW;
    const float desiredH = static_cast<float>(lines) * lineH;
    const float drawW = (rect.w > 0.0f) ? std::min(rect.w, desiredW) : desiredW;
    const float drawH = (rect.h > 0.0f) ? std::min(rect.h, desiredH) : desiredH;
    const float drawX = centerHorizontally
        ? (rect.x + std::max(0.0f, (rect.w - drawW) * 0.5f))
        : rect.x;
    const float drawY = rect.y + std::max(0.0f, (rect.h - drawH) * 0.5f);
    pushUiQuad(out, drawX, drawY, drawW, drawH, color, layer, text);
}

inline pp::hud::HudOverlayDrawList buildHudDrawListFromUi(const pp::ui::UiDrawList& ui) {
    pp::hud::HudOverlayDrawList out{};
    out.viewportWidth = (ui.viewportW > 0.0f) ? ui.viewportW : 1280.0f;
    out.viewportHeight = (ui.viewportH > 0.0f) ? ui.viewportH : 720.0f;
    out.quads.reserve(ui.primitives.size() * 2u);

    std::int32_t layer = 100;
    for (const pp::ui::UiDrawPrimitive& p : ui.primitives) {
        auto fill = uiColorToHud(p.color);
        const auto border = uiColorToHud(p.borderColor);
        const bool isFullScreenBackdrop =
            p.rect.w >= out.viewportWidth * 0.98f &&
            p.rect.h >= out.viewportHeight * 0.98f;
        const float borderThickness = (p.focused || p.hovered) ? 2.0f : 1.0f;
        switch (p.kind) {
            case pp::ui::UiPrimitiveKind::FilledRect:
                if (isFullScreenBackdrop) {
                    // Keep full-screen menu backdrop translucent so the live 3D world
                    // stays visible behind the menu chrome.
                    fill.a = std::min(fill.a, 0.58f);
                }
                pushUiQuad(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, fill, layer);
                if (!isFullScreenBackdrop && border.a > 0.0f) {
                    pushUiBorder(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, borderThickness, border, layer + 1);
                }
                break;
            case pp::ui::UiPrimitiveKind::StrokedRect:
                pushUiBorder(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, borderThickness,
                             (border.a > 0.0f) ? border : fill, layer);
                break;
            case pp::ui::UiPrimitiveKind::Badge:
                pushUiQuad(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, fill, layer);
                if (border.a > 0.0f) {
                    pushUiBorder(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, 1.0f, border, layer + 1);
                }
                if (!p.text.empty()) {
                    const pp::hud::HudOverlayColor txtCol =
                        (border.a > 0.0f) ? border : pp::hud::HudOverlayColor{0.96f, 0.96f, 0.94f, 1.0f};
                    pushUiTextTight(out, p.rect, p.text, p.fontSize, txtCol, layer + 2, true);
                }
                break;
            case pp::ui::UiPrimitiveKind::SliderBar: {
                const pp::hud::HudOverlayColor trackBg{0.10f, 0.14f, 0.12f, 0.92f};
                pushUiQuad(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, trackBg, layer);
                const float prog = std::clamp(p.progress, 0.0f, 1.0f);
                pushUiQuad(out, p.rect.x, p.rect.y, p.rect.w * prog, p.rect.h, fill, layer + 1);
                if (border.a > 0.0f) {
                    pushUiBorder(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, 1.0f, border, layer + 2);
                }
                break;
            }
            case pp::ui::UiPrimitiveKind::ImageQuad: {
                const float imgAlpha = isFullScreenBackdrop
                    ? std::min(0.28f, fill.a)
                    : std::min(0.65f, fill.a);
                const pp::hud::HudOverlayColor imgCol{
                    fill.r * 0.55f, fill.g * 0.60f, fill.b * 0.55f,
                    imgAlpha,
                };
                pushUiQuad(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, imgCol, layer);
                if (!isFullScreenBackdrop && border.a > 0.0f) {
                    pushUiBorder(out, p.rect.x, p.rect.y, p.rect.w, p.rect.h, 1.0f, border, layer + 1);
                }
                break;
            }
            case pp::ui::UiPrimitiveKind::Text:
                pushUiTextTight(out, p.rect, p.text, p.fontSize, fill, layer + 1, false);
                break;
        }
        layer += 4;
    }
    return out;
}

inline void appendFirstPersonViewmodelQuads(
    pp::hud::HudOverlayDrawList& out,
    const pp::visuals::LiveViewmodelTransform& vm,
    bool aiming) {
    const float vw = (out.viewportWidth > 0.0f) ? out.viewportWidth : 1280.0f;
    const float vh = (out.viewportHeight > 0.0f) ? out.viewportHeight : 720.0f;
    const float scale = std::min(vw / 1280.0f, vh / 720.0f);
    if (scale <= 0.0f) {
        return;
    }

    // Sway, recoil, reload dip, and ADS shift mapped into screen space.
    const float swayX = std::clamp(vm.offsetLocal[0], -0.25f, 0.25f) * 320.0f * scale;
    const float bobY = std::clamp(-vm.offsetLocal[1], -0.25f, 0.25f) * 320.0f * scale;
    const float recoilKickY = std::clamp(-vm.pitchRad, -0.30f, 0.30f) * 180.0f * scale;
    const float recoilKickX = std::clamp(vm.offsetLocal[2], -0.25f, 0.25f) * 120.0f * scale;

    const float baseX = (aiming ? (vw * 0.50f) : (vw * 0.71f)) + swayX + recoilKickX;
    const float baseY = (aiming ? (vh * 0.69f) : (vh * 0.74f)) + bobY + recoilKickY;

    const pp::hud::HudOverlayColor stockDark{0.26f, 0.16f, 0.09f, 0.98f};
    const pp::hud::HudOverlayColor stockHi{0.39f, 0.24f, 0.13f, 0.98f};
    const pp::hud::HudOverlayColor steelDark{0.14f, 0.16f, 0.18f, 0.98f};
    const pp::hud::HudOverlayColor steelMid{0.24f, 0.27f, 0.30f, 0.98f};
    const pp::hud::HudOverlayColor steelHi{0.42f, 0.46f, 0.50f, 0.96f};
    const pp::hud::HudOverlayColor brassAccent{0.72f, 0.58f, 0.24f, 0.96f};

    constexpr std::int32_t kBaseLayer = 10;
    // Buttstock sloping down-right
    pushUiQuad(out, baseX + 58.0f * scale, baseY + 56.0f * scale, 180.0f * scale, 96.0f * scale, stockDark, kBaseLayer);
    pushUiQuad(out, baseX + 64.0f * scale, baseY + 58.0f * scale, 168.0f * scale, 22.0f * scale, stockHi, kBaseLayer + 1);
    // Forend / handguard
    pushUiQuad(out, baseX - 96.0f * scale, baseY + 26.0f * scale, 128.0f * scale, 34.0f * scale, stockDark, kBaseLayer + 2);
    pushUiQuad(out, baseX - 92.0f * scale, baseY + 28.0f * scale, 120.0f * scale, 10.0f * scale, stockHi, kBaseLayer + 3);
    // Receiver body
    pushUiQuad(out, baseX - 24.0f * scale, baseY + 12.0f * scale, 118.0f * scale, 48.0f * scale, steelDark, kBaseLayer + 4);
    pushUiQuad(out, baseX - 18.0f * scale, baseY + 16.0f * scale, 106.0f * scale, 12.0f * scale, steelMid, kBaseLayer + 5);
    pushUiQuad(out, baseX + 22.0f * scale, baseY + 20.0f * scale, 24.0f * scale, 8.0f * scale, brassAccent, kBaseLayer + 6);
    // Scope rail & optic tube
    pushUiQuad(out, baseX - 12.0f * scale, baseY - 4.0f * scale, 82.0f * scale, 16.0f * scale, steelDark, kBaseLayer + 7);
    pushUiQuad(out, baseX - 28.0f * scale, baseY - 22.0f * scale, 116.0f * scale, 22.0f * scale, steelMid, kBaseLayer + 8);
    pushUiQuad(out, baseX - 24.0f * scale, baseY - 19.0f * scale, 108.0f * scale, 5.0f * scale, steelHi, kBaseLayer + 9);
    // Barrel extending toward screen center
    pushUiQuad(out, baseX - 168.0f * scale, baseY + 16.0f * scale, 148.0f * scale, 14.0f * scale, steelDark, kBaseLayer + 10);
    pushUiQuad(out, baseX - 166.0f * scale, baseY + 18.0f * scale, 144.0f * scale, 4.0f * scale, steelHi, kBaseLayer + 11);
    // Front sight post
    pushUiQuad(out, baseX - 164.0f * scale, baseY + 6.0f * scale, 8.0f * scale, 12.0f * scale, steelMid, kBaseLayer + 12);
}

} // namespace detail
#endif

class MenusSavesHook final : public IGameLoopHooks {
public:
    MenusSavesHook() = default;
    ~MenusSavesHook() override { onShutdown(); }

    MenusSavesHook(const MenusSavesHook&) = delete;
    MenusSavesHook& operator=(const MenusSavesHook&) = delete;

    // Optional caller-supplied sandbox directory. If empty, a unique directory
    // under std::filesystem::temp_directory_path() is created and cleaned up on shutdown.
    void setSandboxDirectory(std::filesystem::path dir) {
        customSandboxDir_ = std::move(dir);
    }

    void setHomeAssetPath(std::filesystem::path homePath) {
        homeAssetPath_ = std::move(homePath);
    }

    // Optional caller-supplied career catalog (loaded from real Missions/Projectiles/Equip SSS).
    // When unset, makeDefaultSyntheticCatalog() is used.
    void setCatalog(pp::ui::CareerCatalog catalog) {
        customCatalog_ = std::move(catalog);
        hasCustomCatalog_ = true;
    }

    // When true (e.g. bare --headless-frames starting directly in Playing),
    // do not draw the un-entered menu chrome over an active Playing frame.
    void setSuppressMenuWhenDirectPlay(bool suppress) noexcept {
        suppressMenuWhenDirectPlay_ = suppress;
    }

    static pp::ui::CareerCatalog makeDefaultSyntheticCatalog() {
        pp::MissionScript ms{};
        pp::MissionSpec m{};
        m.objectName = "Hunt_TRex_01";
        m.displayName = "Tyrannosaur Hunt";
        m.mapName = "cretaceous13.zon";
        m.missionRank = 1;
        m.resolvedFields["episode"] = "1";
        m.resolvedFields["pay"] = "5000";
        m.resolvedFields["name"] = "Tyrannosaur Hunt";
        ms.missions.push_back(std::move(m));

        pp::ProjectileScript ps{};
        {
            pp::ProjectileSpec rifle{};
            rifle.id = "RifleProj";
            rifle.ui.hasUiMetadata = true;
            rifle.ui.displayName = "Rifle";
            rifle.ui.price = 12000;
            rifle.ui.baseEpisode = 1;
            rifle.ui.subEpisode = 1;
            ps.projectiles.push_back(std::move(rifle));

            pp::ProjectileSpec shotgun{};
            shotgun.id = "ShotgunProj";
            shotgun.ui.hasUiMetadata = true;
            shotgun.ui.displayName = "Shotgun";
            shotgun.ui.price = 0;
            shotgun.ui.baseEpisode = 1;
            shotgun.ui.subEpisode = 1;
            ps.projectiles.push_back(std::move(shotgun));
        }

        pp::EquipmentScript es{};
        {
            pp::EquipmentSpec binocs{};
            binocs.id = "Binoculars";
            binocs.kind = pp::EquipmentKind::Binoculars;
            binocs.isOptics = true;
            binocs.ui.displayName = "Binoculars";
            binocs.ui.price = 0;
            binocs.ui.baseEpisode = 1;
            binocs.ui.subEpisode = 1;
            es.items.push_back(std::move(binocs));

            pp::EquipmentSpec callBox{};
            callBox.id = "CallBox";
            callBox.kind = pp::EquipmentKind::CallBox;
            callBox.emitsDinoCall = true;
            callBox.ui.displayName = "Call Box";
            callBox.ui.price = 1500;
            callBox.ui.baseEpisode = 1;
            callBox.ui.subEpisode = 1;
            es.items.push_back(std::move(callBox));
        }
        return pp::ui::CareerCatalog::build(ms, ps, es, nullptr);
    }

    bool onInit(const GameLoopFrameContext& ctx) override {
        try {
            if (!customSandboxDir_.empty()) {
                sandboxDir_ = customSandboxDir_;
                ownsTempSandbox_ = false;
            } else if (::pp_live_save_detail::liveMenusUseScratchSaves()) {
                // Headless / --smoke / test runs stay isolated in a scratch dir deleted on exit.
                const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
                sandboxDir_ = std::filesystem::temp_directory_path() /
                              ("pp_native_live_sandbox_" + std::to_string(stamp));
                ownsTempSandbox_ = true;
            } else {
                // Interactive play: durable Saves/ folder next to the executable so hunter
                // profiles and user settings survive quitting the game.
                sandboxDir_ = ::pp_live_save_detail::liveMenusDurableSaveDir();
                ownsTempSandbox_ = false;
            }
            std::filesystem::create_directories(sandboxDir_);
            const pp::profile::SandboxRoot root = pp::profile::SandboxRoot::fromPath(sandboxDir_);
            store_ = std::make_unique<pp::profile::SandboxProfileStore>(root);
            catalog_ = hasCustomCatalog_ ? customCatalog_ : makeDefaultSyntheticCatalog();
            menu_ = std::make_unique<pp::ui::LiveMenuIntegration>(
                *store_, catalog_, nullptr, nullptr, nullptr, false);
            menu_->syncNavigation();

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
            if (ctx.d3dDevice != nullptr) {
                auto* dev = static_cast<ID3D11Device*>(ctx.d3dDevice);
                if (!homeAssetPath_.empty()) {
                    (void)authenticUi_.initialize(dev, homeAssetPath_);
                }
                if (SUCCEEDED(menuOverlay_.initialize(dev))) {
                    menuOverlay_.setSkipUntexturedTextQuads(false);
                    menuOverlay_.setRenderTextGlyphs(true);
                    menuOverlay_.setTextBackdrop(false);
                    menuOverlayInitialized_ = true;
                }
            }
#endif

            const float w = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
            const float h = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
            lastDrawList_ = menu_->buildDrawList(w, h);
            menuDrawsSubmitted_ = 0u;
            menuDrawsRejected_ = 0u;
            lastAuthenticQuadsSubmitted_ = 0u;
            lastAuthenticQuadsRejected_ = 0u;
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
            lastAuthenticSubmitHr_ = S_OK;
#endif
            lastMenuQuadCount_ = 0u;
            initialized_ = true;
            return true;
        } catch (const std::exception& e) {
            lastError_ = e.what();
            initialized_ = false;
            return false;
        }
    }

    void onBeforeStep(GameLoopFrameContext& ctx, FieldTickInput& /*input*/) override {
        if (!initialized_ || !menu_) {
            return;
        }
        syncPhaseToMenu(ctx.phase);
    }

    void onRenderOverlay(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !menu_) {
            return;
        }
        const float w = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
        const float h = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
        lastDrawList_ = menu_->buildDrawList(w, h);
        ++overlayFrames_;
        lastPrimitiveCount_ = lastDrawList_.primitives.size();

#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        const bool inTrophyGalleryPlaying =
            authenticUi_.isTrophyGalleryMode() && (ctx.phase == GameLoopPhase::Playing);
        const bool shouldDrawMenu =
            suppressMenuWhenDirectPlay_
                ? ((ctx.phase != GameLoopPhase::Playing) ||
                   menu_->isPauseMenuOpen() ||
                   menu_->isSettingsOpen())
                : ((!menu_->isInLiveHunt() && !inTrophyGalleryPlaying) ||
                   (ctx.phase != GameLoopPhase::Playing) ||
                   menu_->isPauseMenuOpen() ||
                   menu_->isSettingsOpen());
        const bool tabDialogNow = authenticUi_.isTabMissionDialogOpen();
        const bool missionStartDialogNow = !authenticUi_.isTrophyGalleryMode() &&
            ctx.lastTick != nullptr && ctx.lastTick->sim.elapsedSeconds >= 0.0 &&
            ctx.lastTick->sim.elapsedSeconds < 5.0; // PrimalPrey.exe 0x0046F96B: 0x1388 = 5000 ms
        const auto* fieldDialog = !shouldDrawMenu && ctx.phase == GameLoopPhase::Playing &&
            ctx.lastTick && (ctx.lastTick->sim.inspectingDownedAnimal || ctx.lastTick->sim.extractionReady ||
                             ctx.lastTick->sim.showPortalPrompt || tabDialogNow || missionStartDialogNow) &&
            authenticUi_.isReady() ? &ctx.lastTick->sim : nullptr;
        const bool shouldDrawTsuOverlay = !shouldDrawMenu && ctx.phase == GameLoopPhase::Playing &&
            (authenticUi_.isTsuDeviceVisible() || authenticUi_.isMissionOverDialogOpen() || tabDialogNow ||
             authenticUi_.isTrophyKioskOpen() ||
             (authenticUi_.isTrophyGalleryMode() && (authenticUi_.trophySignPrompt().active || authenticUi_.isTrophyPrizeDialogActive()))) &&
            authenticUi_.isReady();
        if ((shouldDrawMenu || fieldDialog || shouldDrawTsuOverlay) &&
            ctx.rendererSubmitter != nullptr &&
            ctx.backBufferRtv != nullptr &&
            ctx.viewportWidth > 0u &&
            ctx.viewportHeight > 0u) {
            auto* submitter = static_cast<pp::d3d11::ProductionD3D11Submitter*>(ctx.rendererSubmitter);
            auto* rtv = static_cast<ID3D11RenderTargetView*>(ctx.backBufferRtv);
            if (authenticUi_.isReady()) {
                if (menu_->currentScreen() != pp::ui::ScreenId::ProfileSelect &&
                    authenticUi_.isConfirmDeleteHunterOpen()) {
                    authenticUi_.setConfirmDeleteHunterOpen(false);
                }
                if (menu_->currentScreen() != pp::ui::ScreenId::MainMenu &&
                    authenticUi_.isQuickExitDialogOpen()) {
                    authenticUi_.setQuickExitDialogOpen(false);
                }
                // Render authentic original Primal Prey 640x480 screens.scr UI & fonts.
                pp::authentic::AuthenticUiRenderer::setSettingsRowCount(countSettingsRows(*menu_));
                const HRESULT uiHr =
                    authenticUi_.render(*submitter, rtv, w, h, *menu_, lastDrawList_, &catalog_, fieldDialog);
                lastAuthenticQuadsSubmitted_ = authenticUi_.lastSubmittedQuads();
                lastAuthenticQuadsRejected_ = authenticUi_.lastRejectedQuads();
                lastAuthenticSubmitHr_ = uiHr;
                if (SUCCEEDED(uiHr) && lastAuthenticQuadsSubmitted_ > 0u) {
                    ++menuDrawsSubmitted_;
                    lastMenuQuadCount_ = static_cast<std::size_t>(lastAuthenticQuadsSubmitted_);
                } else {
                    ++menuDrawsRejected_;
                    lastMenuQuadCount_ = 0u;
                    if (FAILED(uiHr)) {
                        lastError_ = "authenticUi_.render failed";
                    }
                }
            } else if (menuOverlayInitialized_ && !lastDrawList_.primitives.empty()) {
                const pp::hud::HudOverlayDrawList hudDl = detail::buildHudDrawListFromUi(lastDrawList_);
                lastMenuQuadCount_ = hudDl.quads.size();
                if (!hudDl.quads.empty()) {
                    const HRESULT ovHr = menuOverlay_.draw(*submitter, rtv, w, h, hudDl);
                    if (SUCCEEDED(ovHr)) {
                        ++menuDrawsSubmitted_;
                    } else {
                        ++menuDrawsRejected_;
                    }
                }
            }
        }
#endif
    }

    void onShutdown() override {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.shutdown();
        if (menuOverlayInitialized_) {
            menuOverlay_.shutdown();
            menuOverlayInitialized_ = false;
        }
#endif
        menu_.reset();
        store_.reset();
        if (ownsTempSandbox_ && !sandboxDir_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(sandboxDir_, ec);
            ownsTempSandbox_ = false;
        }
        initialized_ = false;
    }

    void syncPhaseToMenu(GameLoopPhase phase) {
        if (!menu_ || menu_->isSettingsOpen()) {
            return;
        }
        if (phase == GameLoopPhase::Paused) {
            if (!menu_->isPauseMenuOpen() && (menu_->currentScreen() == pp::ui::ScreenId::InHunt || authenticUi_.isTrophyGalleryMode())) {
                (void)menu_->openPauseMenu();
            }
        } else if (phase == GameLoopPhase::Playing) {
            if (menu_->isPauseMenuOpen()) {
                (void)menu_->resumeHunt();
            }
        }
    }

    pp::ui::LiveMenuIntegration* menu() noexcept { return menu_.get(); }
    const pp::ui::LiveMenuIntegration* menu() const noexcept { return menu_.get(); }
    const pp::ui::CareerCatalog& catalog() const noexcept { return catalog_; }
    const pp::ui::UiDrawList& lastDrawList() const noexcept { return lastDrawList_; }
    pp::ui::ScreenId currentScreen() const noexcept {
        return menu_ ? menu_->currentScreen() : pp::ui::ScreenId::MainMenu;
    }
    bool isInitialized() const noexcept { return initialized_; }
    bool isMenuOverlayInitialized() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return menuOverlayInitialized_;
#else
        return false;
#endif
    }
    bool isAuthenticUiReady() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isReady();
#else
        return false;
#endif
    }
    bool hasAuthenticCursor() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.hasCursorTexture();
#else
        return false;
#endif
    }
    void setMenuMousePos(float px, float py) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setMousePos(px, py);
#else
        (void)px;
        (void)py;
#endif
    }
    void notifyKeyboardNavigation() noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.notifyKeyboardNavigation();
#endif
    }
    void setDrawSoftwareCursor(bool enabled) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setDrawSoftwareCursor(enabled);
#else
        (void)enabled;
#endif
    }
    void setLoadoutTab(int tab) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setLoadoutTab(tab);
#else
        (void)tab;
#endif
    }
    int loadoutTab() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.loadoutTab();
#else
        return 0;
#endif
    }
    void setLoadoutCursorRow(int row) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setLoadoutCursorRow(row);
#else
        (void)row;
#endif
    }
    int loadoutCursorRow() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.loadoutCursorRow();
#else
        return 0;
#endif
    }
    void setLoadoutFocusHunt(bool focusHunt) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setLoadoutFocusHunt(focusHunt);
#else
        (void)focusHunt;
#endif
    }
    bool loadoutFocusHunt() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.loadoutFocusHunt();
#else
        return false;
#endif
    }
    std::string lastLoadoutInfoItemId() const {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.lastLoadoutInfoItemId();
#else
        return {};
#endif
    }
    int lastLoadoutInfoTab() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.lastLoadoutInfoTab();
#else
        return 0;
#endif
    }
    std::vector<std::string> authenticUiTextureEntries() const {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.loadedTextureEntries();
#else
        return {};
#endif
    }
    void setConfirmDeleteHunterOpen(bool open) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setConfirmDeleteHunterOpen(open);
#else
        (void)open;
#endif
    }
    bool isConfirmDeleteHunterOpen() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isConfirmDeleteHunterOpen();
#else
        return false;
#endif
    }
    void setQuickExitDialogOpen(bool open) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setQuickExitDialogOpen(open);
#else
        (void)open;
#endif
    }
    void setMappingDeviceOpen(bool open) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setMappingDeviceOpen(open);
#else
        (void)open;
#endif
    }
    void setTsuAnimProgress(float deviceRise01, bool beamActive) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setTsuAnimProgress(deviceRise01, beamActive);
#else
        (void)deviceRise01; (void)beamActive;
#endif
    }
    void setTsuEditorOverlay(std::vector<std::string> lines, int highlightLine = -1) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setTsuEditorOverlay(std::move(lines), highlightLine);
#else
        (void)lines; (void)highlightLine;
#endif
    }
    void setTabMissionDialogOpen(bool open) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setTabMissionDialogOpen(open);
#else
        (void)open;
#endif
    }
    void setTrophyGalleryMode(bool active) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setTrophyGalleryMode(active);
#else
        (void)active;
#endif
    }
    bool isTrophyGalleryMode() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isTrophyGalleryMode();
#else
        return false;
#endif
    }
    void setTrophySignPrompt(bool active,
                             std::string speciesName,
                             std::string maleInfo,
                             std::string femaleInfo) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        pp::authentic::AuthenticUiRenderer::TrophySignPromptState st{};
        st.active = active;
        st.speciesName = std::move(speciesName);
        st.maleInfo = std::move(maleInfo);
        st.femaleInfo = std::move(femaleInfo);
        authenticUi_.setTrophySignPrompt(std::move(st));
#else
        (void)active; (void)speciesName; (void)maleInfo; (void)femaleInfo;
#endif
    }
    void setTrophyKioskState(bool open,
                             std::string speciesName = {},
                             std::string description = {},
                             bool hasMale = false,
                             int maleBest = 0,
                             int maleMax = 0,
                             bool hasFemale = false,
                             int femaleBest = 0,
                             int femaleMax = 0) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        pp::authentic::AuthenticUiRenderer::TrophyKioskState ks{};
        ks.open = open;
        ks.speciesName = std::move(speciesName);
        ks.description = std::move(description);
        ks.hasMaleTrophy = hasMale;
        ks.maleBestWeight = maleBest;
        ks.maleMaxWeight = maleMax;
        ks.hasFemaleTrophy = hasFemale;
        ks.femaleBestWeight = femaleBest;
        ks.femaleMaxWeight = femaleMax;
        authenticUi_.setTrophyKioskState(std::move(ks));
#else
        (void)open; (void)speciesName; (void)description;
        (void)hasMale; (void)maleBest; (void)maleMax;
        (void)hasFemale; (void)femaleBest; (void)femaleMax;
#endif
    }
    bool isTrophyKioskOpen() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isTrophyKioskOpen();
#else
        return false;
#endif
    }
    void showFieldInfoPopup(std::string title,
                            std::string line1,
                            std::string line2,
                            double durationSec = 5.0,
                            bool bannerOnly = false) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.showFieldInfoPopup(
            std::move(title), std::move(line1), std::move(line2), durationSec, bannerOnly);
#else
        (void)title; (void)line1; (void)line2; (void)durationSec; (void)bannerOnly;
#endif
    }
    void setFieldHudTelemetry(double timeRemainingSec,
                              std::string callBoxSpecies,
                              std::string binocSpottedText) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setFieldHudTelemetry(
            timeRemainingSec, std::move(callBoxSpecies), std::move(binocSpottedText));
#else
        (void)timeRemainingSec; (void)callBoxSpecies; (void)binocSpottedText;
#endif
    }
    void clearFieldInfoPopup() {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.clearFieldInfoPopup();
#endif
    }
    void setMissionOverDialog(pp::authentic::MissionOverDialogKind kind, std::string detail = {}) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setMissionOverDialog(kind, std::move(detail));
#else
        (void)kind;
        (void)detail;
#endif
    }
    void setMissionOverDialogOpen(bool open, bool incompletePortalExit = false) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setMissionOverDialogOpen(open, incompletePortalExit);
#else
        (void)open;
        (void)incompletePortalExit;
#endif
    }
    bool isMissionOverDialogOpen() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isMissionOverDialogOpen();
#else
        return false;
#endif
    }
    bool isQuickExitDialogOpen() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.isQuickExitDialogOpen();
#else
        return false;
#endif
    }
    void setModalFocusYes(bool focusYes) noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        authenticUi_.setModalFocusYes(focusYes);
#else
        (void)focusYes;
#endif
    }
    bool modalFocusYes() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.modalFocusYes();
#else
        return false;
#endif
    }
    bool confirmDeleteActiveHunter() {
        setConfirmDeleteHunterOpen(false);
        if (!store_ || !menu_) return false;
        const auto& active = menu_->flow().activeProfile();
        if (!active.has_value() || active->name.empty()) return false;
        const std::string targetName = active->name;
        bool deleted = false;
        try {
            deleted = store_->deleteProfile(targetName);
        } catch (...) {
            deleted = false;
        }
        menu_ = std::make_unique<pp::ui::LiveMenuIntegration>(
            *store_, catalog_, nullptr, nullptr, nullptr, false);
        (void)menu_->openProfileSelect();
        menu_->syncNavigation();
        return deleted;
    }
    static int countSettingsRows(const pp::ui::LiveMenuIntegration& menu) {
        if (!menu.isSettingsOpen()) return 17;
        int rows = 0;
        for (const auto& item : menu.navigator().items()) {
            if (item.id != "apply_settings" && item.id != "apply" && item.id != "save_settings" &&
                item.id != "back" && item.id != "cancel") {
                ++rows;
            }
        }
        return rows;
    }
    bool hitTestAuthenticMenu(float px, float py, float vw, float vh,
                              std::string& outId, int& outIndex) const {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (!menu_ || !authenticUi_.isReady()) return false;
        pp::authentic::AuthenticUiRenderer::setSettingsRowCount(countSettingsRows(*menu_));
        return pp::authentic::AuthenticUiRenderer::hitTestButton(
            menu_->currentScreen(), menu_->isPauseMenuOpen(), menu_->isSettingsOpen(),
            px, py, vw, vh, outId, outIndex,
            authenticUi_.isConfirmDeleteHunterOpen(),
            authenticUi_.isQuickExitDialogOpen());
#else
        (void)px;
        (void)py;
        (void)vw;
        (void)vh;
        outId.clear();
        outIndex = -1;
        return false;
#endif
    }
    std::size_t authenticUiTextureCount() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return authenticUi_.loadedTextureCount();
#else
        return 0u;
#endif
    }
    std::uint64_t overlayFrames() const noexcept { return overlayFrames_; }
    std::uint64_t menuDrawsSubmitted() const noexcept { return menuDrawsSubmitted_; }
    std::uint64_t menuDrawsRejected() const noexcept { return menuDrawsRejected_; }
    std::uint64_t lastAuthenticQuadsSubmitted() const noexcept { return lastAuthenticQuadsSubmitted_; }
    std::uint64_t lastAuthenticQuadsRejected() const noexcept { return lastAuthenticQuadsRejected_; }
#if defined(_WIN32)
    HRESULT lastAuthenticSubmitHr() const noexcept {
#if defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return lastAuthenticSubmitHr_;
#else
        return S_OK;
#endif
    }
#else
    std::int32_t lastAuthenticSubmitHr() const noexcept { return 0; }
#endif
    std::size_t lastPrimitiveCount() const noexcept { return lastPrimitiveCount_; }
    std::size_t lastMenuQuadCount() const noexcept { return lastMenuQuadCount_; }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::filesystem::path& sandboxDir() const noexcept { return sandboxDir_; }

private:
    std::filesystem::path homeAssetPath_;
    std::filesystem::path customSandboxDir_;
    std::filesystem::path sandboxDir_;
    bool ownsTempSandbox_ = false;
    std::unique_ptr<pp::profile::SandboxProfileStore> store_;
    pp::ui::CareerCatalog customCatalog_{};
    bool hasCustomCatalog_ = false;
    pp::ui::CareerCatalog catalog_{};
    std::unique_ptr<pp::ui::LiveMenuIntegration> menu_;
    pp::ui::UiDrawList lastDrawList_{};
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::authentic::AuthenticUiRenderer authenticUi_{};
    pp::hud::HudD3D11Overlay menuOverlay_{};
    bool menuOverlayInitialized_ = false;
#endif
    bool suppressMenuWhenDirectPlay_ = false;
    bool initialized_ = false;
    std::uint64_t overlayFrames_ = 0u;
    std::uint64_t menuDrawsSubmitted_ = 0u;
    std::uint64_t menuDrawsRejected_ = 0u;
    std::uint64_t lastAuthenticQuadsSubmitted_ = 0u;
    std::uint64_t lastAuthenticQuadsRejected_ = 0u;
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    HRESULT lastAuthenticSubmitHr_ = S_OK;
#endif
    std::size_t lastPrimitiveCount_ = 0u;
    std::size_t lastMenuQuadCount_ = 0u;
    std::string lastError_;
};

// ============================================================================
// W4 — VisualsHook (LiveVisualsPipeline + D3D11VisualFrameBinding)
// ============================================================================
class VisualsHook final : public IGameLoopHooks {
public:
    VisualsHook() = default;
    ~VisualsHook() override { onShutdown(); }

    bool onInit(const GameLoopFrameContext& /*ctx*/) override {
        pp::visuals::LiveVisualsConfig cfg{};
        cfg.enforceMandatoryFogWall = true;
        cfg.defaultFarClip = 128.0f;
        cfg.enableWeatherParticles = true;
        cfg.recoilPitchKickRad = 0.14f;
        cfg.recoilRollKickRad = 0.025f;
        cfg.recoilBackOffsetMeters = 0.18f;
        cfg.recoilRecoveryRate = 7.5f;
        pipeline_.configure(cfg);
        initialized_ = true;
        framesStepped_ = 0u;
        hasBinding_ = false;
        return true;
    }

    void setWeaponKey(std::string weaponKey) {
        activeWeaponKey_ = std::move(weaponKey);
    }
    void setBinocularsActive(bool active) noexcept {
        binocularsActive_ = active;
    }
    void setNightVisionActive(bool active) noexcept {
        nightVisionActive_ = active;
    }
    void setThermalActive(bool active) noexcept {
        thermalActive_ = active;
    }
    void clearOpticsState() noexcept {
        binocularsActive_ = false;
        nightVisionActive_ = false;
        thermalActive_ = false;
    }
    const std::string& activeWeaponKey() const noexcept { return activeWeaponKey_; }
    bool binocularsActive() const noexcept { return binocularsActive_; }
    bool nightVisionActive() const noexcept { return nightVisionActive_; }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        if (!initialized_) {
            return;
        }
        pp::visuals::LiveVisualsFrameInput in{};
        in.dtSec = (std::isfinite(ctx.simDtSeconds) && ctx.simDtSeconds > 0.0)
            ? static_cast<float>(ctx.simDtSeconds)
            : ((std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                   ? static_cast<float>(ctx.rawDtSeconds)
                   : (1.0f / 60.0f));
        in.boundaryFog = ctx.boundaryFog;
        in.weaponKey = activeWeaponKey_;
        in.nightVisionActive = nightVisionActive_ && !thermalActive_;
        if (binocularsActive_) {
            in.activeOptic = pp::visuals::OpticsOverlayKind::Binoculars;
        } else if (thermalActive_) {
            in.activeOptic = pp::visuals::OpticsOverlayKind::ThermalOptics;
        } else if (nightVisionActive_) {
            in.activeOptic = pp::visuals::OpticsOverlayKind::NightVision;
        } else {
            in.activeOptic = pp::visuals::OpticsOverlayKind::None;
        }
        if (ctx.walk) {
            const ZoneWalkFrame wf = ctx.walk->currentFrame();
            in.cameraPos = {wf.cameraPose.eye.x, wf.cameraPose.eye.y, wf.cameraPose.eye.z};
            in.cameraYawRad = wf.flyPose.yaw;
            in.cameraPitchRad = wf.flyPose.pitch;
            in.boundaryCameraXZ = BoundaryPoint2D{wf.cameraPose.eye.x, wf.cameraPose.eye.z};
        }
        if (ctx.lastTick != nullptr) {
            in.weaponAiming = ctx.lastTick->sim.weapon.aiming;
            const float effZoom = ctx.lastTick->sim.weapon.effectiveZoom;
            in.weaponAimZoom = (std::isfinite(effZoom) && effZoom > 1.0f) ? effZoom : 1.0f;
            if (ctx.lastTick->walk.walk.step.moved && ctx.walk != nullptr) {
                in.playerMoveSpeedMps =
                    static_cast<float>(ctx.walk->session().controller().config().ground.walkSpeed);
            }
        }
        if (ctx.field && ctx.lastTick) {
            lastOutput_ = pipeline_.stepFromFieldRuntime(*ctx.field, *ctx.lastTick, in);
        } else {
            lastOutput_ = pipeline_.stepFrame(in, ctx.lastTick, nullptr);
        }
        lastBinding_ = pp::visuals::buildD3D11VisualFrameBinding(lastOutput_);
        hasBinding_ = true;
        ++framesStepped_;
    }

    void onRenderWorld(const GameLoopFrameContext& /*ctx*/) override {
        if (initialized_ && hasBinding_) {
            ++worldFrames_;
        }
    }

    void onShutdown() override {
        initialized_ = false;
        hasBinding_ = false;
    }

    pp::visuals::LiveVisualsPipeline& pipeline() noexcept { return pipeline_; }
    const pp::visuals::LiveVisualsPipeline& pipeline() const noexcept { return pipeline_; }
    const pp::visuals::LiveVisualsFrameOutput& lastOutput() const noexcept { return lastOutput_; }
    const pp::visuals::D3D11VisualFrameBinding& lastBinding() const noexcept { return lastBinding_; }
    bool isInitialized() const noexcept { return initialized_; }
    bool hasBinding() const noexcept { return hasBinding_; }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t worldFrames() const noexcept { return worldFrames_; }

private:
    pp::visuals::LiveVisualsPipeline pipeline_{};
    pp::visuals::LiveVisualsFrameOutput lastOutput_{};
    pp::visuals::D3D11VisualFrameBinding lastBinding_{};
    std::string activeWeaponKey_;
    bool binocularsActive_ = false;
    bool nightVisionActive_ = false;
    bool thermalActive_ = false;
    bool initialized_ = false;
    bool hasBinding_ = false;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t worldFrames_ = 0u;
};

// ============================================================================
// W2 — AudioHudHook (LiveAudioHudIntegration + optional HudD3D11Overlay)
// ============================================================================
class AudioHudHook final : public IGameLoopHooks {
public:
    AudioHudHook() = default;
    ~AudioHudHook() override { onShutdown(); }

    AudioHudHook(const AudioHudHook&) = delete;
    AudioHudHook& operator=(const AudioHudHook&) = delete;

    void setUseWasapiIfAvailable(bool enable) noexcept { useWasapi_ = enable; }
    void setSkipUntexturedTextQuads(bool skip) noexcept { skipUntexturedTextQuads_ = skip; }
    void setRenderTextGlyphs(bool enable) noexcept { renderTextGlyphs_ = enable; }
    void setAssetPaths(std::filesystem::path audioDir,
                       std::filesystem::path scriptsDir,
                       std::filesystem::path stxDir,
                       std::filesystem::path homePath = {},
                       std::filesystem::path embeddedUprezDir = {}) {
        audioDir_ = std::move(audioDir);
        scriptsDir_ = std::move(scriptsDir);
        stxDir_ = std::move(stxDir);
        homePath_ = std::move(homePath);
        embeddedUprezDir_ = std::move(embeddedUprezDir);
    }
    void setViewmodelState(const pp::visuals::LiveViewmodelTransform& vm, bool aiming) noexcept {
        viewmodelTransform_ = vm;
        viewmodelAiming_ = aiming;
        hasViewmodel_ = true;
    }
    void setScopeForced(bool forced) noexcept { scopeForced_ = forced; }
    // Weapon Scope item carried and attached to a scope-capable weapon (rail gun, rifle,
    // tranquilizer rifle) - original Equip.sss: "can attach to rail gun, rifle or tranquilizer rifle".
    void setScopeAllowed(bool allowed) noexcept { scopeAllowed_ = allowed; }
    void setOpticsTargetTelemetry(bool hasTarget, std::string name, float distanceMeters,
                                  float weightLbs, std::string gender) {
        if (!audioHud_) return;
        auto& optics = audioHud_->session().hud().optics();
        optics.setTargetTelemetry(hasTarget, std::move(name), distanceMeters, 0.0f);
        optics.setTargetDetails(weightLbs, std::move(gender));
    }
    void playTsuToggleSfx(bool open, float volume01 = 0.85f) {
        if (audioHud_) audioHud_->playTsuToggleSfx(open, volume01);
    }
    void playTeleportPortalWhoosh(bool isClose, Point pos, const pp::ZoneWalkFrame& walk) {
        if (!audioHud_) return;
        const auto listener = pp::audio::buildListenerFromZoneWalk(walk);
        (void)audioHud_->playTeleportPortalWhoosh(
            isClose, pp::audio::Vec3{pos.x, pos.y, pos.z}, listener);
    }
    void setAiming(bool aiming) noexcept {
        viewmodelAiming_ = aiming;
    }
    void setMuzzleFlashActive(float intensity01) noexcept {
        muzzleFlashIntensity_ = std::isfinite(intensity01)
            ? std::clamp(intensity01, 0.0f, 1.0f)
            : 0.0f;
    }
    void setMuzzleFlashScreenPos(float x, float y, float scaleMul = 1.0f) noexcept {
        if (std::isfinite(x) && std::isfinite(y)) {
            muzzleFlashScreenX_ = x;
            muzzleFlashScreenY_ = y;
            hasMuzzleFlashScreenPos_ = true;
            muzzleFlashScaleMul_ = (std::isfinite(scaleMul) && scaleMul > 0.1f) ? scaleMul : 1.0f;
        } else {
            hasMuzzleFlashScreenPos_ = false;
        }
    }
    void clearMuzzleFlashScreenPos() noexcept {
        hasMuzzleFlashScreenPos_ = false;
        muzzleFlashScaleMul_ = 1.0f;
    }
    void setTsuHudHidden(bool hidden) noexcept { tsuHudHidden_ = hidden; }
    void setActiveWeaponFlashId(std::string id) { activeWeaponFlashId_ = std::move(id); }
    float muzzleFlashIntensity() const noexcept { return muzzleFlashIntensity_; }
    void setSuppressOverlay(bool suppress) noexcept {
        suppressOverlay_ = suppress;
    }
    bool isOverlaySuppressed() const noexcept { return suppressOverlay_; }
    void setAudioPaused(bool paused) noexcept {
        if (audioPaused_ == paused) {
            return;
        }
        audioPaused_ = paused;
        if (initialized_ && audioHud_) {
            (void)audioHud_->backend().setAllVoicesPaused(paused);
        }
    }
    // Front-end menu screens share one continuous main-menu music track.
    // 1 = menu music, 2 = loading, 3 = hunt/other. -1 = derive from phase.
    void setMenuAudioScreenClass(int cls) noexcept { menuAudioScreenClass_ = cls; }

    bool playMenuHoverSfx() noexcept {
        if (!initialized_ || !audioHud_) return false;
        return audioHud_->playMenuHoverSfx(menuMusicVolume_);
    }
    bool playMenuClickSfx() noexcept {
        if (!audioHud_) return false;
        return audioHud_->playMenuClickSfx(menuMusicVolume_);
    }
    std::uint32_t menuHoverSfxCount() const noexcept {
        return (initialized_ && audioHud_) ? audioHud_->menuHoverSfxCount() : 0u;
    }
    std::uint32_t menuMusicStartCount() const noexcept {
        return (initialized_ && audioHud_) ? audioHud_->menuMusicStartCount() : 0u;
    }
    void* menuMusicVoiceKey() const noexcept {
        if (!initialized_ || !audioHud_) return nullptr;
        return reinterpret_cast<void*>(static_cast<std::uintptr_t>(audioHud_->menuMusicVoice()));
    }

    void setMenuMusicSettings(bool enabled, float volume01) noexcept {
        menuMusicEnabled_ = enabled;
        menuMusicVolume_ = std::isfinite(volume01) ? std::clamp(volume01, 0.0f, 1.0f) : 1.0f;
    }
    bool isAudioPaused() const noexcept { return audioPaused_; }
    bool isMenuMusicPlaying() const noexcept {
        return initialized_ && audioHud_ && audioHud_->isMenuMusicPlaying();
    }
    bool isLoadingSfxPlaying() const noexcept {
        return initialized_ && audioHud_ && audioHud_->isLoadingSfxPlaying();
    }
    void resetForHuntTransition() {
        audioPaused_ = false;
        muzzleFlashIntensity_ = 0.0f;
        binocularsActive_ = false;
        nightVisionActive_ = false;
        audioCuesDispatched_ = 0u;
        hasResult_ = false;
        lastResult_ = pp::audio::LiveAudioHudFrameResult{};
        if (initialized_ && audioHud_) {
            audioHud_->backend().stopAll();
            audioHud_->reset();
            if (lastViewportWidth_ > 0.0f && lastViewportHeight_ > 0.0f) {
                audioHud_->setViewportSize(lastViewportWidth_, lastViewportHeight_);
            }
        }
    }
    void setBinocularsActive(bool active) noexcept {
        binocularsActive_ = active;
    }
    void setNightVisionActive(bool active) noexcept {
        nightVisionActive_ = active;
    }
    void clearOpticsState() noexcept {
        binocularsActive_ = false;
        nightVisionActive_ = false;
    }
    bool binocularsActive() const noexcept { return binocularsActive_; }
    bool nightVisionActive() const noexcept { return nightVisionActive_; }
    // 'M' Mapping Device (TSU overhead map / radar disc) visibility.
    void setRadarDiscVisible(bool visible) noexcept {
        if (audioHud_) {
            audioHud_->session().hud().config().showRadarDisc = visible;
        }
    }
    // Clint 2026-12-23: hide the center weapon crosshair while the 3D TSU hologram map is open.
    void setMappingDeviceOpen(bool open) noexcept { mappingDeviceOpen_ = open; }
    bool radarDiscVisible() const noexcept {
        return audioHud_ && audioHud_->session().hud().config().showRadarDisc;
    }
    void clearViewmodelState() noexcept {
        hasViewmodel_ = false;
        viewmodelAiming_ = false;
    }
    void setActiveWeaponDisplay(std::string label,
                                pp::hud::HudAmmoIcon icon = pp::hud::HudAmmoIcon::Bullet) {
        activeWeaponLabel_ = std::move(label);
        activeAmmoIcon_ = icon;
    }
    const std::string& activeWeaponLabel() const noexcept { return activeWeaponLabel_; }
    pp::hud::HudAmmoIcon activeAmmoIcon() const noexcept { return activeAmmoIcon_; }

    bool onInit(const GameLoopFrameContext& ctx) override {
        pp::audio::LiveAudioHudConfig cfg{};
        cfg.useWasapiIfAvailable = useWasapi_;
        cfg.viewportWidth = ctx.viewportWidth > 0u ? static_cast<float>(ctx.viewportWidth) : 1280.0f;
        cfg.viewportHeight = ctx.viewportHeight > 0u ? static_cast<float>(ctx.viewportHeight) : 720.0f;
        lastViewportWidth_ = cfg.viewportWidth;
        lastViewportHeight_ = cfg.viewportHeight;
        cfg.emitOverlayDrawList = true;
        audioHud_ = std::make_unique<pp::audio::LiveAudioHudIntegration>(cfg);
        corpusLoaded_ = false;
        loadedHudTextures_ = 0u;
        if (!audioDir_.empty() || !scriptsDir_.empty() || !stxDir_.empty()) {
            corpusLoaded_ = audioHud_->loadCorpus(audioDir_, scriptsDir_, stxDir_, nullptr);
        }
        outputInitialized_ = false;
        if (useWasapi_) {
            outputInitialized_ = audioHud_->initializeOutput();
        }
        std::cerr << "[audio_hud] wasapiCompiled="
#ifdef PP_AUDIO_ENABLE_WASAPI
                  << 1
#else
                  << 0
#endif
                  << " wasapiRequested=" << (useWasapi_ ? 1 : 0)
                  << " outputInitialized=" << (outputInitialized_ ? 1 : 0)
                  << " corpusLoaded=" << (corpusLoaded_ ? 1 : 0) << "\n";
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (ctx.d3dDevice != nullptr) {
            auto* dev = static_cast<ID3D11Device*>(ctx.d3dDevice);
            if (SUCCEEDED(hudOverlay_.initialize(dev))) {
                hudOverlay_.setSkipUntexturedTextQuads(skipUntexturedTextQuads_);
                hudOverlay_.setRenderTextGlyphs(renderTextGlyphs_);
                if (!stxDir_.empty() && std::filesystem::is_directory(stxDir_)) {
                    loadedHudTextures_ = hudOverlay_.loadStexDirectory(stxDir_, nullptr);
                }
                if (!homePath_.empty() && std::filesystem::is_directory(homePath_)) {
                    pp::authentic::UprezEmbeddedIndex embedded{};
                    const std::filesystem::path uprezDir =
                        pp::authentic::UprezEmbeddedIndex::autoDiscover(homePath_, embeddedUprezDir_);
                    if (!uprezDir.empty()) {
                        (void)embedded.scan(uprezDir);
                    }
                    boundHudUprezEntries_.clear();
                    const std::size_t authenticCount =
                        pp::authentic::loadAuthenticHudSprites(
                            hudOverlay_, dev, homePath_, embedded, &boundHudUprezEntries_);
                    loadedHudTextures_ += authenticCount;
                    authenticHudLoaded_ = (authenticCount > 0u);
                    if (authenticHudLoaded_) {
                        hudOverlay_.setTextBackdrop(false);
                    }
                    loadedMuzzleFlashStems_.clear();
                    const std::filesystem::path weaponsDir = homePath_ / "models" / "weapons";
                    static const char* const kFlashStems[] = {
                        "flash_rifle",
                        "flash_shotgun",
                        "flash_railgun",
                        "flash_shock",
                        "flash_shrink",
                        "shrink_arc",
                        "flash_sonic",
                        "flash_stasis",
                        "flash_tranqulizer",
                    };
                    for (const char* stem : kFlashStems) {
                        const std::string relStem = std::string("models/weapons/") + stem;
                        std::filesystem::path imgPath = embedded.findByRelStem(relStem);
                        if (imgPath.empty() && std::string(stem) == "flash_tranqulizer") {
                            imgPath = embedded.findByRelStem("models/weapons/flash_tranquilizer");
                        }
                        if (imgPath.empty()) {
                            const std::filesystem::path cand = weaponsDir / (std::string(stem) + ".jpg");
                            std::error_code ec;
                            if (std::filesystem::is_regular_file(cand, ec) && !ec) {
                                imgPath = cand;
                            }
                        }
                        if (imgPath.empty()) {
                            continue;
                        }
                        std::uint32_t fw = 0u, fh = 0u;
                        std::vector<std::uint8_t> rgba;
                        bool hasAlpha = false;
                        if (pp::authentic::decodeImageAnyWic(imgPath, fw, fh, rgba, hasAlpha, nullptr) &&
                            fw > 0u && fh > 0u) {
                            const pp::TextureUploadPlan plan =
                                pp::authentic::detail::buildFullMipPlanFromRgba(
                                    fw, fh, std::move(rgba), hasAlpha, false);
                            if (SUCCEEDED(hudOverlay_.registerTexturePlan(stem, plan))) {
                                loadedMuzzleFlashStems_.push_back(stem);
                                boundHudUprezEntries_.push_back(
                                    imgPath.string() + " (" + std::to_string(fw) + "x" + std::to_string(fh) + ")");
                                ++loadedHudTextures_;
                            }
                        }
                    }
                }
                // Binoculars telemetry / HUD text glyphs need the authentic Interface\fonts TGA atlas
                // on the live HUD overlay (it otherwise only loads STX/uprez sprites).
                if (!homePath_.empty() && std::filesystem::is_directory(homePath_)) {
                    (void)hudOverlay_.loadInterfaceFontsDirectory(homePath_ / "2d art" / "Interface" / "fonts", nullptr);
                }
                overlayInitialized_ = true;
            }
        }
#endif
        initialized_ = true;
        framesStepped_ = 0u;
        overlayQuadsEmitted_ = 0u;
        audioCuesDispatched_ = 0u;
        overlayDrawsSubmitted_ = 0u;
        viewmodelDrawsSubmitted_ = 0u;
        muzzleFlashDrawsSubmitted_ = 0u;
        muzzleFlashIntensity_ = 0.0f;
        audioPaused_ = false;
        return true;
    }

    void onResize(std::uint32_t width, std::uint32_t height) override {
        if (width > 0u && height > 0u) {
            lastViewportWidth_ = static_cast<float>(width);
            lastViewportHeight_ = static_cast<float>(height);
            if (audioHud_) {
                audioHud_->setViewportSize(lastViewportWidth_, lastViewportHeight_);
            }
        }
    }

    void onAfterStep(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !audioHud_) {
            return;
        }
        if (ctx.viewportWidth > 0u && ctx.viewportHeight > 0u) {
            const float vw = static_cast<float>(ctx.viewportWidth);
            const float vh = static_cast<float>(ctx.viewportHeight);
            if (vw != lastViewportWidth_ || vh != lastViewportHeight_) {
                lastViewportWidth_ = vw;
                lastViewportHeight_ = vh;
                audioHud_->setViewportSize(vw, vh);
            }
        }
        pp::audio::LiveAudioHudFrameInputs in{};
        in.dtSec = (std::isfinite(ctx.simDtSeconds) && ctx.simDtSeconds > 0.0)
            ? ctx.simDtSeconds
            : ((std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                   ? ctx.rawDtSeconds
                   : (1.0 / 60.0));
        in.weaponName = activeWeaponLabel_.empty() ? "Rifle" : activeWeaponLabel_;
        in.ammoIcon = activeAmmoIcon_;
        in.scopeActive =
            (((ctx.lastTick ? ctx.lastTick->sim.aiming : viewmodelAiming_) && scopeAllowed_) ||
             scopeForced_) &&
            !binocularsActive_;
        in.binocularsActive = binocularsActive_;
        in.nightVisionActive = nightVisionActive_;
        in.coverScentActive = ctx.field && ctx.field->hasSession() &&
                              ctx.field->session().player().coverScentActive;
        in.coverScentRemaining = in.coverScentActive ? 1.0f : 0.0f;
        bool inMenu = (ctx.phase == GameLoopPhase::Menu);
        bool inLoading = (ctx.phase == GameLoopPhase::Loading);
        // Keep the same main-menu track across menu ScreenId changes even if the
        // stepper phase is briefly not Menu. Only loading / hunt stop it.
        if (menuAudioScreenClass_ == 1) {
            inMenu = true;
            inLoading = false;
        } else if (menuAudioScreenClass_ == 2) {
            inMenu = false;
            inLoading = true;
        } else if (menuAudioScreenClass_ == 3) {
            inMenu = false;
            inLoading = false;
        }
        audioHud_->syncPhaseAudio(inMenu, inLoading, menuMusicEnabled_, menuMusicVolume_);
        if (ctx.lastTick && !inMenu && !inLoading) {
            const std::vector<FieldActorSyncState> emptyActors;
            const auto& actors = ctx.field ? ctx.field->actors() : emptyActors;
            if (ctx.field && ctx.field->hasSession() && ctx.simStepsThisFrame > 0) {
                const auto& world = ctx.field->session();
                const auto& inventory = world.deployableEquipment();
                auto& audio = audioHud_->session();
                if (inventory.dinoBaitCount < audio.dinoBaitState().remainingCount) {
                    const auto slot = kDinoBaitMaxCount - inventory.dinoBaitCount - 1;
                    (void)audio.deployDinoBait(inventory.dinoBaitSlots[slot]);
                }
                const auto& mine = world.deployments().back();
                const pp::audio::Vec3 position{mine.position.x, mine.position.y, mine.position.z};
                if (mine.active && !audio.stasisMineState().handle)
                    (void)audio.deployStasisMine(inventory.stasisMineSlot, nullptr, &position);
                else if (!mine.active && audio.stasisMineState().handle)
                    (void)audio.detonateStasisMine(position);
            }
            lastResult_ = audioHud_->updateFromFieldTick(*ctx.lastTick, actors, in);
            audioCuesDispatched_ += lastResult_.fieldSoundEvents.size();
            // Weapon fire/reload/no-ammo cues are dispatched by the HUD snapshot-diff
            // path (AudioHudSession::step -> sessionStep.soundEvents), not by
            // FieldSession audioCues, so count successful session sound events too.
            for (const auto& sessionEv : lastResult_.sessionStep.soundEvents) {
                if (sessionEv.ok()) {
                    ++audioCuesDispatched_;
                }
            }
            for (const auto& callBoxEv : lastResult_.sessionStep.callBoxSoundEvents) {
                if (callBoxEv.ok()) {
                    ++audioCuesDispatched_;
                }
            }
            overlayQuadsEmitted_ += lastResult_.overlay.quads.size();
            hasResult_ = true;
            ++framesStepped_;
        }
    }

    void onRenderOverlay(const GameLoopFrameContext& ctx) override {
        if (!initialized_ || !hasResult_ || suppressOverlay_ || ctx.phase != GameLoopPhase::Playing) {
            return;
        }
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (overlayInitialized_ &&
            ctx.rendererSubmitter != nullptr &&
            ctx.backBufferRtv != nullptr &&
            ctx.viewportWidth > 0u &&
            ctx.viewportHeight > 0u) {
            auto* submitter = static_cast<pp::d3d11::ProductionD3D11Submitter*>(ctx.rendererSubmitter);
            auto* rtv = static_cast<ID3D11RenderTargetView*>(ctx.backBufferRtv);
            const float vw = static_cast<float>(ctx.viewportWidth);
            const float vh = static_cast<float>(ctx.viewportHeight);
            if (hasViewmodel_) {
                pp::hud::HudOverlayDrawList vmDl{};
                vmDl.viewportWidth = vw;
                vmDl.viewportHeight = vh;
                detail::appendFirstPersonViewmodelQuads(vmDl, viewmodelTransform_, viewmodelAiming_);
                if (!vmDl.quads.empty() && SUCCEEDED(hudOverlay_.draw(*submitter, rtv, vw, vh, vmDl))) {
                    ++viewmodelDrawsSubmitted_;
                }
            }
            if (muzzleFlashIntensity_ > 0.01f && !binocularsActive_) {
                pp::hud::HudOverlayDrawList flashDl{};
                flashDl.viewportWidth = vw;
                flashDl.viewportHeight = vh;
                const float invW = (vw > 0.0f) ? (2.0f / vw) : 0.0f;
                const float invH = (vh > 0.0f) ? (2.0f / vh) : 0.0f;
                const float scale = std::min(vw / 1280.0f, vh / 720.0f);
                // Muzzle center projects from the active 3D weapon's exact barrel tip through
                // buildViewmodelCameraSpaceMvp (fallback only when no 3D viewmodel is active).
                const float cx = hasMuzzleFlashScreenPos_
                    ? muzzleFlashScreenX_
                    : (viewmodelAiming_ ? (vw * 0.50f) : (vw * 0.67f));
                const float cy = hasMuzzleFlashScreenPos_
                    ? muzzleFlashScreenY_
                    : (viewmodelAiming_ ? (vh * 0.54f) : (vh * 0.60f));
                const float intensity = std::clamp(muzzleFlashIntensity_, 0.0f, 1.0f);
                const float pulse = 0.76f + 0.24f * intensity;
                const std::string flashStem = resolveMuzzleFlashStem();
                if (!flashStem.empty()) {
                    // 3D shrink_arc.SSM & shock_arc.SSM beams are rendered directly in 3D viewmodel space in main.cpp.
                    // Use authentic uprez'd models\weapons\flash_*.jpg sprite with additive blend.
                    const float size = (flashStem == "flash_shrink" ? 235.0f : 188.0f) * scale * muzzleFlashScaleMul_ * pulse;
                    pp::hud::HudOverlayQuad q{};
                    q.x = cx - size * 0.5f;
                    q.y = cy - size * 0.5f;
                    q.width = size;
                    q.height = size;
                    q.ndcMinX = q.x * invW - 1.0f;
                    q.ndcMaxX = (q.x + q.width) * invW - 1.0f;
                    q.ndcMaxY = 1.0f - q.y * invH;
                    q.ndcMinY = 1.0f - (q.y + q.height) * invH;
                    q.uvMinX = 0.0f;
                    q.uvMinY = 0.0f;
                    q.uvMaxX = 1.0f;
                    q.uvMaxY = 1.0f;
                    q.layer = 100;
                    q.stem = flashStem;
                    q.blendMode = pp::hud::CrosshairBlendMode::Additive;
                    q.category = pp::hud::HudOverlayCategory::Other;
                    // D3D11Renderer's Additive blend uses ONE/ONE (ignores source alpha),
                    // so premultiply RGB by intensity for a smooth fade.
                    q.color = pp::hud::HudOverlayColor{
                        intensity, intensity, intensity, intensity};
                    q.spriteTint = q.color;
                    flashDl.quads.push_back(std::move(q));
                } else {
                    auto pushFlashQuad = [&](float w, float h, float r, float g, float b, float a) {
                        pp::hud::HudOverlayQuad q{};
                        q.x = cx - w * 0.5f;
                        q.y = cy - h * 0.5f;
                        q.width = w;
                        q.height = h;
                        q.ndcMinX = q.x * invW - 1.0f;
                        q.ndcMaxX = (q.x + q.width) * invW - 1.0f;
                        q.ndcMaxY = 1.0f - q.y * invH;
                        q.ndcMinY = 1.0f - (q.y + q.height) * invH;
                        q.layer = 100;
                        q.blendMode = pp::hud::CrosshairBlendMode::Additive;
                        // HudD3D11Overlay::draw skips untextured quads unless they are a
                        // screen tint wash (HurtFlash / NightVision). Use HurtFlash so the
                        // additive muzzle flash actually rasterizes when no flash texture exists.
                        q.category = pp::hud::HudOverlayCategory::HurtFlash;
                        q.color = pp::hud::HudOverlayColor{
                            r * intensity, g * intensity, b * intensity, a * intensity};
                        q.spriteTint = q.color;
                        flashDl.quads.push_back(std::move(q));
                    };
                    // Fallback additive flash for synthetic runs without game assets.
                    pushFlashQuad(132.0f * scale * pulse, 132.0f * scale * pulse, 1.0f, 0.50f, 0.10f, 0.55f);
                    pushFlashQuad(190.0f * scale * pulse, 24.0f * scale * pulse, 1.0f, 0.72f, 0.22f, 0.72f);
                    pushFlashQuad(24.0f * scale * pulse, 190.0f * scale * pulse, 1.0f, 0.72f, 0.22f, 0.72f);
                    pushFlashQuad(72.0f * scale * pulse, 72.0f * scale * pulse, 1.0f, 0.98f, 0.78f, 1.00f);
                }
                if (!flashDl.quads.empty() &&
                    SUCCEEDED(hudOverlay_.draw(*submitter, rtv, vw, vh, flashDl)) &&
                    hudOverlay_.lastSubmittedQuadCount() > 0u) {
                    ++muzzleFlashDrawsSubmitted_;
                }
            }
            if (!lastResult_.overlay.quads.empty()) {
                pp::hud::HudOverlayDrawList overlayToDraw = lastResult_.overlay;
                // Only add programmer dark backing pill if authentic HUD sprites are NOT loaded.
                const bool hasWindQuad = !authenticHudLoaded_ && std::any_of(
                    overlayToDraw.quads.begin(),
                    overlayToDraw.quads.end(),
                    [](const pp::hud::HudOverlayQuad& q) {
                        return q.stem == "hud_wind" || q.label.rfind("WIND ", 0u) == 0u;
                    });
                if (hasWindQuad) {
                    std::vector<pp::hud::HudOverlayQuad> augmented;
                    augmented.reserve(overlayToDraw.quads.size() + 2u);
                    const float invW = (vw > 0.0f) ? (2.0f / vw) : 0.0f;
                    const float invH = (vh > 0.0f) ? (2.0f / vh) : 0.0f;
                    for (const pp::hud::HudOverlayQuad& q : overlayToDraw.quads) {
                        if (q.stem == "hud_wind" || q.label.rfind("WIND ", 0u) == 0u) {
                            const float padX = 6.0f;
                            const float padY = 3.0f;
                            pp::hud::HudOverlayQuad pill{};
                            pill.x = q.x - padX;
                            pill.y = q.y - padY;
                            pill.width = q.width + padX * 2.0f;
                            pill.height = q.height + padY * 2.0f;
                            pill.ndcMinX = pill.x * invW - 1.0f;
                            pill.ndcMaxX = (pill.x + pill.width) * invW - 1.0f;
                            pill.ndcMaxY = 1.0f - pill.y * invH;
                            pill.ndcMinY = 1.0f - (pill.y + pill.height) * invH;
                            pill.layer = q.layer;
                            pill.blendMode = pp::hud::CrosshairBlendMode::AlphaBlend;
                            pill.category = pp::hud::HudOverlayCategory::Other;
                            pill.color = pp::hud::HudOverlayColor{0.0f, 0.0f, 0.0f, 0.50f};
                            pill.spriteTint = pill.color;
                            augmented.push_back(std::move(pill));

                            pp::hud::HudOverlayQuad shadow = q;
                            shadow.x += 1.0f;
                            shadow.y += 1.0f;
                            shadow.ndcMinX += invW;
                            shadow.ndcMaxX += invW;
                            shadow.ndcMinY -= invH;
                            shadow.ndcMaxY -= invH;
                            shadow.color = pp::hud::HudOverlayColor{0.0f, 0.0f, 0.0f, 0.85f};
                            shadow.spriteTint = shadow.color;
                            augmented.push_back(std::move(shadow));
                        }
                        augmented.push_back(q);
                    }
                    overlayToDraw.quads = std::move(augmented);
                }
                // Hide bare CallBox/solid banner background bars (hud_bar_solid_empty)
                // when no HUD bitmap font atlas is loaded, so an empty yellow bar never
                // sticks out of the bottom-left edge without readable text.
                if (authenticHudLoaded_ &&
                    (!hudOverlay_.renderTextGlyphs() || !hudOverlay_.hasFontAtlas())) {
                    auto& quads = overlayToDraw.quads;
                    quads.erase(
                        std::remove_if(quads.begin(), quads.end(),
                                       [](const pp::hud::HudOverlayQuad& q) {
                                           return q.category == pp::hud::HudOverlayCategory::CallBox ||
                                                  q.stem == "hud_bar_solid_empty";
                                       }),
                        quads.end());
                }
                // Original OBS recording (2026-12-26 12-47-42.mp4): hide the bottom HUD & crosshair
                // while the handheld TSU device/hologram is raised so nothing overlaps the TSU map,
                // keeping full-screen hurt/night-vision flashes intact.
                if (mappingDeviceOpen_ || tsuHudHidden_) {
                    auto& quads = overlayToDraw.quads;
                    quads.erase(
                        std::remove_if(quads.begin(), quads.end(),
                                       [&](const pp::hud::HudOverlayQuad& q) {
                                           if (q.category == pp::hud::HudOverlayCategory::HurtFlash ||
                                               q.category == pp::hud::HudOverlayCategory::NightVision) {
                                               return false;
                                           }
                                           return tsuHudHidden_ ||
                                                  q.category == pp::hud::HudOverlayCategory::Reticle;
                                       }),
                        quads.end());
                }
                if (SUCCEEDED(hudOverlay_.draw(*submitter, rtv, vw, vh, overlayToDraw))) {
                    ++overlayDrawsSubmitted_;
                }
            }
        }
#else
        (void)ctx;
#endif
    }

    void onShutdown() override {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        if (overlayInitialized_) {
            hudOverlay_.shutdown();
            overlayInitialized_ = false;
        }
#endif
        if (audioHud_) {
            audioHud_->shutdownOutput();
            audioHud_.reset();
        }
        initialized_ = false;
        hasResult_ = false;
        audioPaused_ = false;
        outputInitialized_ = false;
    }

    pp::audio::LiveAudioHudIntegration* audioHud() noexcept { return audioHud_.get(); }
    const pp::audio::LiveAudioHudIntegration* audioHud() const noexcept { return audioHud_.get(); }
    const pp::audio::LiveAudioHudFrameResult& lastResult() const noexcept { return lastResult_; }
    bool isInitialized() const noexcept { return initialized_; }
    bool isOutputInitialized() const noexcept { return outputInitialized_; }
    bool isCorpusLoaded() const noexcept { return corpusLoaded_; }
    std::size_t loadedHudTextures() const noexcept { return loadedHudTextures_; }
    const std::vector<std::string>& boundHudUprezEntries() const noexcept {
        return boundHudUprezEntries_;
    }
    bool isOverlayInitialized() const noexcept {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
        return overlayInitialized_;
#else
        return false;
#endif
    }
    std::uint64_t framesStepped() const noexcept { return framesStepped_; }
    std::uint64_t overlayQuadsEmitted() const noexcept { return overlayQuadsEmitted_; }
    std::uint64_t audioCuesDispatched() const noexcept { return audioCuesDispatched_; }
    std::uint64_t overlayDrawsSubmitted() const noexcept { return overlayDrawsSubmitted_; }
    std::uint64_t viewmodelDrawsSubmitted() const noexcept { return viewmodelDrawsSubmitted_; }
    std::uint64_t muzzleFlashDrawsSubmitted() const noexcept { return muzzleFlashDrawsSubmitted_; }

private:
    std::unique_ptr<pp::audio::LiveAudioHudIntegration> audioHud_;
    pp::audio::LiveAudioHudFrameResult lastResult_{};
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
    pp::hud::HudD3D11Overlay hudOverlay_{};
    bool overlayInitialized_ = false;
#endif
    bool useWasapi_ = false;
    bool outputInitialized_ = false;
    bool skipUntexturedTextQuads_ = true;
    bool renderTextGlyphs_ = true;
    bool suppressOverlay_ = false;
    bool audioPaused_ = false;
    bool menuMusicEnabled_ = true;
    int menuAudioScreenClass_ = -1;
    float menuMusicVolume_ = 1.0f;
    std::filesystem::path audioDir_;
    std::filesystem::path scriptsDir_;
    std::filesystem::path stxDir_;
    std::filesystem::path homePath_;
    std::filesystem::path embeddedUprezDir_;
    bool authenticHudLoaded_ = false;
    std::string activeWeaponLabel_;
    std::string activeWeaponFlashId_;
    pp::hud::HudAmmoIcon activeAmmoIcon_ = pp::hud::HudAmmoIcon::Bullet;
    bool corpusLoaded_ = false;
    std::size_t loadedHudTextures_ = 0u;
    std::vector<std::string> boundHudUprezEntries_;
    std::vector<std::string> loadedMuzzleFlashStems_;
    std::string resolveMuzzleFlashStem() const {
        if (loadedMuzzleFlashStems_.empty()) {
            return {};
        }
        std::string lower = !activeWeaponFlashId_.empty() ? activeWeaponFlashId_ : activeWeaponLabel_;
        for (char& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        std::string wanted = "flash_rifle";
        if (lower.find("shot") != std::string::npos) wanted = "flash_shotgun";
        else if (lower.find("rail") != std::string::npos) wanted = "flash_railgun";
        else if (lower.find("shock") != std::string::npos || lower.find("electro") != std::string::npos || lower.find("foam") != std::string::npos || lower.find("stun") != std::string::npos) wanted = "flash_shock";
        else if (lower.find("shrink") != std::string::npos) wanted = "flash_shrink";
        else if (lower.find("sonic") != std::string::npos) wanted = "flash_sonic";
        else if (lower.find("stasis") != std::string::npos) wanted = "flash_stasis";
        else if (lower.find("tranq") != std::string::npos || lower.find("trank") != std::string::npos) wanted = "flash_tranqulizer";
        for (const std::string& stem : loadedMuzzleFlashStems_) {
            if (stem == wanted) return stem;
        }
        return loadedMuzzleFlashStems_.front();
    }
    pp::visuals::LiveViewmodelTransform viewmodelTransform_{};
    bool viewmodelAiming_ = false;
    bool scopeForced_ = false;
    bool scopeAllowed_ = false;
    bool binocularsActive_ = false;
    bool nightVisionActive_ = false;
    bool hasViewmodel_ = false;
    float muzzleFlashIntensity_ = 0.0f;
    float muzzleFlashScreenX_ = 0.0f;
    float muzzleFlashScreenY_ = 0.0f;
    float muzzleFlashScaleMul_ = 1.0f;
    bool hasMuzzleFlashScreenPos_ = false;
    bool tsuHudHidden_ = false;
    float lastViewportWidth_ = 1280.0f;
    float lastViewportHeight_ = 720.0f;
    bool initialized_ = false;
    bool hasResult_ = false;
    std::uint64_t framesStepped_ = 0u;
    std::uint64_t overlayQuadsEmitted_ = 0u;
    std::uint64_t audioCuesDispatched_ = 0u;
    std::uint64_t overlayDrawsSubmitted_ = 0u;
    bool mappingDeviceOpen_ = false;
    std::uint64_t viewmodelDrawsSubmitted_ = 0u;
    std::uint64_t muzzleFlashDrawsSubmitted_ = 0u;
};

} // namespace pp
