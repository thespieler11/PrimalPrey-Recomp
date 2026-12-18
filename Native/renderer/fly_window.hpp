#pragma once

#if !defined(_WIN32)
#error "pp::runFlyWindow requires Windows"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_2.h>

// <winuser.h> defines DrawState as DrawStateA/DrawStateW, which collides with
// pp::DrawState in core/scene.hpp when included after this header.
#ifdef DrawState
#undef DrawState
#endif

#include "../core/free_fly.hpp"
#include "walk_device.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace pp {

enum class FlyWindowMode : std::uint8_t {
    FreeFly = 0,
    Walk = 1,
};

struct WalkWindowOptions {
    pp::input::WalkInputConfig input{};
    WalkDeviceOptions device{};
    const wchar_t* title = L"Primal Prey / Walk";
};

struct WalkWindowFrame {
    pp::input::WalkInput input{};
    pp::input::WalkRawInput raw{};
    pp::input::Pad pad{};
    float dtSeconds = 0.0f;
    bool focused = false;
    bool cursorEngaged = false;
    bool controllerConnected = false;
    std::uint32_t controllerSlot = kWalkXInputNoSlot;
    WalkActionInput actions{};
};

namespace detail {

template <class T>
class FlyComRef {
public:
    FlyComRef() noexcept = default;
    ~FlyComRef() noexcept { reset(); }

    FlyComRef(const FlyComRef&) = delete;
    FlyComRef& operator=(const FlyComRef&) = delete;

