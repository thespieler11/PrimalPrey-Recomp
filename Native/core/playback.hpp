#pragma once
#include "assets.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace pp {

// Verified 1.0.0.1 SSM clip sampling rules (Renderer::RenderObject 005016F8..0050186E):
// - [SSMInst+0x14] bit 0 (00517D80/00517DA0): static frame [SSMInst+0x0E] vs active clip [SSMInst+0x0C].
// - [SSMAnimHandle+0x08] bit 0 (00501768..00501791):
//     Loop  (bit 0 == 1): nextKey = keyIndex + 1; nextKey == keyCount wraps to 0.
//     Clamp (bit 0 == 0): nextKey = keyIndex + 1; nextKey >= keyCount clears frameB and sets mix = 0.
// - [SSMInst+0xBC] (005017B8..005017C8): mix = float(keyElapsed / duration[keyIndex]) (no 0.001f floor).
// - [renderCtx+0xA0] == 0 (005017F5..00501800): disables interpolation (clears frameB and sets mix = 0).
// - [SSMInst+0x68] (00501832..0050183C): per-frame groupBytes visibility is read from frameA only.
// Unverified in scratch disassembly (not assumed here): SSMInst tick-advance accumulator internals,
// Clip::prefix[0..1] semantics, and higher SSMAnimHandle flag bits (e.g. 0x04/0x08) beyond bit 0.

enum class ClipWrapMode : std::uint8_t {
    Loop = 0,
    Clamp = 1,
};

struct PlaybackOptions {
    ClipWrapMode wrap = ClipWrapMode::Loop;
    bool interpolate = true;
    unsigned staticFrame = 0u;
};

struct PlaybackSample {
    unsigned frameA = 0u;
    unsigned frameB = 0u;
    float mix = 0.0f;
    std::size_t keyIndex = 0u;
    std::size_t nextKeyIndex = 0u;
    double keyElapsed = 0.0;
    double totalDuration = 0.0;
    bool animated = false;
    bool hasNextFrame = false;
};

// PrimalPrey.exe SDinosaur::vtable[43] (0x0044F1B2, vt=0x005C1EA4):
//   Tracks last processed animation index ([this+0x34c]) and frame ([this+0x348]).
//   Resets lastProcessedFrame to -1 when anim index changes or currentFrame < lastProcessedFrame.
inline constexpr std::int32_t kAnimEventFrameReset = -1;

struct AnimEventTracker {
    std::int32_t lastAnimIndex = -1;
    std::int32_t lastProcessedFrame = kAnimEventFrameReset;
};

// Updates `tracker` for `(currentAnimIndex, currentFrame)`.
// Returns true if the event frame counter was reset (new clip or backward wrap/rewind).
inline constexpr bool stepAnimEventFrame(AnimEventTracker& tracker,
                                         std::int32_t currentAnimIndex,
                                         std::int32_t currentFrame) noexcept {
    if (currentAnimIndex != tracker.lastAnimIndex ||
        currentFrame < tracker.lastProcessedFrame) {
        tracker.lastAnimIndex = currentAnimIndex;
        tracker.lastProcessedFrame = kAnimEventFrameReset;
        return true;
    }
    tracker.lastProcessedFrame = currentFrame;
    return false;
}

namespace detail {
inline float clampPlaybackMix(double ratio) noexcept {
    if (!std::isfinite(ratio) || ratio <= 0.0) return 0.0f;
    if (ratio >= 1.0) return 1.0f;
    const float value = static_cast<float>(ratio);
    if (!std::isfinite(value) || value <= 0.0f) return 0.0f;
    return value > 1.0f ? 1.0f : value;
}

inline double canonicalNonNegativeZero(double value) noexcept {
    return value == 0.0 ? 0.0 : value;
}

inline double wrapClipSeconds(double seconds, double totalDuration) noexcept {
    if (!std::isfinite(seconds) || !std::isfinite(totalDuration) || totalDuration <= 0.0) {
        return 0.0;
    }
    double wrapped = std::fmod(seconds, totalDuration);
    if (wrapped < 0.0) wrapped += totalDuration;
    if (!(wrapped >= 0.0 && wrapped < totalDuration)) wrapped = 0.0;
    return canonicalNonNegativeZero(wrapped);
}
} // namespace detail

