#pragma once

#include "core/vegetation.hpp"
#include "visuals/weather_sky.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace pp::visuals {

// Water surface/reflection parameters and deterministic dinosaur/weapon animation
// state transitions for Primal Prey 1.0.0.1.
//
// Evidence citations (image base 0x00400000, SHA-256 4FE6AEB8...B6278):
//   Water & floating vegetation:
//   - 0x005FE4F4: "GroundTexture-Water1--24-0"
//   - 0x005FB7D0: "MiscTextures-Water--24-0"
//   - 0x005FEDD8: "FOG-WaterRGB"
//   - 0x005ED7B4, 0x005ED8DC, 0x005FE8F0: "ClipToWater"
//   - 0x005FAC9C, 0x005FACC0: "footstep-water01", "footstep-water02"
//   - 0x005FE854: "Hunt_Init2::Generating Water..."
//   - Reused from core/vegetation.hpp:
//       kVegetationSurfaceMaskWater (0x43u),
//       kVegetationFloatingWaterClearanceRaw (0.0625f),
//       kVegetationFloatingWaterProbeRadiusRaw (0.75f),
//       kVegetationFloatingWaterMaxProbeStepRaw (0.5)
//
//   Animation string keys:
//   - 0x005F2884: "Animwalk"
//   - 0x005F2898: "Animrun"
//   - 0x005F28A0: "Animroar"
//   - 0x005F28B8: "Animstunned"
//   - 0x005F28DC: "Animsleep"
//   - 0x005F20E4 / 0x005F6F80: "Anim_Load"
//   - 0x005F20FC / 0x005F6F98: "Anim_Open2Load"
//   - 0x005F210C / 0x005F6FA8: "Anim_Load2Open"

inline constexpr std::string_view kWaterGroundTexture = "GroundTexture-Water1--24-0";
inline constexpr std::string_view kWaterMiscTexture = "MiscTextures-Water--24-0";
inline constexpr std::string_view kWaterFogTag = "FOG-WaterRGB";
inline constexpr std::string_view kClipToWaterTag = "ClipToWater";

// ---------------------------------------------------------------------------
// 1. Water Surface, Ripple/Foam & Floating Vegetation Clearance State
// ---------------------------------------------------------------------------

struct WaterSurfaceState {
    float elevationRaw = 0.0f;
    float uvOffsetU = 0.0f;
    float uvOffsetV = 0.0f;
    float ripplePhaseRad = 0.0f;
    float rippleAmplitude = 0.04f;      // PLACEHOLDER: pending original binary parity
    float shorelineFoamWidthRaw = 0.5f; // PLACEHOLDER: pending original binary parity
    float windScrollScale = 0.04f;      // PLACEHOLDER: pending original binary parity
    float reflectivity = 0.45f;         // PLACEHOLDER: pending original binary parity
    std::array<float, 3> waterFogRgb{0.08f, 0.22f, 0.28f}; // PLACEHOLDER: pending original binary parity

    void step(const WindState& wind, float precipitation, float dtSec) noexcept {
        const float dt = std::max(0.0f, dtSec);
        const auto v = wind.velocityXZ();
        uvOffsetU = std::fmod(uvOffsetU + (v[0] * windScrollScale + 0.02f) * dt, 1.0f);
        uvOffsetV = std::fmod(uvOffsetV + (v[1] * windScrollScale + 0.01f) * dt, 1.0f);
        if (uvOffsetU < 0.0f) {
            uvOffsetU += 1.0f;
        }
        if (uvOffsetV < 0.0f) {
            uvOffsetV += 1.0f;
        }

        const float windBoost = 1.0f + wind.speedMps * 0.2f;
        const float rainBoost = 1.0f + std::clamp(precipitation, 0.0f, 1.0f) * 1.5f;
        ripplePhaseRad = std::fmod(ripplePhaseRad + dt * 2.2f * windBoost * rainBoost, kTwoPiF);
    }

    // Shoreline foam intensity [0..1] based on water depth (waterY - groundY).
    float shorelineFoamFactor(float groundYRaw) const noexcept {
        const float depth = elevationRaw - groundYRaw;
        if (depth <= 0.0f) {
            return 0.0f;
        }
        if (shorelineFoamWidthRaw <= 0.0f) {
            return 0.0f;
        }
        const float t = 1.0f - std::clamp(depth / shorelineFoamWidthRaw, 0.0f, 1.0f);
        const float wave = 0.75f + 0.25f * std::sin(ripplePhaseRad);
        return std::clamp(t * wave, 0.0f, 1.0f);
    }

    // Schlick-style Fresnel reflection factor [0..1] from cosine of view angle to surface normal.
    float reflectionFactor(float cosViewAngle) const noexcept {
        const float c = std::clamp(cosViewAngle, 0.0f, 1.0f);
        const float oneMinus = 1.0f - c;
        const float p5 = oneMinus * oneMinus * oneMinus * oneMinus * oneMinus;
        return std::clamp(reflectivity + (1.0f - reflectivity) * p5, 0.0f, 1.0f);
    }
};