    FlyComRef(FlyComRef&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    FlyComRef& operator=(FlyComRef&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    static FlyComRef acquire(T* raw) noexcept {
        FlyComRef ref;
        if (raw) {
            raw->AddRef();
            ref.ptr_ = raw;
        }
        return ref;
    }

    void reset() noexcept {
        if (T* ptr = ptr_) {
            ptr_ = nullptr;
            ptr->Release();
        }
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }

    T** put() noexcept {
        reset();
        return &ptr_;
    }

    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

template <class Fn>
inline bool isFlyCallbackReady(const Fn& fn) noexcept {
    if constexpr (std::is_pointer_v<std::decay_t<Fn>>) {
        return fn != nullptr;
    } else {
        return true;
    }
}

template <class R, class... Args>
inline bool isFlyCallbackReady(const std::function<R(Args...)>& fn) noexcept {
    return static_cast<bool>(fn);
}

inline HCURSOR loadArrowCursor() noexcept {
    // IDC_ARROW expands via MAKEINTRESOURCE (LPSTR when UNICODE is undefined, as in
    // PreyZoneCapture/zone_capture.cpp), so convert its integer resource ID to LPCWSTR
    // explicitly before passing it to LoadCursorW.
    return LoadCursorW(
        nullptr,
        reinterpret_cast<LPCWSTR>(reinterpret_cast<ULONG_PTR>(IDC_ARROW)));
}

inline bool isFiniteFlyPose(const FlyPose& pose) noexcept {
    return std::isfinite(pose.x) &&
           std::isfinite(pose.y) &&
           std::isfinite(pose.z) &&
           std::isfinite(pose.yaw) &&
           std::isfinite(pose.pitch);
}

inline void formatFlyWindowClassName(wchar_t (&out)[64], std::uintptr_t token) noexcept {
    static constexpr wchar_t kPrefix[] = L"PreyNativeFlyWindow_";
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    std::size_t pos = 0u;
    for (std::size_t i = 0u; kPrefix[i] != L'\0' && pos + 1u < 64u; ++i) {
        out[pos++] = kPrefix[i];
    }
    constexpr int kHexDigits = static_cast<int>(sizeof(std::uintptr_t) * 2u);
    for (int shift = (kHexDigits - 1) * 4; shift >= 0 && pos + 1u < 64u; shift -= 4) {
        out[pos++] = kHex[(token >> shift) & 0xFu];
    }
    out[pos] = L'\0';
}

enum class FlyEscAction : std::uint8_t {
    None = 0,
    DisengageCursor = 1,
    CloseWindow = 2,
};

inline LRESULT mouseActivateResult(bool canAcceptForegroundInput, WORD hitTest) noexcept {
    if (!canAcceptForegroundInput && hitTest == HTCLIENT) {
        return MA_ACTIVATEANDEAT;
    }
    return MA_ACTIVATE;
}

struct FlyWindowFocusSnapshot {
    bool hasHwnd = false;
    bool isForeground = false;
    bool isActive = false;
    bool hasKeyboardFocus = false;
    bool isVisible = false;
    bool isEnabled = false;
    bool isIconic = false;
};

inline bool isActivationTargetEligible(const FlyWindowFocusSnapshot& snap) noexcept {
    return snap.hasHwnd &&
           snap.isForeground &&
           snap.isActive &&
           snap.isVisible &&
           snap.isEnabled &&
           !snap.isIconic;
}

inline bool hasForegroundFocusEligibility(const FlyWindowFocusSnapshot& snap) noexcept {
    return isActivationTargetEligible(snap) && snap.hasKeyboardFocus;
}

inline bool canRecoverFocusOnRestore(const FlyWindowFocusSnapshot& snap,
                                     bool wasMinimized,
                                     bool trackedFocus,
                                     bool inMenuLoop,
                                     bool inSizeMove) noexcept {
    return wasMinimized &&
           !trackedFocus &&
           !inMenuLoop &&
           !inSizeMove &&
           hasForegroundFocusEligibility(snap);
}

inline bool canRequestKeyboardFocusOnRestore(const FlyWindowFocusSnapshot& snap,
                                             bool wasMinimized,
                                             bool trackedFocus,
                                             bool inMenuLoop,
                                             bool inSizeMove,
                                             bool anyThreadKeyboardFocus) noexcept {
    return wasMinimized &&
           !trackedFocus &&
           !inMenuLoop &&
           !inSizeMove &&
           !anyThreadKeyboardFocus &&
           isActivationTargetEligible(snap);
}

inline bool canPresentFrame(bool quitRequested,
                            bool hasHwnd,
                            const void* liveSwapChain,
                            const void* frameSwapChain,
                            const void* liveBackBufferRtv,
                            const void* frameBackBufferRtv) noexcept {
    return !quitRequested &&
           hasHwnd &&
           liveSwapChain != nullptr &&
           liveSwapChain == frameSwapChain &&
           liveBackBufferRtv != nullptr &&
           liveBackBufferRtv == frameBackBufferRtv;
}

inline bool canContinueFlyStartup(bool quitRequested,
                                  bool sameWindow,
                                  bool windowAlive) noexcept {
    return !quitRequested && sameWindow && windowAlive;
}

struct FlyFrameRefScope {
    std::size_t& depth;

    explicit FlyFrameRefScope(std::size_t& targetDepth) noexcept : depth(targetDepth) {
        ++depth;
    }
    ~FlyFrameRefScope() noexcept {
        --depth;
    }

    FlyFrameRefScope(const FlyFrameRefScope&) = delete;
    FlyFrameRefScope& operator=(const FlyFrameRefScope&) = delete;
};

inline bool canReleaseFlyResources(std::size_t depth) noexcept {
    return depth == 0u;
}

enum class FlyPresentStatus : std::uint8_t {
    Visible = 0,
    Occluded = 1,
    Failed = 2,
};

inline FlyPresentStatus classifyFlyPresentResult(HRESULT hr) noexcept {
    if (hr == DXGI_STATUS_OCCLUDED) {
        return FlyPresentStatus::Occluded;
    }
    if (FAILED(hr)) {
        return FlyPresentStatus::Failed;
    }
    return FlyPresentStatus::Visible;
}

enum class FlyOccludedStepKind : std::uint8_t {
    Render = 0,
    Wait = 1,
    ProbeTest = 2,
};

struct FlyOccludedStep {
    FlyOccludedStepKind kind = FlyOccludedStepKind::Render;
    std::uint32_t waitMs = 0u;
};

enum class FlyPresentAction : std::uint8_t {
    Continue = 0,
    EnterOccluded = 1,
    StayOccluded = 2,
    RecoverAndResetClock = 3,
    Fail = 4,
};

inline bool shouldFlushFrameCleanup(bool presentCompleted,
                                    bool frameStillValid,
                                    HRESULT presentHr,
                                    FlyPresentAction presentAction) noexcept {
    return !presentCompleted ||
           !frameStillValid ||
           presentHr != S_OK ||
           presentAction != FlyPresentAction::Continue;
}

template <class ContextRef, class SwapChainRef, class RtvRef, class ValidityFn>
class FlyFrameCleanup {
public:
    bool flushContext = true;

    FlyFrameCleanup(ContextRef& frameContext,
                    SwapChainRef& frameSwapChain,
                    RtvRef& frameRtv,
                    ValidityFn& isFrameStillValid) noexcept
        : frameContext_(frameContext),
          frameSwapChain_(frameSwapChain),
          frameRtv_(frameRtv),
          isFrameStillValid_(isFrameStillValid) {}

    ~FlyFrameCleanup() noexcept {
        if (frameContext_) {
            frameContext_->OMSetRenderTargets(0u, nullptr, nullptr);
        }
        const bool needFlush = flushContext || !isFrameStillValid_();
        frameRtv_.reset();
        if (needFlush && frameContext_) {
            frameContext_->Flush();
        }
        frameSwapChain_.reset();
        frameContext_.reset();
    }

    FlyFrameCleanup(const FlyFrameCleanup&) = delete;
    FlyFrameCleanup& operator=(const FlyFrameCleanup&) = delete;
    FlyFrameCleanup(FlyFrameCleanup&&) = delete;
    FlyFrameCleanup& operator=(FlyFrameCleanup&&) = delete;

private:
    ContextRef& frameContext_;
    SwapChainRef& frameSwapChain_;
    RtvRef& frameRtv_;
    ValidityFn& isFrameStillValid_;
};

template <class ContextRef, class SwapChainRef, class RtvRef, class ValidityFn>
FlyFrameCleanup(ContextRef&, SwapChainRef&, RtvRef&, ValidityFn&)
    -> FlyFrameCleanup<ContextRef, SwapChainRef, RtvRef, ValidityFn>;

struct FlyOcclusionTracker {
    static constexpr std::uint32_t kDefaultPollIntervalMs = 50u;

    bool occluded = false;
    bool probeImmediately = false;
    std::uint64_t nextProbeAtMs = 0u;
    std::uint32_t pollIntervalMs = kDefaultPollIntervalMs;

    void reset() noexcept {
        occluded = false;
        probeImmediately = false;
        nextProbeAtMs = 0u;
    }

    void onMinimized() noexcept {
        if (occluded) {
            probeImmediately = true;
            nextProbeAtMs = 0u;
        }
    }

    FlyOccludedStep evaluateStep(std::uint64_t nowMs) const noexcept {
        if (!occluded) {
            return FlyOccludedStep{FlyOccludedStepKind::Render, 0u};
        }
        if (probeImmediately || pollIntervalMs == 0u || nowMs >= nextProbeAtMs) {
            return FlyOccludedStep{FlyOccludedStepKind::ProbeTest, 0u};
        }
        const std::uint64_t remaining = nextProbeAtMs - nowMs;
        if (remaining > static_cast<std::uint64_t>(pollIntervalMs)) {
            return FlyOccludedStep{FlyOccludedStepKind::ProbeTest, 0u};
        }
        constexpr std::uint32_t kMaxWaitMs = 0xFFFFFFFEu;
        const std::uint32_t waitMs =
            remaining > static_cast<std::uint64_t>(kMaxWaitMs)
                ? kMaxWaitMs
                : static_cast<std::uint32_t>(remaining);
        return FlyOccludedStep{FlyOccludedStepKind::Wait, waitMs};
    }

    FlyPresentAction onPresentResult(FlyPresentStatus status,
                                     std::uint64_t nowMs) noexcept {
        if (status == FlyPresentStatus::Failed) {
            reset();
            return FlyPresentAction::Fail;
        }
        if (status == FlyPresentStatus::Occluded) {
            occluded = true;
            probeImmediately = false;
            nextProbeAtMs = saturatingAddMs(nowMs, pollIntervalMs);
            return FlyPresentAction::EnterOccluded;
        }
        reset();
        return FlyPresentAction::Continue;
    }

    FlyPresentAction onTestPresentResult(FlyPresentStatus status,
                                         std::uint64_t nowMs) noexcept {
        if (status == FlyPresentStatus::Failed) {
            reset();
            return FlyPresentAction::Fail;
        }
        if (status == FlyPresentStatus::Occluded) {
            occluded = true;
            probeImmediately = false;
            nextProbeAtMs = saturatingAddMs(nowMs, pollIntervalMs);
            return FlyPresentAction::StayOccluded;
        }
        reset();
        return FlyPresentAction::RecoverAndResetClock;
    }

private:
    static std::uint64_t saturatingAddMs(std::uint64_t baseMs,
                                         std::uint32_t deltaMs) noexcept {
        const std::uint64_t d = static_cast<std::uint64_t>(deltaMs);
        constexpr std::uint64_t kMax = (std::numeric_limits<std::uint64_t>::max)();
        if (baseMs > kMax - d) {
            return kMax;
        }
        return baseMs + d;
    }
};

inline constexpr std::size_t kMaxFlyMessagesPerPump = 256u;

template <class Next>
inline std::size_t pumpFlyMessages(Next&& next) {
    std::size_t dispatched = 0u;
    while (dispatched < kMaxFlyMessagesPerPump && static_cast<bool>(next())) {
        ++dispatched;
    }
    return dispatched;
}

inline bool canAcceptFlyWindowInput(bool quitRequested, bool sameWindow) noexcept {
    return !quitRequested && sameWindow;
}

inline bool canAcceptForegroundInputPolicy(const FlyWindowFocusSnapshot& snap,
                                           bool trackedFocus,
                                           bool inMenuLoop,
                                           bool inSizeMove,
                                           bool quitRequested = false) noexcept {
    return canAcceptFlyWindowInput(quitRequested, snap.hasHwnd) &&
           trackedFocus &&
           !inMenuLoop &&
           !inSizeMove &&
           hasForegroundFocusEligibility(snap);
}

inline bool canBeginCursorEngage(bool canAcceptForegroundInput,
                                 bool hasCursorHold,
                                 bool anyThreadCaptureActive) noexcept {
    return canAcceptForegroundInput && !hasCursorHold && !anyThreadCaptureActive;
}

inline bool canCompleteCursorEngage(bool canAcceptForegroundInput,
                                    bool ownsCapture) noexcept {
    return canAcceptForegroundInput && ownsCapture;
}

enum class FlyCaptureChangeAction : std::uint8_t {
    Ignore = 0,
    ClearInputAndDisengage = 1,
};

inline FlyCaptureChangeAction evaluateCaptureChanged(bool newCaptureIsSelf,
                                                     bool releasingOwnCapture) noexcept {
    if (newCaptureIsSelf || releasingOwnCapture) {
        return FlyCaptureChangeAction::Ignore;
    }
    return FlyCaptureChangeAction::ClearInputAndDisengage;
}

enum class FlyFrameSafetyAction : std::uint8_t {
    None = 0,
    LoseFocusAndReset = 1,
    LostCaptureAndDisengage = 2,
};

inline FlyFrameSafetyAction evaluateFrameWindowSafety(const FlyWindowFocusSnapshot& snap,
                                                      bool trackedFocus,
                                                      bool inMenuLoop,
                                                      bool inSizeMove,
                                                      bool hasCursorHold,
                                                      bool ownsCapture) noexcept {
    if (!hasForegroundFocusEligibility(snap)) {
        return FlyFrameSafetyAction::LoseFocusAndReset;
    }
    if (hasCursorHold &&
        (!ownsCapture || !canAcceptForegroundInputPolicy(snap, trackedFocus, inMenuLoop, inSizeMove))) {
        return FlyFrameSafetyAction::LostCaptureAndDisengage;
    }
    return FlyFrameSafetyAction::None;
}

struct FlyInputState {
    bool hasFocus = false;
    bool engaged = false;

    bool keyW = false;
    bool keyA = false;
    bool keyS = false;
    bool keyD = false;
    bool keyQ = false;
    bool keyE = false;
    bool keyLeftShift = false;
    bool keyRightShift = false;
    bool keyLeftCtrl = false;
    bool keyRightCtrl = false;
    bool keyLeftAlt = false;
    bool keyRightAlt = false;
    bool keyLeftWin = false;
    bool keyRightWin = false;
    bool keyEsc = false;

    double pendingMouseX = 0.0;
    double pendingMouseY = 0.0;

    bool hasSystemModifier() const noexcept {
        return keyLeftCtrl || keyRightCtrl ||
               keyLeftAlt || keyRightAlt ||
               keyLeftWin || keyRightWin;
    }

    void clearKeys() noexcept {
        keyW = false;
        keyA = false;
        keyS = false;
        keyD = false;
        keyQ = false;
        keyE = false;
        keyLeftShift = false;
        keyRightShift = false;
        keyLeftCtrl = false;
        keyRightCtrl = false;
        keyLeftAlt = false;
        keyRightAlt = false;
        keyLeftWin = false;
        keyRightWin = false;
        keyEsc = false;
    }

    void clearMouseDelta() noexcept {
        pendingMouseX = 0.0;
        pendingMouseY = 0.0;
    }

    void clearAll() noexcept {
        clearKeys();
        clearMouseDelta();
        engaged = false;
    }

    FlyEscAction onRawKeyboard(USHORT vkey,
                               USHORT makeCode,
                               USHORT flags,
                               bool externalSystemModifier = false) noexcept {
        if (!hasFocus || vkey == 0xFFu) {
            return FlyEscAction::None;
        }
        const bool keyUp = (flags & RI_KEY_BREAK) != 0u;
        const bool keyDown = !keyUp;

        switch (vkey) {
            case VK_LCONTROL:
                keyLeftCtrl = keyDown;
                return FlyEscAction::None;
            case VK_RCONTROL:
                keyRightCtrl = keyDown;
                return FlyEscAction::None;
            case VK_CONTROL:
                if ((flags & RI_KEY_E1) != 0u) {
                    return FlyEscAction::None;
                }
                if ((flags & RI_KEY_E0) != 0u) {
                    keyRightCtrl = keyDown;
                } else {
                    keyLeftCtrl = keyDown;
                }
                return FlyEscAction::None;
            case VK_LMENU:
                keyLeftAlt = keyDown;
                return FlyEscAction::None;
            case VK_RMENU:
                keyRightAlt = keyDown;
                return FlyEscAction::None;
            case VK_MENU:
                if ((flags & RI_KEY_E1) != 0u) {
                    return FlyEscAction::None;
                }
                if ((flags & RI_KEY_E0) != 0u) {
                    keyRightAlt = keyDown;
                } else {
                    keyLeftAlt = keyDown;
                }
                return FlyEscAction::None;
            case VK_LWIN:
                keyLeftWin = keyDown;
                return FlyEscAction::None;
            case VK_RWIN:
                keyRightWin = keyDown;
                return FlyEscAction::None;
            default:
                break;
        }

        const bool systemModifier = externalSystemModifier || hasSystemModifier();
        const auto updateKey = [keyDown, systemModifier](bool& slot) noexcept {
            if (!keyDown) {
                slot = false;
            } else if (!systemModifier) {
                slot = true;
            }
        };

        switch (vkey) {
            case 'W':
                updateKey(keyW);
                break;
            case 'A':
                updateKey(keyA);
                break;
            case 'S':
                updateKey(keyS);
                break;
            case 'D':
                updateKey(keyD);
                break;
            case 'Q':
                updateKey(keyQ);
                break;
            case 'E':
                updateKey(keyE);
                break;
            case VK_LSHIFT:
                updateKey(keyLeftShift);
                break;
            case VK_RSHIFT:
                updateKey(keyRightShift);
                break;
            case VK_SHIFT: {
                // Ignore fake E0/E1-prefixed shift scancodes synthesized for extended keys.
                if ((flags & (RI_KEY_E0 | RI_KEY_E1)) != 0u) {
                    break;
                }
                const UINT mapped = MapVirtualKeyW(makeCode, MAPVK_VSC_TO_VK_EX);
                if (mapped == VK_RSHIFT) {
                    updateKey(keyRightShift);
                } else {
                    updateKey(keyLeftShift);
                }
                break;
            }
            case VK_ESCAPE: {
                if (keyDown) {
                    if (!keyEsc) {
                        keyEsc = true;
                        if (engaged) {
                            return FlyEscAction::DisengageCursor;
                        }
                        return systemModifier ? FlyEscAction::None
                                              : FlyEscAction::CloseWindow;
                    }
                } else {
                    keyEsc = false;
                }
                break;
            }
            default:
                break;
        }
        return FlyEscAction::None;
    }

    void onRawMouse(const RAWMOUSE& mouse) noexcept {
        if (!hasFocus || !engaged) {
            return;
        }
        if ((mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0u) {
            return;
        }
        pendingMouseX += static_cast<double>(mouse.lLastX);
        pendingMouseY += static_cast<double>(mouse.lLastY);
    }

    FlyInput consumeFrameInput() noexcept {
        FlyInput out{};
        if (hasFocus) {
            out.forward = (keyW ? 1.f : 0.f) - (keyS ? 1.f : 0.f);
            out.right = (keyD ? 1.f : 0.f) - (keyA ? 1.f : 0.f);
            out.up = (keyE ? 1.f : 0.f) - (keyQ ? 1.f : 0.f);
            out.fast = keyLeftShift || keyRightShift;
            if (engaged) {
                const float dx = static_cast<float>(pendingMouseX);
                const float dy = static_cast<float>(pendingMouseY);
                out.mouseX = std::isfinite(dx) ? dx : 0.f;
                out.mouseY = std::isfinite(dy) ? dy : 0.f;
            } else {
                out.mouseX = 0.f;
                out.mouseY = 0.f;
            }
        }
        clearMouseDelta();
        return out;
    }
};

struct FlyWindowHostTestAccess;

class FlyWindowHost {
public:
    static constexpr DWORD kWindowStyle =
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    static constexpr DWORD kWindowExStyle = 0u;
    static constexpr double kMaxDtSeconds = 0.1;

    FlyWindowHost() noexcept = default;
    ~FlyWindowHost() noexcept {
        teardown();
    }

    FlyWindowHost(const FlyWindowHost&) = delete;
    FlyWindowHost& operator=(const FlyWindowHost&) = delete;
    FlyWindowHost(FlyWindowHost&&) = delete;
    FlyWindowHost& operator=(FlyWindowHost&&) = delete;

    bool initialize(ID3D11Device* device,
                    ID3D11DeviceContext* context,
                    unsigned width,
                    unsigned height) noexcept {
        return initializeWithMode(
            device, context, width, height, FlyWindowMode::FreeFly, WalkWindowOptions{});
    }

    bool initializeWalk(ID3D11Device* device,
                        ID3D11DeviceContext* context,
                        unsigned width,
                        unsigned height,
                        const WalkWindowOptions& options = {}) noexcept {
        return initializeWithMode(
            device, context, width, height, FlyWindowMode::Walk, options);
    }

    FlyWindowMode mode() const noexcept { return mode_; }
    const WalkDevice& walkDevice() const noexcept { return walkDevice_; }

    template <class RenderCallback>
    int runLoop(FlyPose initial, RenderCallback& callback) {
        FlyPose pose = initial;
        auto prepareFrame = [&](float dtSeconds, std::uint64_t /*nowMs*/) noexcept {
            const FlyInput frameInput = input_.consumeFrameInput();
            stepFly(pose, frameInput, dtSeconds);
        };
        auto renderFrame = [&](ID3D11RenderTargetView* rtv) {
            callback(static_cast<const FlyPose&>(pose), rtv);
        };
        return runLoopInternal(prepareFrame, renderFrame);
    }

    template <class RenderCallback>
    int runWalkLoop(RenderCallback& callback) {
        if (mode_ != FlyWindowMode::Walk) {
            return 1;
        }
        WalkWindowFrame frame{};
        auto prepareFrame = [&](float dtSeconds, std::uint64_t nowMs) noexcept {
            const bool foregroundEligible = canAcceptForegroundInput();
            const WalkDeviceSample sample =
                walkDevice_.pollFrame(foregroundEligible, dtSeconds, nowMs);
            frame = WalkWindowFrame{};
            frame.input = sample.input;
            frame.raw = sample.raw;
            frame.pad = sample.pad;
            frame.dtSeconds = dtSeconds;
            frame.focused = sample.focused;
            frame.cursorEngaged = sample.cursorEngaged;
            frame.controllerConnected = sample.controllerConnected;
            frame.controllerSlot = sample.controllerSlot;
            frame.actions = sample.actions;
        };
        auto renderFrame = [&](ID3D11RenderTargetView* rtv) {
            if constexpr (std::is_invocable_r_v<void, RenderCallback&,
                                                const WalkWindowFrame&,
                                                ID3D11RenderTargetView*>) {
                callback(static_cast<const WalkWindowFrame&>(frame), rtv);
            } else {
                callback(static_cast<const pp::input::WalkInput&>(frame.input),
                         frame.dtSeconds,
                         rtv);
            }
        };
        return runLoopInternal(prepareFrame, renderFrame);
    }

    void teardown() noexcept {
        quitRequested_ = true;
        occlusion_.reset();
        loseFocusAndResetInput();
        walkDevice_.reset();
        mode_ = FlyWindowMode::FreeFly;
        unregisterRawInput();
        releaseSwapChainResources();

        if (hwnd_) {
            HWND target = hwnd_;
            hwnd_ = nullptr;
            destroyAndDetachWindow(target);
        }
        if (classRegistered_) {
            UnregisterClassW(className_, hInstance_);
            classRegistered_ = false;
        }
        context_.reset();
        width_ = 0u;
        height_ = 0u;
        rawInputBuffer_.clear();
        wasMinimized_ = false;
        quitRequested_ = false;
    }

private:
    friend struct FlyWindowHostTestAccess;

    bool initializeWithMode(ID3D11Device* device,
                            ID3D11DeviceContext* context,
                            unsigned width,
                            unsigned height,
                            FlyWindowMode mode,
                            const WalkWindowOptions& walkOptions) noexcept {
        teardown();

        if (!device || !context) {
            return false;
        }
        if (context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
            return false;
        }
        {
            FlyComRef<ID3D11Device> contextDevice;
            context->GetDevice(contextDevice.put());
            if (contextDevice.get() != device) {
                return false;
            }
        }
        constexpr unsigned kMaxDim = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
        if (width == 0u || height == 0u || width > kMaxDim || height > kMaxDim) {
            return false;
        }
        if (width > static_cast<unsigned>((std::numeric_limits<LONG>::max)() / 2) ||
            height > static_cast<unsigned>((std::numeric_limits<LONG>::max)() / 2)) {
            return false;
        }

        mode_ = mode;
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.configure(walkOptions.input, walkOptions.device);
        }

        context_ = FlyComRef<ID3D11DeviceContext>::acquire(context);
        if (!context_) {
            teardown();
            return false;
        }
        width_ = width;
        height_ = height;
        hInstance_ = GetModuleHandleW(nullptr);
        formatFlyWindowClassName(className_, reinterpret_cast<std::uintptr_t>(this));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = &FlyWindowHost::windowProc;
        wc.hInstance = hInstance_;
        wc.hCursor = loadArrowCursor();
        wc.lpszClassName = className_;
        if (RegisterClassExW(&wc) == 0u) {
            teardown();
            return false;
        }
        classRegistered_ = true;

        RECT rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        if (!AdjustWindowRectEx(&rect, kWindowStyle, FALSE, kWindowExStyle)) {
            teardown();
            return false;
        }
        const int outerWidth = static_cast<int>(rect.right - rect.left);
        const int outerHeight = static_cast<int>(rect.bottom - rect.top);
        if (outerWidth <= 0 || outerHeight <= 0) {
            teardown();
            return false;
        }

        const wchar_t* windowTitle = L"Primal Prey / Free-Fly";
        if (mode_ == FlyWindowMode::Walk) {
            windowTitle = (walkOptions.title != nullptr && walkOptions.title[0] != L'\0')
                              ? walkOptions.title
                              : L"Primal Prey / Walk";
        }

        // No WS_VISIBLE / WS_EX_TOPMOST: window is shown via SetWindowPos(SWP_NOACTIVATE | SWP_SHOWWINDOW)
        // so it never activates or steals focus.
        const HWND createdHwnd = CreateWindowExW(
            kWindowExStyle,
            className_,
            windowTitle,
            kWindowStyle,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            outerWidth,
            outerHeight,
            nullptr,
            nullptr,
            hInstance_,
            this);
        auto failStartup = [&]() noexcept -> bool {
            if (createdHwnd != nullptr && createdHwnd != hwnd_) {
                releaseSwapChainResources();
                destroyAndDetachWindow(createdHwnd);
            }
            teardown();
            return false;
        };
        if (!canContinueStartup(createdHwnd)) {
            return failStartup();
        }

        if (!createSwapChainAndRtv(device, createdHwnd) ||
            !canContinueStartup(createdHwnd) ||
            !context_ ||
            !swapChain_ ||
            !backBufferRtv_) {
            return failStartup();
        }

        if (!registerForegroundRawInput(createdHwnd) ||
            !canContinueStartup(createdHwnd) ||
            !context_ ||
            !swapChain_ ||
            !backBufferRtv_) {
            return failStartup();
        }

        // Show without activating or stealing focus from the user's current foreground window.
        // Use SetWindowPos rather than ShowWindow(..., SW_SHOWNOACTIVATE) because Windows
        // overrides the first ShowWindow() call in a process with STARTUPINFO::wShowWindow
        // (typically SW_SHOWNORMAL), which would activate the window and steal focus.
        if (!SetWindowPos(
                createdHwnd,
                nullptr,
                0,
                0,
                0,
                0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                    SWP_NOACTIVATE | SWP_SHOWWINDOW) ||
            !canContinueStartup(createdHwnd) ||
            !context_ ||
            !swapChain_ ||
            !backBufferRtv_) {
            return failStartup();
        }
        return true;
    }

    template <class PrepareFrameFn, class RenderFrameFn>
    int runLoopInternal(PrepareFrameFn& prepareFrame, RenderFrameFn& renderFrame) {
        using Clock = std::chrono::steady_clock;

        const auto loopStart = Clock::now();
        auto lastTick = loopStart;
        int exitCode = 0;

        auto steadyElapsedMs = [&](Clock::time_point tp) noexcept -> std::uint64_t {
            const auto elapsed = tp - loopStart;
            if (elapsed <= Clock::duration::zero()) {
                return 0u;
            }
            return static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
        };

        auto steadyNowMs = [&]() noexcept -> std::uint64_t {
            return steadyElapsedMs(Clock::now());
        };

        auto waitForMessageOrTimeout = [&](DWORD timeoutMs) noexcept {
            if (timeoutMs == 0u || !isHostAlive()) {
                return;
            }
            const DWORD waitResult = MsgWaitForMultipleObjectsEx(
                0u, nullptr, timeoutMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (waitResult == WAIT_FAILED && isHostAlive()) {
                Sleep(timeoutMs < 16u ? timeoutMs : 16u);
            }
        };

        occlusion_.reset();

        while (isHostAlive()) {
            // Cap each pump so continuous input cannot starve presentation or occlusion probes.
            pumpFlyMessages([&]() noexcept -> bool {
                if (!isHostAlive()) {
                    return false;
                }
                return pumpOneMessage(exitCode) && isHostAlive();
            });
            if (!isHostAlive()) {
                break;
            }

            if (IsIconic(hwnd_)) {
                wasMinimized_ = true;
                occlusion_.onMinimized();
                loseFocusAndResetInput();
                lastTick = Clock::now();
                waitForMessageOrTimeout(50u);
                continue;
            }

            FlyWindowFocusSnapshot focusSnap = captureFocusSnapshot(hwnd_);
            if (wasMinimized_) {
                const bool recovered = tryRecoverFocusOnRestore(focusSnap);
                if (!isHostAlive()) {
                    break;
                }
                focusSnap = captureFocusSnapshot(hwnd_);
                if (focusSnap.isIconic) {
                    wasMinimized_ = true;
                    occlusion_.onMinimized();
                    loseFocusAndResetInput();
                    lastTick = Clock::now();
                    waitForMessageOrTimeout(50u);
                    continue;
                }
                if (!recovered) {
                    wasMinimized_ = false;
                }
            }

            // Defensive foreground/focus/capture check so lost focus, disabled/hidden state,
            // or lost capture never leaves keys stuck or the cursor trapped.
            const FlyFrameSafetyAction frameSafety = evaluateFrameWindowSafety(
                focusSnap,
                input_.hasFocus,
                inMenuLoop_,
                inSizeMove_,
                hasCursorHold(),
                GetCapture() == hwnd_);
            if (frameSafety == FlyFrameSafetyAction::LoseFocusAndReset) {
                loseFocusAndResetInput();
            } else if (frameSafety == FlyFrameSafetyAction::LostCaptureAndDisengage) {
                clearInputAndDisengage();
            }
            if (!isHostAlive()) {
                break;
            }

            if (occlusion_.occluded) {
                // While DXGI reports DXGI_STATUS_OCCLUDED, skip scene updates and rendering,
                // keep cursor/input disengaged, and poll Present(0, DXGI_PRESENT_TEST) on a
                // message-aware throttled interval until visible again.
                clearInputAndDisengage();
                if (!isHostAlive()) {
                    break;
                }
                lastTick = Clock::now();

                const FlyOccludedStep step = occlusion_.evaluateStep(steadyNowMs());
                if (step.kind == FlyOccludedStepKind::Wait) {
                    waitForMessageOrTimeout(static_cast<DWORD>(step.waitMs));
                    continue;
                }

                HRESULT testHr = S_OK;
                bool probeStillValid = false;
                {
                    FlyFrameRefScope probeRefScope{activeFrameRefDepth_};
                    FlyComRef<ID3D11DeviceContext> probeContext =
                        FlyComRef<ID3D11DeviceContext>::acquire(context_.get());
                    FlyComRef<IDXGISwapChain> probeSwapChain =
                        FlyComRef<IDXGISwapChain>::acquire(swapChain_.get());
                    FlyComRef<ID3D11RenderTargetView> probeRtv =
                        FlyComRef<ID3D11RenderTargetView>::acquire(backBufferRtv_.get());
                    if (!probeContext ||
                        context_.get() != probeContext.get() ||
                        !canPresentFrame(quitRequested_,
                                         hwnd_ != nullptr && IsWindow(hwnd_) != FALSE,
                                         swapChain_.get(),
                                         probeSwapChain.get(),
                                         backBufferRtv_.get(),
                                         probeRtv.get())) {
                        probeRtv.reset();
                        if (probeContext) {
                            probeContext->Flush();
                        }
                        probeSwapChain.reset();
                        probeContext.reset();
                        break;
                    }

                    testHr = probeSwapChain->Present(0u, DXGI_PRESENT_TEST);
                    probeStillValid =
                        context_.get() != nullptr &&
                        context_.get() == probeContext.get() &&
                        canPresentFrame(
                            quitRequested_,
                            hwnd_ != nullptr && IsWindow(hwnd_) != FALSE,
                            swapChain_.get(),
                            probeSwapChain.get(),
                            backBufferRtv_.get(),
                            probeRtv.get());
                    probeRtv.reset();
                    if (!probeStillValid && probeContext) {
                        probeContext->Flush();
                    }
                    probeSwapChain.reset();
                    probeContext.reset();
                }

                if (!probeStillValid) {
                    break;
                }

                const FlyPresentAction testAction = occlusion_.onTestPresentResult(
                    classifyFlyPresentResult(testHr), steadyNowMs());
                if (testAction == FlyPresentAction::Fail) {
                    exitCode = 1;
                    break;
                }
                // Reset frame clock on recovery (and while staying occluded) and loop back
                // through the message pump before resuming scene updates and rendering.
                lastTick = Clock::now();
                continue;
            }

            const auto now = Clock::now();
            double dt = std::chrono::duration<double>(now - lastTick).count();
            lastTick = now;
            if (!std::isfinite(dt) || dt < 0.0) {
                dt = 0.0;
            } else if (dt > kMaxDtSeconds) {
                dt = kMaxDtSeconds;
            }

            prepareFrame(static_cast<float>(dt), steadyElapsedMs(now));

            // Hold local COM references through callback and Present so synchronous close/destroy
            // during callback cannot release borrowed context/swapchain/RTV pointers out from
            // under us. Track active frame-ref depth so reentrant WM_CLOSE/WM_DESTROY defers
            // swapchain release and DestroyWindow until local refs are released and host teardown
            // runs.
            FlyFrameRefScope frameRefScope{activeFrameRefDepth_};
            FlyComRef<ID3D11DeviceContext> frameContext =
                FlyComRef<ID3D11DeviceContext>::acquire(context_.get());
            FlyComRef<IDXGISwapChain> frameSwapChain =
                FlyComRef<IDXGISwapChain>::acquire(swapChain_.get());
            FlyComRef<ID3D11RenderTargetView> frameRtv =
                FlyComRef<ID3D11RenderTargetView>::acquire(backBufferRtv_.get());
            if (!frameContext || !frameSwapChain || !frameRtv) {
                break;
            }

            auto isFrameStillValid = [&]() noexcept {
                return context_.get() != nullptr &&
                       context_.get() == frameContext.get() &&
                       canPresentFrame(quitRequested_,
                                       hwnd_ != nullptr && IsWindow(hwnd_) != FALSE,
                                       swapChain_.get(),
                                       frameSwapChain.get(),
                                       backBufferRtv_.get(),
                                       frameRtv.get());
            };

            // Always unbind OM and release local COM refs in order (RTV, swapchain, context) on
            // scope exit. Flush the immediate context on exceptions, early exits, occlusion
            // transitions, or teardown/invalidation, but avoid a redundant Flush after a
            // successful ordinary Present while the host swapchain/RTV remain valid.
            FlyFrameCleanup frameCleanup{
                frameContext, frameSwapChain, frameRtv, isFrameStillValid};

            if (!isFrameStillValid()) {
                break;
            }

            ID3D11RenderTargetView* rtv = frameRtv.get();
            frameContext->OMSetRenderTargets(1u, &rtv, nullptr);
            D3D11_VIEWPORT viewport{};
            viewport.TopLeftX = 0.f;
            viewport.TopLeftY = 0.f;
            viewport.Width = static_cast<float>(width_);
            viewport.Height = static_cast<float>(height_);
            viewport.MinDepth = 0.f;
            viewport.MaxDepth = 1.f;
            frameContext->RSSetViewports(1u, &viewport);

            renderFrame(rtv);

            if (!isFrameStillValid()) {
                break;
            }

            if (IsIconic(hwnd_)) {
                wasMinimized_ = true;
                occlusion_.onMinimized();
                loseFocusAndResetInput();
                lastTick = Clock::now();
                continue;
            }

            const HRESULT presentHr = frameSwapChain->Present(1u, 0u);
            if (!isFrameStillValid()) {
                break;
            }
            const FlyPresentAction presentAction = occlusion_.onPresentResult(
                classifyFlyPresentResult(presentHr), steadyNowMs());
            if (presentAction == FlyPresentAction::EnterOccluded) {
                clearInputAndDisengage();
                lastTick = Clock::now();
                continue;
            }
            if (presentAction == FlyPresentAction::Fail) {
                exitCode = 1;
                break;
            }
            frameCleanup.flushContext = shouldFlushFrameCleanup(
                true, isFrameStillValid(), presentHr, presentAction);
        }

        occlusion_.reset();
        loseFocusAndResetInput();
        return exitCode;
    }

    bool isWindowAlive() const noexcept {
        return !quitRequested_ && hwnd_ != nullptr;
    }

    bool isHostAlive() const noexcept {
        return isWindowAlive() && context_ &&
               swapChain_ && backBufferRtv_;
    }

    bool pumpOneMessage(int& exitCode) noexcept {
        if (!isWindowAlive()) {
            return false;
        }
        const HWND hostHwnd = hwnd_;
        MSG msg{};
        if (PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE) == FALSE) {
            return false;
        }
        if (msg.message == WM_QUIT) {
            quitRequested_ = true;
            exitCode = static_cast<int>(msg.wParam);
            return false;
        }
        if (!isWindowAlive()) {
            // PeekMessageW(..., nullptr, ..., PM_REMOVE) may synchronously dispatch a
            // sent shutdown message before removing a queued message for another live
            // same-thread window; deliver it once without translating before stopping.
            if (msg.hwnd != nullptr &&
                msg.hwnd != hostHwnd &&
                msg.hwnd != hwnd_ &&
                IsWindow(msg.hwnd) != FALSE &&
                GetWindowThreadProcessId(msg.hwnd, nullptr) == GetCurrentThreadId()) {
                DispatchMessageW(&msg);
            }
            return false;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        return isWindowAlive();
    }

    bool canContinueStartup(HWND expectedHwnd) const noexcept {
        return canContinueFlyStartup(
            quitRequested_,
            expectedHwnd != nullptr && hwnd_ == expectedHwnd,
            expectedHwnd != nullptr && IsWindow(expectedHwnd) != FALSE);
    }

    void detachWindowUserData(HWND target) noexcept {
        if (target &&
            IsWindow(target) &&
            GetWindowLongPtrW(target, GWLP_USERDATA) == reinterpret_cast<LONG_PTR>(this)) {
            SetWindowLongPtrW(target, GWLP_USERDATA, 0);
        }
    }

    void destroyAndDetachWindow(HWND target) noexcept {
        if (!target) {
            return;
        }
        if (IsWindow(target)) {
            DestroyWindow(target);
            detachWindowUserData(target);
        }
    }

    void releaseSwapChainResources() noexcept {
        const bool hadResources = static_cast<bool>(backBufferRtv_) || static_cast<bool>(swapChain_);
        if (!hadResources) {
            return;
        }
        // Keep activeFrameRefDepth_ non-zero while COM releases/Flush are on the stack so
        // reentrant WM_CLOSE/WM_DESTROY cannot reenter resource teardown or destroy hwnd_
        // before IDXGISwapChain::Release() returns.
        FlyFrameRefScope releaseScope{activeFrameRefDepth_};
        if (context_) {
            context_->OMSetRenderTargets(0u, nullptr, nullptr);
        }
        backBufferRtv_.reset();
        if (context_) {
            context_->Flush();
        }
        swapChain_.reset();
    }

    bool createSwapChainAndRtv(ID3D11Device* device, HWND targetHwnd) noexcept {
        if (!canContinueStartup(targetHwnd)) {
            return false;
        }

        // Defer reentrant WM_CLOSE/WM_DESTROY DestroyWindow and keep COM ownership local
        // until all startup calls succeed and the window is still live and unclosed.
        FlyFrameRefScope startupRefScope{activeFrameRefDepth_};

        FlyComRef<IDXGIDevice> dxgiDevice;
        if (FAILED(device->QueryInterface(
                __uuidof(IDXGIDevice),
                reinterpret_cast<void**>(dxgiDevice.put()))) ||
            !dxgiDevice) {
            return false;
        }

        FlyComRef<IDXGIAdapter> adapter;
        if (FAILED(dxgiDevice->GetAdapter(adapter.put())) || !adapter) {
            return false;
        }

        FlyComRef<IDXGIFactory> factory;
        if (FAILED(adapter->GetParent(
                __uuidof(IDXGIFactory),
                reinterpret_cast<void**>(factory.put()))) ||
            !factory) {
            return false;
        }

        if (!canContinueStartup(targetHwnd)) {
            return false;
        }

        FlyComRef<IDXGISwapChain> localSwapChain;
        {
            FlyComRef<IDXGIFactory2> factory2;
            if (SUCCEEDED(factory->QueryInterface(
                    __uuidof(IDXGIFactory2),
                    reinterpret_cast<void**>(factory2.put()))) &&
                factory2) {
                DXGI_SWAP_CHAIN_DESC1 desc1{};
                desc1.Width = width_;
                desc1.Height = height_;
                desc1.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                desc1.Stereo = FALSE;
                desc1.SampleDesc.Count = 1u;
                desc1.SampleDesc.Quality = 0u;
                desc1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                desc1.BufferCount = 2u;
                desc1.Scaling = DXGI_SCALING_STRETCH;
                desc1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                desc1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
                desc1.Flags = 0u;

                FlyComRef<IDXGISwapChain1> swapChain1;
                HRESULT hr = factory2->CreateSwapChainForHwnd(
                    device, targetHwnd, &desc1, nullptr, nullptr, swapChain1.put());
                if (!canContinueStartup(targetHwnd)) {
                    return false;
                }
                if (FAILED(hr)) {
                    desc1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
                    hr = factory2->CreateSwapChainForHwnd(
                        device, targetHwnd, &desc1, nullptr, nullptr, swapChain1.put());
                    if (!canContinueStartup(targetHwnd)) {
                        return false;
                    }
                }
                if (SUCCEEDED(hr) && swapChain1) {
                    swapChain1->QueryInterface(
                        __uuidof(IDXGISwapChain),
                        reinterpret_cast<void**>(localSwapChain.put()));
                }
            }
        }

        if (!canContinueStartup(targetHwnd)) {
            return false;
        }

        if (!localSwapChain) {
            DXGI_SWAP_CHAIN_DESC desc{};
            desc.BufferDesc.Width = width_;
            desc.BufferDesc.Height = height_;
            desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1u;
            desc.SampleDesc.Quality = 0u;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2u;
            desc.OutputWindow = targetHwnd;
            desc.Windowed = TRUE;
            desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            desc.Flags = 0u;

            if (FAILED(factory->CreateSwapChain(
                    device, &desc, localSwapChain.put())) ||
                !localSwapChain ||
                !canContinueStartup(targetHwnd)) {
                return false;
            }
        }

        // Disable DXGI Alt+Enter fullscreen toggle and automatic window state changes.
        {
            FlyComRef<IDXGIFactory> swapChainFactory;
            if (SUCCEEDED(localSwapChain->GetParent(
                    __uuidof(IDXGIFactory),
                    reinterpret_cast<void**>(swapChainFactory.put()))) &&
                swapChainFactory) {
                swapChainFactory->MakeWindowAssociation(
                    targetHwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
            } else {
                factory->MakeWindowAssociation(
                    targetHwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
            }
        }
        if (!canContinueStartup(targetHwnd)) {
            return false;
        }

        FlyComRef<ID3D11RenderTargetView> localRtv;
        {
            FlyComRef<ID3D11Texture2D> backBuffer;
            if (FAILED(localSwapChain->GetBuffer(
                    0u,
                    __uuidof(ID3D11Texture2D),
                    reinterpret_cast<void**>(backBuffer.put()))) ||
                !backBuffer ||
                !canContinueStartup(targetHwnd)) {
                return false;
            }

            if (FAILED(device->CreateRenderTargetView(
                    backBuffer.get(), nullptr, localRtv.put())) ||
                !localRtv) {
                return false;
            }
        }

        if (!canContinueStartup(targetHwnd)) {
            return false;
        }

        swapChain_ = std::move(localSwapChain);
        backBufferRtv_ = std::move(localRtv);
        return true;
    }

    bool registerForegroundRawInput(HWND targetHwnd) noexcept {
        if (!canContinueStartup(targetHwnd)) {
            return false;
        }
        // Foreground-only raw mouse and raw keyboard: explicitly NO RIDEV_INPUTSINK,
        // NO RIDEV_NOLEGACY, and NO global input hooks.
        RAWINPUTDEVICE devices[2]{};
        devices[0].usUsagePage = 0x01u;
        devices[0].usUsage = 0x02u; // HID Generic Desktop: Mouse
        devices[0].dwFlags = 0u;
        devices[0].hwndTarget = targetHwnd;

        devices[1].usUsagePage = 0x01u;
        devices[1].usUsage = 0x06u; // HID Generic Desktop: Keyboard
        devices[1].dwFlags = 0u;
        devices[1].hwndTarget = targetHwnd;

        if (!RegisterRawInputDevices(devices, 2u, sizeof(RAWINPUTDEVICE))) {
            return false;
        }
        rawInputRegistered_ = true;
        return true;
    }

    void unregisterRawInput() noexcept {
        if (!rawInputRegistered_) {
            return;
        }
        RAWINPUTDEVICE devices[2]{};
        devices[0].usUsagePage = 0x01u;
        devices[0].usUsage = 0x02u;
        devices[0].dwFlags = RIDEV_REMOVE;
        devices[0].hwndTarget = nullptr;

        devices[1].usUsagePage = 0x01u;
        devices[1].usUsage = 0x06u;
        devices[1].dwFlags = RIDEV_REMOVE;
        devices[1].hwndTarget = nullptr;

        RegisterRawInputDevices(devices, 2u, sizeof(RAWINPUTDEVICE));
        rawInputRegistered_ = false;
    }

    void hideCursorBalanced() noexcept {
        if (cursorHideCount_ > 0) {
            return;
        }
        while (cursorHideCount_ < 32) {
            const int count = ShowCursor(FALSE);
            ++cursorHideCount_;
            if (count < 0) {
                break;
            }
        }
    }

    void restoreCursorBalanced() noexcept {
        while (cursorHideCount_ > 0) {
            ShowCursor(TRUE);
            --cursorHideCount_;
        }
    }

    bool hasCursorHold() const noexcept {
        return input_.engaged || cursorClipped_ || cursorCaptured_ || (cursorHideCount_ > 0);
    }

    static FlyWindowFocusSnapshot captureFocusSnapshot(HWND target) noexcept {
        FlyWindowFocusSnapshot snap{};
        if (!target) {
            return snap;
        }
        snap.hasHwnd = true;
        snap.isForeground = (GetForegroundWindow() == target);
        snap.isActive = (GetActiveWindow() == target);
        snap.hasKeyboardFocus = (GetFocus() == target);
        snap.isVisible = (IsWindowVisible(target) != FALSE);
        snap.isEnabled = (IsWindowEnabled(target) != FALSE);
        snap.isIconic = (IsIconic(target) != FALSE);
        return snap;
    }

    void releaseOwnedCapture() noexcept {
        if (hwnd_ && GetCapture() == hwnd_) {
            const bool prevReleasing = releasingCapture_;
            releasingCapture_ = true;
            ReleaseCapture();
            releasingCapture_ = prevReleasing;
        }
    }

    bool canAcceptWindowInput(HWND target) const noexcept {
        return canAcceptFlyWindowInput(
            quitRequested_, target != nullptr && hwnd_ == target);
    }

    bool canAcceptForegroundInput() const noexcept {
        if (!canAcceptWindowInput(hwnd_)) {
            return false;
        }
        return canAcceptForegroundInputPolicy(
            captureFocusSnapshot(hwnd_), input_.hasFocus, inMenuLoop_, inSizeMove_, quitRequested_);
    }

    void engageCursor(bool fromPrimaryClick = false) noexcept {
        if (occlusion_.occluded ||
            !canBeginCursorEngage(
                canAcceptForegroundInput(), hasCursorHold(), GetCapture() != nullptr)) {
            return;
        }
        RECT clientRect{};
        if (!GetClientRect(hwnd_, &clientRect)) {
            return;
        }
        POINT tl{clientRect.left, clientRect.top};
        POINT br{clientRect.right, clientRect.bottom};
        if (!ClientToScreen(hwnd_, &tl) || !ClientToScreen(hwnd_, &br) ||
            br.x <= tl.x || br.y <= tl.y) {
            return;
        }
        RECT clipRect{tl.x, tl.y, br.x, br.y};

        SetCapture(hwnd_);
        if (!canCompleteCursorEngage(canAcceptForegroundInput(), GetCapture() == hwnd_)) {
            releaseOwnedCapture();
            return;
        }
        cursorCaptured_ = true;

        if (!ClipCursor(&clipRect)) {
            cursorCaptured_ = false;
            releaseOwnedCapture();
            return;
        }
        cursorClipped_ = true;
        hideCursorBalanced();
        SetCursor(nullptr);
        input_.clearMouseDelta();
        input_.engaged = true;
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.setCursorEngaged(true, fromPrimaryClick);
        }
    }

    void disengageCursor() noexcept {
        const bool wasEngaged = hasCursorHold();
        input_.engaged = false;
        input_.clearMouseDelta();
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.setCursorEngaged(false);
        }

        if (cursorClipped_) {
            ClipCursor(nullptr);
            cursorClipped_ = false;
        }
        restoreCursorBalanced();
        if (cursorCaptured_) {
            // Clear flag and guard self-release because ReleaseCapture sends WM_CAPTURECHANGED synchronously.
            cursorCaptured_ = false;
            releaseOwnedCapture();
        }
        if (wasEngaged && hwnd_ && GetForegroundWindow() == hwnd_ &&
            !IsIconic(hwnd_) && IsWindowVisible(hwnd_)) {
            SetCursor(loadArrowCursor());
        }
    }

    void clearInputAndDisengage() noexcept {
        input_.clearAll();
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.clearInputAndDisengage();
        }
        disengageCursor();
    }

    void loseFocusAndResetInput() noexcept {
        input_.hasFocus = false;
        inMenuLoop_ = false;
        inSizeMove_ = false;
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.onFocusLost();
        }
        clearInputAndDisengage();
    }

    bool tryRecoverFocusOnRestore(const FlyWindowFocusSnapshot& focusSnap) noexcept {
        if (!canAcceptWindowInput(hwnd_)) {
            loseFocusAndResetInput();
            return false;
        }
        if (canRequestKeyboardFocusOnRestore(
                focusSnap,
                wasMinimized_,
                input_.hasFocus,
                inMenuLoop_,
                inSizeMove_,
                GetFocus() != nullptr)) {
            // If WM_ACTIVATE ran while minimized, DefWindowProcW skipped SetFocus(hwnd_).
            // Once un-minimized as the already-active foreground window with no thread focus,
            // complete keyboard focus assignment without auto-engaging cursor capture.
            clearInputAndDisengage();
            SetFocus(hwnd_);
            if (!canAcceptWindowInput(hwnd_)) {
                loseFocusAndResetInput();
                return false;
            }
            const FlyWindowFocusSnapshot postSnap = captureFocusSnapshot(hwnd_);
            if (input_.hasFocus && hasForegroundFocusEligibility(postSnap)) {
                wasMinimized_ = false;
                return true;
            }
            if (!canRecoverFocusOnRestore(
                    postSnap, wasMinimized_, input_.hasFocus, inMenuLoop_, inSizeMove_)) {
                return false;
            }
            wasMinimized_ = false;
            clearInputAndDisengage();
            input_.hasFocus = true;
            if (mode_ == FlyWindowMode::Walk) {
                walkDevice_.setFocus(true);
            }
            return true;
        }
        if (!canRecoverFocusOnRestore(
                focusSnap, wasMinimized_, input_.hasFocus, inMenuLoop_, inSizeMove_)) {
            return false;
        }
        wasMinimized_ = false;
        clearInputAndDisengage();
        input_.hasFocus = true;
        if (mode_ == FlyWindowMode::Walk) {
            walkDevice_.setFocus(true);
        }
        return true;
    }

    void handleRawInput(WPARAM wParam, LPARAM lParam) noexcept {
        if (GET_RAWINPUT_CODE_WPARAM(wParam) != RIM_INPUT || lParam == 0) {
            return;
        }
        if (!canAcceptWindowInput(hwnd_)) {
            loseFocusAndResetInput();
            return;
        }
        const FlyWindowFocusSnapshot focusSnap = captureFocusSnapshot(hwnd_);
        if (!hasForegroundFocusEligibility(focusSnap)) {
            loseFocusAndResetInput();
            return;
        }
        if (!canAcceptForegroundInputPolicy(
                focusSnap, input_.hasFocus, inMenuLoop_, inSizeMove_, quitRequested_)) {
            return;
        }

        UINT byteSize = 0u;
        const auto hRawInput = reinterpret_cast<HRAWINPUT>(lParam);
        if (GetRawInputData(hRawInput, RID_INPUT, nullptr, &byteSize, sizeof(RAWINPUTHEADER)) != 0u) {
            return;
        }
        if (byteSize < sizeof(RAWINPUTHEADER) || byteSize > (64u * 1024u)) {
            return;
        }
        try {
            if (rawInputBuffer_.size() < byteSize) {
                rawInputBuffer_.resize(byteSize);
            }
        } catch (...) {
            return;
        }
        const UINT copied = GetRawInputData(
            hRawInput, RID_INPUT, rawInputBuffer_.data(), &byteSize, sizeof(RAWINPUTHEADER));
        if (copied == static_cast<UINT>(-1) || copied != byteSize) {
            return;
        }

        const auto* raw = reinterpret_cast<const RAWINPUT*>(rawInputBuffer_.data());
        if (raw->header.dwType == RIM_TYPEMOUSE) {
            if (copied < offsetof(RAWINPUT, data.mouse) + sizeof(RAWMOUSE)) {
                return;
            }
            if (mode_ == FlyWindowMode::Walk) {
                const bool externalAltOrWin =
                    ((GetKeyState(VK_MENU) & 0x8000) != 0) ||
                    ((GetKeyState(VK_LWIN) & 0x8000) != 0) ||
                    ((GetKeyState(VK_RWIN) & 0x8000) != 0);
                walkDevice_.onRawMouse(raw->data.mouse, externalAltOrWin);
            } else {
                input_.onRawMouse(raw->data.mouse);
            }
        } else if (raw->header.dwType == RIM_TYPEKEYBOARD) {
            if (copied < offsetof(RAWINPUT, data.keyboard) + sizeof(RAWKEYBOARD)) {
                return;
            }
            const RAWKEYBOARD& kb = raw->data.keyboard;
            const bool externalAltOrWin =
                ((GetKeyState(VK_MENU) & 0x8000) != 0) ||
                ((GetKeyState(VK_LWIN) & 0x8000) != 0) ||
                ((GetKeyState(VK_RWIN) & 0x8000) != 0);
            const bool externalCtrl = ((GetKeyState(VK_CONTROL) & 0x8000) != 0);
            FlyEscAction escAction = FlyEscAction::None;
            if (mode_ == FlyWindowMode::Walk) {
                const WalkDeviceEscAction walkEsc = walkDevice_.onRawKeyboard(
                    kb.VKey, kb.MakeCode, kb.Flags, externalAltOrWin, externalCtrl);
                if (walkEsc == WalkDeviceEscAction::DisengageCursor) {
                    escAction = FlyEscAction::DisengageCursor;
                } else if (walkEsc == WalkDeviceEscAction::CloseWindow) {
                    escAction = FlyEscAction::CloseWindow;
                }
            } else {
                const bool externalSystemModifier = externalAltOrWin || externalCtrl;
                escAction =
                    input_.onRawKeyboard(kb.VKey, kb.MakeCode, kb.Flags, externalSystemModifier);
            }
            if (escAction == FlyEscAction::DisengageCursor) {
                disengageCursor();
            } else if (escAction == FlyEscAction::CloseWindow) {
                if (!PostMessageW(hwnd_, WM_CLOSE, 0u, 0)) {
                    quitRequested_ = true;
                }
            }
        }
    }

    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
        switch (msg) {
            case WM_INPUT: {
                handleRawInput(wParam, lParam);
                // DefWindowProcW performs required system cleanup for RIM_INPUT handles.
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
            case WM_MOUSEACTIVATE: {
                // Two-step focus safety: clicking an inactive client area focuses/raises the
                // window without delivering WM_LBUTTONDOWN and immediately trapping the cursor.
                if (mouseActivateResult(canAcceptForegroundInput(), LOWORD(lParam)) ==
                    MA_ACTIVATEANDEAT) {
                    return MA_ACTIVATEANDEAT;
                }
                break;
            }
            case WM_LBUTTONDOWN: {
                if (canAcceptForegroundInput()) {
                    const POINT pt{
                        static_cast<LONG>(static_cast<short>(LOWORD(lParam))),
                        static_cast<LONG>(static_cast<short>(HIWORD(lParam))),
                    };
                    RECT clientRect{};
                    if (GetClientRect(hwnd, &clientRect) && PtInRect(&clientRect, pt)) {
                        engageCursor(true);
                    }
                }
                return 0;
            }
            case WM_LBUTTONUP: {
                if (mode_ == FlyWindowMode::Walk) {
                    walkDevice_.onPrimaryMouseButtonUp();
                    return 0;
                }
                break;
            }
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MOUSEWHEEL: {
                if (mode_ == FlyWindowMode::Walk && input_.engaged) {
                    return 0;
                }
                break;
            }
            case WM_SETFOCUS: {
                if (!canAcceptWindowInput(hwnd)) {
                    loseFocusAndResetInput();
                    return 0;
                }
                const FlyWindowFocusSnapshot focusSnap = captureFocusSnapshot(hwnd);
                if (focusSnap.isIconic) {
                    wasMinimized_ = true;
                }
                const bool hadFocus = input_.hasFocus;
                input_.hasFocus = hasForegroundFocusEligibility(focusSnap);
                if (!input_.hasFocus) {
                    loseFocusAndResetInput();
                } else {
                    wasMinimized_ = false;
                    if (!hadFocus) {
                        input_.clearKeys();
                        input_.clearMouseDelta();
                    }
                    if (mode_ == FlyWindowMode::Walk) {
                        walkDevice_.setFocus(true);
                    }
                }
                return 0;
            }
            case WM_KILLFOCUS: {
                loseFocusAndResetInput();
                return 0;
            }
            case WM_ACTIVATE: {
                if (!canAcceptWindowInput(hwnd)) {
                    loseFocusAndResetInput();
                    return 0;
                }
                const WORD state = LOWORD(wParam);
                const BOOL minimized = (HIWORD(wParam) != 0u) ? TRUE : FALSE;
                const FlyWindowFocusSnapshot preSnap = captureFocusSnapshot(hwnd);
                if (minimized || preSnap.isIconic) {
                    wasMinimized_ = true;
                }
                if (state == WA_INACTIVE || minimized ||
                    !isActivationTargetEligible(preSnap)) {
                    loseFocusAndResetInput();
                    return 0;
                }
                // Let DefWindowProcW call SetFocus(hwnd) on user activation so system chords
                // (e.g. Alt+F4) and WM_SETFOCUS/WM_KILLFOCUS transitions work properly.
                const bool hadFocus = input_.hasFocus;
                const LRESULT result = DefWindowProcW(hwnd, msg, wParam, lParam);
                if (!canAcceptWindowInput(hwnd)) {
                    loseFocusAndResetInput();
                    return result;
                }
                const FlyWindowFocusSnapshot postSnap = captureFocusSnapshot(hwnd);
                if (postSnap.isIconic) {
                    wasMinimized_ = true;
                }
                input_.hasFocus = hasForegroundFocusEligibility(postSnap);
                if (!input_.hasFocus) {
                    loseFocusAndResetInput();
                } else {
                    wasMinimized_ = false;
                    if (!hadFocus) {
                        input_.clearKeys();
                        input_.clearMouseDelta();
                    }
                    if (mode_ == FlyWindowMode::Walk) {
                        walkDevice_.setFocus(true);
                    }
                }
                return result;
            }
            case WM_ACTIVATEAPP: {
                if (wParam == FALSE) {
                    loseFocusAndResetInput();
                }
                return 0;
            }
            case WM_ENABLE: {
                if (wParam == FALSE) {
                    loseFocusAndResetInput();
                }
                break;
            }
            case WM_SHOWWINDOW: {
                if (wParam == FALSE) {
                    loseFocusAndResetInput();
                }
                break;
            }
            case WM_CAPTURECHANGED: {
                const bool newCaptureIsSelf = (reinterpret_cast<HWND>(lParam) == hwnd);
                if (!newCaptureIsSelf) {
                    cursorCaptured_ = false;
                }
                if (evaluateCaptureChanged(newCaptureIsSelf, releasingCapture_) ==
                    FlyCaptureChangeAction::ClearInputAndDisengage) {
                    clearInputAndDisengage();
                }
                return 0;
            }
            case WM_CANCELMODE: {
                clearInputAndDisengage();
                break;
            }
            case WM_NCLBUTTONDOWN:
            case WM_NCRBUTTONDOWN: {
                clearInputAndDisengage();
                break;
            }
            case WM_ENTERMENULOOP: {
                inMenuLoop_ = true;
                clearInputAndDisengage();
                break;
            }
            case WM_EXITMENULOOP: {
                inMenuLoop_ = false;
                if (!canAcceptWindowInput(hwnd) ||
                    !hasForegroundFocusEligibility(captureFocusSnapshot(hwnd))) {
                    loseFocusAndResetInput();
                } else {
                    clearInputAndDisengage();
                }
                break;
            }
            case WM_ENTERSIZEMOVE: {
                inSizeMove_ = true;
                clearInputAndDisengage();
                break;
            }
            case WM_EXITSIZEMOVE: {
                inSizeMove_ = false;
                if (!canAcceptWindowInput(hwnd) ||
                    !hasForegroundFocusEligibility(captureFocusSnapshot(hwnd))) {
                    loseFocusAndResetInput();
                } else {
                    clearInputAndDisengage();
                }
                break;
            }
            case WM_MOVE: {
                if (hasCursorHold()) {
                    disengageCursor();
                }
                return 0;
            }
            case WM_DISPLAYCHANGE: {
                if (hasCursorHold()) {
                    disengageCursor();
                }
                break;
            }
            case WM_SIZE: {
                if (!canAcceptWindowInput(hwnd)) {
                    loseFocusAndResetInput();
                    return 0;
                }
                if (wParam == SIZE_MINIMIZED) {
                    wasMinimized_ = true;
                    occlusion_.onMinimized();
                    loseFocusAndResetInput();
                } else {
                    const bool hasClientArea =
                        (LOWORD(lParam) != 0u && HIWORD(lParam) != 0u);
                    const FlyWindowFocusSnapshot focusSnap = captureFocusSnapshot(hwnd);
                    const bool isRestoreSize =
                        hasClientArea &&
                        (wParam == SIZE_RESTORED || wParam == SIZE_MAXIMIZED);
                    if (!(isRestoreSize && tryRecoverFocusOnRestore(focusSnap)) &&
                        hasCursorHold()) {
                        disengageCursor();
                    }
                }
                return 0;
            }
            case WM_SETCURSOR: {
                if (LOWORD(lParam) == HTCLIENT &&
                    !occlusion_.occluded &&
                    input_.engaged &&
                    canAcceptForegroundInput() &&
                    GetCapture() == hwnd) {
                    SetCursor(nullptr);
                    return TRUE;
                }
                break;
            }
            case WM_SYSCOMMAND: {
                const WPARAM cmd = wParam & 0xFFF0u;
                if (cmd == SC_MAXIMIZE || cmd == SC_SIZE) {
                    return 0;
                }
                clearInputAndDisengage();
                break;
            }
            case WM_SYSKEYDOWN: {
                // Block Alt+Enter fullscreen requests (preserve Alt+F4 and other system chords).
                if (wParam == VK_RETURN && ((lParam & (static_cast<LPARAM>(1) << 29)) != 0)) {
                    return 0;
                }
                break;
            }
            case WM_SYSCHAR: {
                if (wParam == VK_RETURN) {
                    return 0;
                }
                break;
            }
            case WM_ERASEBKGND: {
                return 1;
            }
            case WM_PAINT: {
                ValidateRect(hwnd, nullptr);
                return 0;
            }
            case WM_CLOSE: {
                quitRequested_ = true;
                occlusion_.reset();
                loseFocusAndResetInput();
                unregisterRawInput();
                if (canReleaseFlyResources(activeFrameRefDepth_)) {
                    releaseSwapChainResources();
                    if (canReleaseFlyResources(activeFrameRefDepth_) && hwnd_ == hwnd) {
                        hwnd_ = nullptr;
                        destroyAndDetachWindow(hwnd);
                    }
                }
                return 0;
            }
            case WM_DESTROY: {
                quitRequested_ = true;
                occlusion_.reset();
                loseFocusAndResetInput();
                unregisterRawInput();
                if (canReleaseFlyResources(activeFrameRefDepth_)) {
                    releaseSwapChainResources();
                }
                return 0;
            }
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            auto* self = static_cast<FlyWindowHost*>(cs ? cs->lpCreateParams : nullptr);
            if (self) {
                self->hwnd_ = hwnd;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        auto* self = reinterpret_cast<FlyWindowHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCDESTROY) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (self && self->hwnd_ == hwnd) {
                self->hwnd_ = nullptr;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        if (self) {
            return self->handleMessage(hwnd, msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    HINSTANCE hInstance_ = nullptr;
    wchar_t className_[64]{};
    bool classRegistered_ = false;
    HWND hwnd_ = nullptr;
    bool rawInputRegistered_ = false;

    FlyComRef<ID3D11DeviceContext> context_;
    unsigned width_ = 0u;
    unsigned height_ = 0u;
    FlyComRef<IDXGISwapChain> swapChain_;
    FlyComRef<ID3D11RenderTargetView> backBufferRtv_;

    FlyInputState input_{};
    FlyOcclusionTracker occlusion_{};
    bool inMenuLoop_ = false;
    bool inSizeMove_ = false;
    bool wasMinimized_ = false;
    bool cursorClipped_ = false;
    bool cursorCaptured_ = false;
    bool releasingCapture_ = false;
    int cursorHideCount_ = 0;
    bool quitRequested_ = false;
    std::size_t activeFrameRefDepth_ = 0u;
    std::vector<std::uint8_t> rawInputBuffer_;
    FlyWindowMode mode_ = FlyWindowMode::FreeFly;
    WalkDevice walkDevice_{};
};

} // namespace detail

// Runs a fixed-size, windowed-only D3D11 free-fly host window with foreground-only
// Win32 Raw Input (mouse + keyboard), VSync presentation, and safe RAII cursor release.
//
// Controls (foreground only, no global hooks):
//   - First click on an inactive client area activates/focuses the window without trapping the cursor
//   - Left click in focused client area: engage mouse look (clip + capture + hide cursor)
//   - WASD / Q / E: horizontal and vertical fly axes (+forward/-forward, +right/-right, +up/-up)
//   - Left/Right Shift: fast speed modifier
//   - Esc: disengage cursor if engaged; close window if already disengaged (ignored with Ctrl/Alt/Win)
//   - Focus loss / minimize / capture loss / close: clears all input state and releases cursor safely
//
// Callback signature: void(const FlyPose&, ID3D11RenderTargetView*).
// Returns 0 on clean close, or non-zero on invalid arguments or Win32/D3D11/DXGI failure.
template <class RenderCallback>
inline int runFlyWindow(ID3D11Device* device,
                        ID3D11DeviceContext* context,
                        unsigned width,
                        unsigned height,
                        FlyPose initial,
                        RenderCallback&& callback) {
    static_assert(
        std::is_invocable_r_v<void, RenderCallback&, const FlyPose&, ID3D11RenderTargetView*>,
        "pp::runFlyWindow callback must be invocable as void(const pp::FlyPose&, ID3D11RenderTargetView*)");

    if (!detail::isFlyCallbackReady(callback) || !detail::isFiniteFlyPose(initial)) {
        return 1;
    }

    detail::FlyWindowHost host;
    if (!host.initialize(device, context, width, height)) {
        return 1;
    }

    return host.runLoop(initial, callback);
}

// Runs the existing fixed-size, windowed-only D3D11 host in optional walk mode,
// connecting foreground-only Win32 Raw Input (WASD, sprint, crouch, relative mouse look)
// and dynamically loaded zero-link XInput polling to Native/input/walk_input.hpp.
//
// Controls (foreground only, no global hooks):
//   - First click on an inactive client area activates/focuses the window without trapping the cursor
//   - Left click in focused client area: engage mouse look (clip + capture + hide cursor; initial
//     engagement click does not fire primary until released)
//   - Keyboard (default WalkInputConfig + WalkActionConfig): WASD move, Shift sprint, Ctrl crouch
//     (crouch overrides sprint), R reload, Q payload switch
//   - Mouse (when focused & cursor engaged): relative look, LMB fire primary, RMB aim held,
//     MMB / vertical wheel payload switch edges
//   - XInput (optional, dynamically loaded): left stick move, right stick look, B/East crouch,
//     L3 sprint, RT fire primary, LT aim held, X/West reload, Y/North + RB/LB payload switch edges
//   - Esc: disengage cursor if engaged; close window if already disengaged (ignored with Ctrl/Alt/Win)
//   - Focus loss / minimize / capture loss / close: clears keys, mouse delta, mouse buttons/wheel,
//     XInput, trigger hysteresis, action edge memory, toggle latches, and releases cursor safely
//
// Callback signature:
//   - void(const pp::WalkWindowFrame&, ID3D11RenderTargetView*), or
//   - void(const pp::input::WalkInput&, float dtSeconds, ID3D11RenderTargetView*)
// Returns 0 on clean close, or non-zero on invalid arguments or Win32/D3D11/DXGI failure.
template <class RenderCallback>
inline int runWalkWindow(ID3D11Device* device,
                         ID3D11DeviceContext* context,
                         unsigned width,
                         unsigned height,
                         RenderCallback&& callback,
                         const WalkWindowOptions& options = {}) {
    constexpr bool kTakesFrame = std::is_invocable_r_v<
        void, RenderCallback&, const WalkWindowFrame&, ID3D11RenderTargetView*>;
    constexpr bool kTakesInputDt = std::is_invocable_r_v<
        void, RenderCallback&, const pp::input::WalkInput&, float, ID3D11RenderTargetView*>;
    static_assert(
        kTakesFrame || kTakesInputDt,
        "pp::runWalkWindow callback must be invocable as "
        "void(const pp::WalkWindowFrame&, ID3D11RenderTargetView*) or "
        "void(const pp::input::WalkInput&, float, ID3D11RenderTargetView*)");

    if (!detail::isFlyCallbackReady(callback)) {
        return 1;
    }

    detail::FlyWindowHost host;
    if (!host.initializeWalk(device, context, width, height, options)) {
        return 1;
    }

    return host.runWalkLoop(callback);
}

} // namespace pp