inline double clipPositiveDuration(const Clip& clip) noexcept {
    const std::size_t keyCount = std::min(clip.keys.size(), clip.duration.size());
    double total = 0.0;
    for (std::size_t i = 0; i < keyCount; ++i) {
        const float d = clip.duration[i];
        if (std::isfinite(d) && d > 0.0f) {
            total += static_cast<double>(d);
        }
    }
    return total;
}

inline double advanceClipTime(double currentSeconds,
                              double deltaSeconds,
                              const Model& model,
                              unsigned clipIndex,
                              ClipWrapMode wrap = ClipWrapMode::Loop) noexcept {
    if (clipIndex >= model.clips.size()) return 0.0;
    const double total = clipPositiveDuration(model.clips[clipIndex]);
    if (!(total > 0.0) || !std::isfinite(total)) return 0.0;
    if (wrap == ClipWrapMode::Clamp &&
        ((std::isinf(currentSeconds) && currentSeconds > 0.0) ||
         (std::isinf(deltaSeconds) && deltaSeconds > 0.0))) {
        return total;
    }
    double base = (std::isfinite(currentSeconds) && currentSeconds > 0.0) ? currentSeconds : 0.0;
    const double delta = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0) ? deltaSeconds : 0.0;
    if (wrap == ClipWrapMode::Loop) {
        base = detail::wrapClipSeconds(base, total);
        const double wrappedDelta = detail::wrapClipSeconds(delta, total);
        const double remaining = total - base;
        double next = (wrappedDelta >= remaining)
            ? (wrappedDelta - remaining)
            : (base + wrappedDelta);
        if (!(next >= 0.0 && next < total)) next = 0.0;
        return detail::canonicalNonNegativeZero(next);
    }
    const double next = base + delta;
    if (!std::isfinite(next) || next >= total) return total;
    return detail::canonicalNonNegativeZero(next);
}