// Computes floating plant Y elevation using verified Stock 1.0.0.1 ClipToWater clearance.
inline float computeFloatingWaterY(float waterElevationRaw, float candidateWaterRaw) noexcept {
    const double delta = std::abs(static_cast<double>(candidateWaterRaw) - static_cast<double>(waterElevationRaw));
    const float base = (delta <= kVegetationFloatingWaterMaxProbeStepRaw)
        ? std::max(waterElevationRaw, candidateWaterRaw)
        : waterElevationRaw;
    return base + kVegetationFloatingWaterClearanceRaw;
}

// ---------------------------------------------------------------------------
// 2. Dinosaur Animation State Machine
// ---------------------------------------------------------------------------

enum class DinoAnimState : std::uint8_t {
    Idle = 0,
    Walk = 1,    // "Animwalk"    (0x005F2884)
    Run = 2,     // "Animrun"     (0x005F2898)
    Roar = 3,    // "Animroar"    (0x005F28A0)
    Attack = 4,
    Hurt = 5,
    Stunned = 6, // "Animstunned" (0x005F28B8)
    Sleep = 7,   // "Animsleep"   (0x005F28DC)
    Death = 8,
};

constexpr std::string_view dinoAnimKey(DinoAnimState state) noexcept {
    switch (state) {
        case DinoAnimState::Idle:    return "Animidle";
        case DinoAnimState::Walk:    return "Animwalk";
        case DinoAnimState::Run:     return "Animrun";
        case DinoAnimState::Roar:    return "Animroar";
        case DinoAnimState::Attack:  return "Animattack";
        case DinoAnimState::Hurt:    return "Animhurt";
        case DinoAnimState::Stunned: return "Animstunned";
        case DinoAnimState::Sleep:   return "Animsleep";
        case DinoAnimState::Death:   return "Animdeath";
    }
    return "Animidle";
}

struct DinoAnimClipSpec {
    float durationSec = 1.0f; // PLACEHOLDER: pending original binary parity (.ssm frame counts)
    float blendInSec = 0.15f; // PLACEHOLDER: pending original binary parity
    bool looping = true;
};

constexpr DinoAnimClipSpec defaultDinoClipSpec(DinoAnimState state) noexcept {
    switch (state) {
        case DinoAnimState::Idle:    return {2.0f, 0.20f, true};
        case DinoAnimState::Walk:    return {1.2f, 0.15f, true};
        case DinoAnimState::Run:     return {0.7f, 0.12f, true};
        case DinoAnimState::Roar:    return {1.8f, 0.15f, false};
        case DinoAnimState::Attack:  return {0.9f, 0.10f, false};
        case DinoAnimState::Hurt:    return {0.5f, 0.08f, false};
        case DinoAnimState::Stunned: return {2.5f, 0.15f, true};
        case DinoAnimState::Sleep:   return {3.0f, 0.35f, true};
        case DinoAnimState::Death:   return {1.6f, 0.10f, false};
    }
    return {1.0f, 0.15f, true};
}

struct DinoAnimMachine {
    DinoAnimState current = DinoAnimState::Idle;
    DinoAnimState previous = DinoAnimState::Idle;
    float clipTimeSec = 0.0f;
    float blendElapsedSec = 0.0f;
    float blendDurationSec = 0.0f;
    bool finishedOneShot = false;
    bool completedEventThisStep = false;

    float blendWeight() const noexcept {
        if (blendDurationSec <= 0.0f) {
            return 1.0f;
        }
        return std::clamp(blendElapsedSec / blendDurationSec, 0.0f, 1.0f);
    }

    float normalizedTime() const noexcept {
        const auto spec = defaultDinoClipSpec(current);
        if (spec.durationSec <= 0.0f) {
            return 0.0f;
        }
        return std::clamp(clipTimeSec / spec.durationSec, 0.0f, 1.0f);
    }

    bool canTransitionTo(DinoAnimState next) const noexcept {
        if (current == DinoAnimState::Death && next != DinoAnimState::Death) {
            return false; // Death is terminal until reset.
        }
        if (current == next) {
            return false;
        }
        return true;
    }

    bool transitionTo(DinoAnimState next) noexcept {
        if (!canTransitionTo(next)) {
            return false;
        }
        previous = current;
        current = next;
        clipTimeSec = 0.0f;
        blendElapsedSec = 0.0f;
        blendDurationSec = defaultDinoClipSpec(next).blendInSec;
        finishedOneShot = false;
        completedEventThisStep = false;
        return true;
    }

    void reset(DinoAnimState initial = DinoAnimState::Idle) noexcept {
        current = initial;
        previous = initial;
        clipTimeSec = 0.0f;
        blendElapsedSec = 0.0f;
        blendDurationSec = 0.0f;
        finishedOneShot = false;
        completedEventThisStep = false;
    }