inline PlaybackSample sampleClip(const Model& model,
                                 unsigned clipIndex,
                                 double seconds,
                                 PlaybackOptions options = {}) noexcept {
    PlaybackSample out{};
    const std::size_t frameCount = model.frames.size();
    if (frameCount == 0u) return out;

    const unsigned safeStaticFrame =
        options.staticFrame < frameCount ? options.staticFrame : 0u;
    out.frameA = safeStaticFrame;
    out.frameB = safeStaticFrame;

    if (clipIndex >= model.clips.size()) return out;

    const Clip& clip = model.clips[clipIndex];
    const std::size_t keyCount = std::min(clip.keys.size(), clip.duration.size());
    if (keyCount == 0u) return out;

    auto resolveFrame = [&](unsigned keyFrame) noexcept -> unsigned {
        return keyFrame < frameCount ? keyFrame : safeStaticFrame;
    };

    const double total = clipPositiveDuration(clip);
    out.totalDuration = total;
    out.animated = true;

    if (!(total > 0.0) || !std::isfinite(total)) {
        const std::size_t holdKey =
            (options.wrap == ClipWrapMode::Clamp && !std::isnan(seconds) && seconds > 0.0)
                ? (keyCount - 1u)
                : 0u;
        const unsigned f = resolveFrame(clip.keys[holdKey]);
        out.keyIndex = holdKey;
        out.nextKeyIndex = holdKey;
        out.frameA = f;
        out.frameB = f;
        return out;
    }

    if (options.wrap == ClipWrapMode::Loop) {
        const double t = detail::wrapClipSeconds(seconds, total);
        double cursor = 0.0;
        std::size_t lastPositiveKey = 0u;
        double lastPositiveDur = 0.0;
        bool found = false;

        for (std::size_t i = 0; i < keyCount; ++i) {
            const float d = clip.duration[i];
            if (!(std::isfinite(d) && d > 0.0f)) continue;
            const double dur = static_cast<double>(d);
            const double nextCursor = cursor + dur;
            lastPositiveKey = i;
            lastPositiveDur = dur;
            if (t < nextCursor) {
                const double local = detail::canonicalNonNegativeZero(std::max(0.0, t - cursor));
                const std::size_t nextKey = (i + 1u == keyCount) ? 0u : (i + 1u);
                const unsigned fA = resolveFrame(clip.keys[i]);
                const unsigned rawB = clip.keys[nextKey];
                out.keyIndex = i;
                out.keyElapsed = local;
                out.frameA = fA;
                if (options.interpolate && rawB < frameCount) {
                    out.nextKeyIndex = nextKey;
                    out.frameB = rawB;
                    out.mix = detail::clampPlaybackMix(local / dur);
                    out.hasNextFrame = true;
                } else {
                    out.nextKeyIndex = i;
                    out.frameB = fA;
                    out.mix = 0.0f;
                    out.hasNextFrame = false;
                }
                found = true;
                break;
            }
            cursor = nextCursor;
        }

        if (!found) {
            const std::size_t nextKey = (lastPositiveKey + 1u == keyCount) ? 0u : (lastPositiveKey + 1u);
            const unsigned fA = resolveFrame(clip.keys[lastPositiveKey]);
            const unsigned rawB = clip.keys[nextKey];
            out.keyIndex = lastPositiveKey;
            out.keyElapsed = lastPositiveDur;
            out.frameA = fA;
            if (options.interpolate && rawB < frameCount) {
                out.nextKeyIndex = nextKey;
                out.frameB = rawB;
                out.mix = 1.0f;
                out.hasNextFrame = true;
            } else {
                out.nextKeyIndex = lastPositiveKey;
                out.frameB = fA;
                out.mix = 0.0f;
                out.hasNextFrame = false;
            }
        }
        return out;
    }

    // ClipWrapMode::Clamp (00501783..00501791): non-looping clip interpolates keys 0..keyCount-2
    // toward keyIndex+1 and holds keyCount-1 with frameB cleared and mix = 0.0f.
    const std::size_t lastKey = keyCount - 1u;
    if (std::isinf(seconds) && seconds > 0.0) {
        const unsigned fLast = resolveFrame(clip.keys[lastKey]);
        const float lastD = clip.duration[lastKey];
        out.keyIndex = lastKey;
        out.nextKeyIndex = lastKey;
        out.keyElapsed = (std::isfinite(lastD) && lastD > 0.0f) ? static_cast<double>(lastD) : 0.0;
        out.frameA = fLast;
        out.frameB = fLast;
        out.mix = 0.0f;
        out.hasNextFrame = false;
        return out;
    }

    const double t = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 0.0;
    double cursor = 0.0;
    for (std::size_t i = 0; i < lastKey; ++i) {
        const float d = clip.duration[i];
        if (!(std::isfinite(d) && d > 0.0f)) continue;
        const double dur = static_cast<double>(d);
        const double nextCursor = cursor + dur;
        if (t < nextCursor) {
            const double local = detail::canonicalNonNegativeZero(std::max(0.0, t - cursor));
            const std::size_t nextKey = i + 1u;
            const unsigned fA = resolveFrame(clip.keys[i]);
            const unsigned rawB = clip.keys[nextKey];
            out.keyIndex = i;
            out.keyElapsed = local;
            out.frameA = fA;
            if (options.interpolate && rawB < frameCount) {
                out.nextKeyIndex = nextKey;
                out.frameB = rawB;
                out.mix = detail::clampPlaybackMix(local / dur);
                out.hasNextFrame = true;
            } else {
                out.nextKeyIndex = i;
                out.frameB = fA;
                out.mix = 0.0f;
                out.hasNextFrame = false;
            }
            return out;
        }
        cursor = nextCursor;
    }

    const unsigned fLast = resolveFrame(clip.keys[lastKey]);
    const float lastD = clip.duration[lastKey];
    double lastElapsed = 0.0;
    if (std::isfinite(lastD) && lastD > 0.0f) {
        lastElapsed = detail::canonicalNonNegativeZero(
            std::clamp(t - cursor, 0.0, static_cast<double>(lastD)));
    }
    out.keyIndex = lastKey;
    out.nextKeyIndex = lastKey;
    out.keyElapsed = lastElapsed;
    out.frameA = fLast;
    out.frameB = fLast;
    out.mix = 0.0f;
    out.hasNextFrame = false;
    return out;
}

} // namespace pp