    void step(float dtSec, float speedScale = 1.0f) noexcept {
        completedEventThisStep = false;
        const float dt = std::max(0.0f, dtSec) * std::max(0.0f, speedScale);
        if (blendDurationSec > 0.0f && blendElapsedSec < blendDurationSec) {
            blendElapsedSec = std::min(blendDurationSec, blendElapsedSec + dt);
        }

        const auto spec = defaultDinoClipSpec(current);
        if (spec.looping) {
            clipTimeSec = (spec.durationSec > 0.0f)
                ? std::fmod(clipTimeSec + dt, spec.durationSec)
                : 0.0f;
            return;
        }

        if (!finishedOneShot) {
            clipTimeSec += dt;
            if (clipTimeSec >= spec.durationSec) {
                clipTimeSec = spec.durationSec;
                finishedOneShot = true;
                completedEventThisStep = true;
                // Non-terminal one-shots automatically return to Idle on completion.
                if (current == DinoAnimState::Roar ||
                    current == DinoAnimState::Attack ||
                    current == DinoAnimState::Hurt) {
                    transitionTo(DinoAnimState::Idle);
                    completedEventThisStep = true;
                }
            }
        }
    }
};

// ---------------------------------------------------------------------------
// 3. Weapon Animation State Machine (Anim_Open2Load / Anim_Load / Anim_Load2Open)
// ---------------------------------------------------------------------------

enum class WeaponAnimState : std::uint8_t {
    Idle = 0,
    Open2Load = 1, // "Anim_Open2Load" (0x005F20FC / 0x005F6F98)
    Load = 2,      // "Anim_Load"      (0x005F20E4 / 0x005F6F80)
    Load2Open = 3, // "Anim_Load2Open" (0x005F210C / 0x005F6FA8)
    Fire = 4,
};

constexpr std::string_view weaponAnimKey(WeaponAnimState state) noexcept {
    switch (state) {
        case WeaponAnimState::Idle:      return "Anim_Idle";
        case WeaponAnimState::Open2Load: return "Anim_Open2Load";
        case WeaponAnimState::Load:      return "Anim_Load";
        case WeaponAnimState::Load2Open: return "Anim_Load2Open";
        case WeaponAnimState::Fire:      return "Anim_Fire";
    }
    return "Anim_Idle";
}

constexpr float defaultWeaponClipDurationSec(WeaponAnimState state) noexcept {
    // PLACEHOLDER: pending original binary parity (.ssm weapon frame timings)
    switch (state) {
        case WeaponAnimState::Idle:      return 1.0f;
        case WeaponAnimState::Open2Load: return 0.35f;
        case WeaponAnimState::Load:      return 0.65f;
        case WeaponAnimState::Load2Open: return 0.30f;
        case WeaponAnimState::Fire:      return 0.25f;
    }
    return 1.0f;
}

struct WeaponAnimMachine {
    WeaponAnimState current = WeaponAnimState::Idle;
    float clipTimeSec = 0.0f;
    bool reloadRequested = false;

    bool triggerFire() noexcept {
        if (current != WeaponAnimState::Idle) {
            return false;
        }
        current = WeaponAnimState::Fire;
        clipTimeSec = 0.0f;
        return true;
    }

    bool triggerReload() noexcept {
        if (current == WeaponAnimState::Open2Load ||
            current == WeaponAnimState::Load ||
            current == WeaponAnimState::Load2Open) {
            return false;
        }
        reloadRequested = true;
        if (current == WeaponAnimState::Idle) {
            current = WeaponAnimState::Open2Load;
            clipTimeSec = 0.0f;
            reloadRequested = false;
        }
        return true;
    }

    void step(float dtSec) noexcept {
        const float dt = std::max(0.0f, dtSec);
        const float dur = defaultWeaponClipDurationSec(current);
        if (current == WeaponAnimState::Idle) {
            clipTimeSec = (dur > 0.0f) ? std::fmod(clipTimeSec + dt, dur) : 0.0f;
            return;
        }

        clipTimeSec += dt;
        if (clipTimeSec < dur) {
            return;
        }

        clipTimeSec = 0.0f;
        switch (current) {
            case WeaponAnimState::Fire:
                if (reloadRequested) {
                    current = WeaponAnimState::Open2Load;
                    reloadRequested = false;
                } else {
                    current = WeaponAnimState::Idle;
                }
                break;
            case WeaponAnimState::Open2Load:
                current = WeaponAnimState::Load;
                break;
            case WeaponAnimState::Load:
                current = WeaponAnimState::Load2Open;
                break;
            case WeaponAnimState::Load2Open:
                current = WeaponAnimState::Idle;
                break;
            case WeaponAnimState::Idle:
                break;
        }
    }
};

} // namespace pp::visuals
